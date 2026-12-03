#!/usr/bin/env python3
"""Coordinator ledger for a single-agent workflow.

This is not a multi-agent runtime: there are no sub-agents to spawn. It is the bookkeeping a *single*
agent needs so that "assign, track, review, integrate" happens against written state instead of
memory that does not survive a turn.

    validate                 schema, ids, dependencies (acyclic), acceptance present
    plan                     what may start now; refuses overlapping ownership leases
    status                   the board
    start <id>               take the lease (one packet in progress at a time)
    check <id> [--run]       diff only touches owned paths; acceptance commands exit 0
    done <id> --verified T   close a packet, append to the integration log

Exit codes: 0 ok, 1 violation, 2 usage/IO.
"""

from __future__ import annotations

import argparse
import datetime as _dt
import fnmatch
import json
import os
import re
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEDGER = os.environ.get("AGENT_LEDGER", os.path.join(REPO, "docs/agents/backlog.json"))
PROTECTED = os.environ.get("AGENT_PROTECTED", os.path.join(REPO, "docs/agents/protected-paths.txt"))
LOG = os.environ.get("AGENT_LOG", os.path.join(REPO, "docs/agents/INTEGRATION_LOG.md"))

# The ledger and the log describe the work; they are not part of any packet's diff surface.
ALWAYS_ALLOWED = ["docs/agents/**"]
REQUIRED_FIELDS = ["id", "area", "title", "objective", "status", "owned_paths", "depends_on", "acceptance"]
AREAS = {"graphics", "rendering", "engine", "editor", "assets", "qa"}
STATUSES = {"proposed", "approved", "in_progress", "done", "blocked", "abandoned"}
LIVE = {"approved", "in_progress"}


# --------------------------------------------------------------------------- helpers


def fail(message: str, code: int = 1) -> int:
    print(f"error: {message}", file=sys.stderr)
    return code


def load() -> dict:
    try:
        with open(LEDGER, "r", encoding="utf-8") as handle:
            return json.load(handle)
    except FileNotFoundError:
        raise SystemExit(f"error: ledger not found: {LEDGER}")
    except json.JSONDecodeError as error:
        raise SystemExit(f"error: {LEDGER} is not valid JSON: {error}")


def save(data: dict) -> None:
    tmp = LEDGER + ".tmp"
    with open(tmp, "w", encoding="utf-8") as handle:
        json.dump(data, handle, indent=2)
        handle.write("\n")
    os.replace(tmp, LEDGER)


def task_by_id(data: dict, task_id: str) -> dict:
    for task in data.get("tasks", []):
        if task.get("id") == task_id:
            return task
    raise SystemExit(f"error: no task '{task_id}' in {LEDGER}")


def git(*args: str) -> str:
    result = subprocess.run(["git", *args], cwd=REPO, capture_output=True, text=True)
    if result.returncode != 0:
        raise SystemExit(f"error: git {' '.join(args)} failed: {result.stderr.strip()}")
    return result.stdout


def protected_patterns() -> list[str]:
    try:
        with open(PROTECTED, "r", encoding="utf-8") as handle:
            lines = handle.read().splitlines()
    except FileNotFoundError:
        return []
    return [line.strip() for line in lines if line.strip() and not line.strip().startswith("#")]


def matches(path: str, patterns: list[str]) -> bool:
    return any(fnmatch.fnmatch(path, pattern) for pattern in patterns)


def expand(patterns: list[str]) -> set[str]:
    """Files a packet could touch.

    Tracked files are matched against the globs; the globs themselves are kept as samples too, so two
    packets that both *create* the same new file still collide before the file exists.
    """
    tracked = [line for line in git("ls-files").splitlines() if line]
    return {path for path in tracked if matches(path, patterns)} | set(patterns)


def overlap(left: dict, right: dict) -> list[str]:
    shared = expand(left.get("owned_paths", [])) & expand(right.get("owned_paths", []))
    return sorted(shared)


def changed_paths(base: str) -> list[str]:
    tracked = [line for line in git("diff", "--name-only", base).splitlines() if line]
    untracked = [line for line in git("ls-files", "--others", "--exclude-standard").splitlines() if line]
    return sorted(set(tracked) | set(untracked))


def cycle_check(tasks: list[dict]) -> list[str]:
    graph = {task["id"]: [dep for dep in task.get("depends_on", [])] for task in tasks}
    state: dict[str, int] = {}
    problems: list[str] = []

    def visit(node: str, trail: list[str]) -> None:
        if state.get(node) == 2:
            return
        if state.get(node) == 1:
            problems.append("dependency cycle: " + " -> ".join(trail + [node]))
            return
        state[node] = 1
        for dep in graph.get(node, []):
            if dep not in graph:
                problems.append(f"{node} depends on unknown task '{dep}'")
                continue
            visit(dep, trail + [node])
        state[node] = 2

    for node in graph:
        visit(node, [])
    return problems


# --------------------------------------------------------------------------- commands


def cmd_validate(args: argparse.Namespace) -> int:
    data = load()
    tasks = data.get("tasks", [])
    problems: list[str] = []
    seen: set[str] = set()

    if not isinstance(tasks, list) or not tasks:
        problems.append("ledger has no tasks")

    for task in tasks:
        tid = task.get("id", "<missing id>")
        for field in REQUIRED_FIELDS:
            if field not in task:
                problems.append(f"{tid}: missing field '{field}'")
        if tid in seen:
            problems.append(f"{tid}: duplicate id")
        seen.add(tid)
        if task.get("status") not in STATUSES:
            problems.append(f"{tid}: invalid status '{task.get('status')}'")
        if task.get("area") not in AREAS:
            problems.append(f"{tid}: invalid area '{task.get('area')}'")
        if not task.get("owned_paths"):
            problems.append(f"{tid}: no owned_paths (ownership is the point)")
        if not task.get("acceptance"):
            problems.append(f"{tid}: no acceptance commands")
        for entry in task.get("acceptance", []):
            if not isinstance(entry, dict) or not entry.get("command"):
                problems.append(f"{tid}: acceptance entries need a 'command'")
        if task.get("status") == "proposed" and task.get("approval") not in ("owner", "none"):
            problems.append(f"{tid}: 'approval' must be 'owner' or 'none'")
        for pattern in task.get("owned_paths", []):
            if matches(pattern, protected_patterns()) or any(
                fnmatch.fnmatch(pattern, prot) or fnmatch.fnmatch(prot, pattern)
                for prot in protected_patterns()
            ):
                if task.get("approval") != "owner":
                    problems.append(
                        f"{tid}: owns protected path '{pattern}' but approval is '{task.get('approval')}'"
                    )

    problems.extend(cycle_check(tasks))

    in_progress = [task["id"] for task in tasks if task.get("status") == "in_progress"]
    if len(in_progress) > 1:
        problems.append("more than one packet in progress: " + ", ".join(in_progress))

    if problems:
        for problem in problems:
            print(f"  - {problem}")
        return fail(f"ledger invalid ({len(problems)} problem(s))")

    print(f"ledger ok: {len(tasks)} packets, "
          f"{sum(1 for t in tasks if t.get('status') == 'proposed')} proposed, "
          f"{len(in_progress)} in progress, "
          f"{sum(1 for t in tasks if t.get('status') == 'done')} done")
    return 0


def cmd_plan(args: argparse.Namespace) -> int:
    data = load()
    tasks = data.get("tasks", [])
    status = {task["id"]: task.get("status") for task in tasks}
    # "In flight" means started. An approved-but-unstarted packet is a candidate, not a holder of
    # the lease: treating it as in flight made the planner report each packet colliding with itself.
    live = [task for task in tasks if task.get("status") == "in_progress"]
    queued = [task for task in tasks if task.get("status") == "approved"]

    print("in flight:")
    if not live:
        print("  (nothing)")
    for task in live:
        print(f"  {task['id']:<32} {task.get('status'):<12} {task.get('area')}")

    print("\nready (approved, dependencies done; overlapping ones serialise):")
    ready = []
    claimed = list(live)
    for task in queued:
        unmet = [dep for dep in task.get("depends_on", []) if status.get(dep) != "done"]
        if unmet:
            continue
        blockers = [(other, overlap(task, other)) for other in claimed]
        blockers = [(other, shared) for other, shared in blockers if shared]
        if blockers:
            for other, shared in blockers:
                print(f"  {task['id']}: serialised behind {other['id']} (shared: {', '.join(shared[:3])})")
            continue
        ready.append(task["id"])
        claimed.append(task)
        print(f"  {task['id']}  ({task.get('area')})")
    if not ready:
        print("  (nothing approved and unblocked)")

    print("\nawaiting the owner:")
    for task in tasks:
        if task.get("status") == "proposed":
            print(f"  {task['id']}  ({task.get('area')}) — approval: {task.get('approval')}")
    blocked = [task for task in tasks if task.get("status") == "blocked"]
    if blocked:
        print("\nblocked:")
        for task in blocked:
            print(f"  {task['id']}: {task.get('blocked_reason', 'no reason recorded')}")
    return 0


def cmd_status(args: argparse.Namespace) -> int:
    data = load()
    tasks = data.get("tasks", [])
    print(f"{'id':<32} {'area':<10} {'status':<12} {'deps':<6} paths")
    print("-" * 84)
    for task in tasks:
        deps = ",".join(task.get("depends_on", [])) or "-"
        print(f"{task['id']:<32} {task.get('area', '?'):<10} {task.get('status', '?'):<12} "
              f"{deps:<6} {len(task.get('owned_paths', []))}")
    return 0


def cmd_start(args: argparse.Namespace) -> int:
    data = load()
    tasks = data.get("tasks", [])
    task = task_by_id(data, args.id)
    if task.get("status") != "approved":
        return fail(f"{args.id} is '{task.get('status')}', not 'approved' — the owner approves, not the coordinator")

    status = {other["id"]: other.get("status") for other in tasks}
    unmet = [dep for dep in task.get("depends_on", []) if status.get(dep) != "done"]
    if unmet:
        return fail(f"{args.id} has unmet dependencies: {', '.join(unmet)}")

    for other in tasks:
        if other is task or other.get("status") not in LIVE:
            continue
        shared = overlap(task, other)
        if shared:
            return fail(f"{args.id} collides with {other['id']} on: {', '.join(shared[:5])}")

    task["status"] = "in_progress"
    task["started_at"] = _dt.datetime.now(_dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    save(data)
    print(f"started {args.id} ({task.get('area')}); owned paths: {len(task['owned_paths'])}")
    return 0


def cmd_check(args: argparse.Namespace) -> int:
    data = load()
    task = task_by_id(data, args.id)
    base = args.base
    changed = changed_paths(base)

    violations = [path for path in changed
                  if not matches(path, task.get("owned_paths", [])) and not matches(path, ALWAYS_ALLOWED)]
    protected = [path for path in changed
                 if matches(path, protected_patterns()) and not matches(path, ALWAYS_ALLOWED)]

    print(f"{args.id}: {len(changed)} changed path(s) vs {base}")
    for path in changed:
        print(f"  {'P' if path in protected else ' '} {path}")

    code = 0
    if violations:
        print("\noutside the packet's ownership:")
        for path in violations:
            print(f"  - {path}")
        code = fail("diff escapes owned_paths — split the packet or extend the lease", 1)
    if protected and not args.allow_protected:
        code = fail("diff touches protected paths; the owner must approve this explicitly", 1)
    elif protected:
        print("\nNOTE: protected paths changed with --allow-protected; record the approval in the log")

    if args.run:
        for entry in task.get("acceptance", []):
            command = entry["command"]
            print(f"\n$ {command}\n  ({entry.get('what', 'acceptance')})")
            result = subprocess.run(command, cwd=REPO, shell=True, capture_output=True, text=True)
            tail = (result.stdout + result.stderr).strip().splitlines()[-6:]
            for line in tail:
                print(f"  | {line}")
            if result.returncode != 0:
                print(f"  -> exit {result.returncode}: FAILED")
                code = 1
            else:
                print("  -> ok")
    return code


def cmd_done(args: argparse.Namespace) -> int:
    data = load()
    task = task_by_id(data, args.id)
    if task.get("status") != "in_progress":
        return fail(f"{args.id} is '{task.get('status')}'; only an in-progress packet can be closed")
    if not args.verified.strip():
        return fail("--verified is required: state what was run and what it showed")

    task["status"] = "done"
    task["verified_at"] = _dt.datetime.now(_dt.timezone.utc).strftime("%Y-%m-%d")
    task["verification"] = args.verified.strip()
    save(data)

    stamp = _dt.datetime.now(_dt.timezone.utc).strftime("%Y-%m-%d %H:%MZ")
    line = f"- `{stamp}` **{args.id}** ({task.get('area')}) — {args.verified.strip()}\n"
    header_needed = not os.path.exists(LOG)
    with open(LOG, "a", encoding="utf-8") as handle:
        if header_needed:
            handle.write("# Integration log\n\n")
        handle.write(line)
    print(f"closed {args.id}; logged to {os.path.relpath(LOG, REPO)}")
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Coordinator ledger for single-agent work.")
    sub = parser.add_subparsers(dest="command", required=True)

    sub.add_parser("validate").set_defaults(func=cmd_validate)
    sub.add_parser("plan").set_defaults(func=cmd_plan)
    sub.add_parser("status").set_defaults(func=cmd_status)

    start = sub.add_parser("start")
    start.add_argument("id")
    start.set_defaults(func=cmd_start)

    check = sub.add_parser("check")
    check.add_argument("id")
    check.add_argument("--base", default="HEAD", help="git revision the packet's diff is measured from")
    check.add_argument("--run", action="store_true", help="execute the acceptance commands")
    check.add_argument("--allow-protected", action="store_true")
    check.set_defaults(func=cmd_check)

    done = sub.add_parser("done")
    done.add_argument("id")
    done.add_argument("--verified", default="", help="what was run, on which machine, with what result")
    done.set_defaults(func=cmd_done)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
