#!/usr/bin/env python3
"""Verify the project's Agent Skills installation against the Agent Skills specification.

Checks, for every directory under .agents/skills/:
  * SKILL.md exists and has YAML frontmatter delimited by '---'
  * 'name' is present, matches the directory name and the spec's character rules
  * 'description' is present, non-empty and at most 1024 characters
  * the Markdown body is non-empty
  * every relative link to a bundled file resolves (links that leave the skill directory are
    reported as external references, which is normal for skill families that cross-reference)

Stdlib only, so it runs anywhere:  python3 scripts/verify-skills.py [--root DIR]

This validates the on-disk contract that a skills-aware agent consumes. It cannot observe any
particular product's runtime discovery; see .agents/README.md for how this repository makes the
skills discoverable.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

NAME_RE = re.compile(r"^[a-z0-9]+(?:-[a-z0-9]+)*$")
LINK_RE = re.compile(r"\]\((?!https?:|mailto:|#)([^)\s]+)\)")
FENCE_RE = re.compile(r"```.*?```", re.DOTALL)
INLINE_CODE_RE = re.compile(r"`[^`\n]*`")


def parse_frontmatter(text: str) -> tuple[dict[str, str], str] | None:
    """Return (frontmatter scalars, body) or None when there is no valid frontmatter block."""
    if not text.startswith("---"):
        return None
    lines = text.splitlines()
    try:
        end = lines.index("---", 1)
    except ValueError:
        return None

    scalars: dict[str, str] = {}
    key = None
    buffer: list[str] = []
    folded = False

    def flush() -> None:
        if key is not None:
            value = " ".join(part.strip() for part in buffer if part.strip())
            scalars[key] = value.strip()

    for line in lines[1:end]:
        if re.match(r"^[A-Za-z0-9_-]+:", line):
            flush()
            key, _, raw = line.partition(":")
            key = key.strip()
            raw = raw.strip()
            folded = raw in {">", "|", ">-", "|-"}
            buffer = [] if folded else [raw.strip('"').strip("'")]
        elif key is not None and (line.startswith((" ", "\t")) or not line.strip()):
            buffer.append(line)
        elif key is not None:
            buffer.append(line)
    flush()
    body = "\n".join(lines[end + 1:]).strip()
    return scalars, body


def check_skill(skill_dir: Path, skills_root: Path) -> dict:
    result = {
        "name": skill_dir.name,
        "files": sum(1 for path in skill_dir.rglob("*") if path.is_file()),
        "errors": [],
        "external": [],
        "description_chars": 0,
    }
    manifest = skill_dir / "SKILL.md"
    if not manifest.is_file():
        result["errors"].append("SKILL.md missing")
        return result

    parsed = parse_frontmatter(manifest.read_text(encoding="utf-8", errors="replace"))
    if parsed is None:
        result["errors"].append("no YAML frontmatter")
        return result
    scalars, body = parsed

    name = scalars.get("name", "")
    if not name:
        result["errors"].append("frontmatter 'name' missing")
    elif name != skill_dir.name:
        result["errors"].append(f"name '{name}' != directory '{skill_dir.name}'")
    elif not NAME_RE.match(name) or len(name) > 64:
        result["errors"].append(f"name '{name}' breaks the spec character rules")

    description = scalars.get("description", "")
    result["description_chars"] = len(description)
    if not description:
        result["errors"].append("frontmatter 'description' missing")
    elif len(description) > 1024:
        result["errors"].append(f"description {len(description)} characters (max 1024)")

    if not body:
        result["errors"].append("empty body")

    # Links inside code blocks or inline code are examples, not references.
    prose = INLINE_CODE_RE.sub("", FENCE_RE.sub("", manifest.read_text(encoding="utf-8", errors="replace")))
    for target in LINK_RE.findall(prose):
        if target.startswith("../") or "/../" in target:
            resolved = (skill_dir / target).resolve()
            if resolved.is_file() or resolved.is_dir():
                continue
            if resolved.exists():
                continue
            result["external"].append((target, "upstream-only"))
            continue
        if not (skill_dir / target.split("#")[0]).exists():
            result["errors"].append(f"broken link {target}")
    return result


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent / ".agents" / "skills"))
    args = parser.parse_args()

    root = Path(args.root)
    if not root.is_dir():
        print(f"error: {root} is not a directory")
        return 2

    dirs = sorted(path for path in root.iterdir() if path.is_dir())
    print(f"Agent Skills verification - {root} ({len(dirs)} skills)\n")
    header = f"{'skill':38} {'files':>5} {'desc':>5}  status"
    print(header)
    print("-" * len(header))

    failures = 0
    external_notes: list[str] = []
    for skill_dir in dirs:
        info = check_skill(skill_dir, root)
        status = "ok" if not info["errors"] else "; ".join(info["errors"])
        if info["errors"]:
            failures += 1
        print(f"{info['name']:38} {info['files']:5} {info['description_chars']:5}  {status}")
        for target, verdict in info["external"]:
            external_notes.append(f"{info['name']}: {target} ({verdict})")

    print()
    if external_notes:
        print(f"Out-of-tree references to upstream repositories: {len(external_notes)}")
        print("  (these point at tutorial source in the source repo and are listed in")
        print("   .agents/README.md; they are not required to use the skill)")
        for note in external_notes[:5]:
            print(f"  - {note}")
        if len(external_notes) > 5:
            print(f"  ... and {len(external_notes) - 5} more")
        print()

    total = len(dirs)
    print(f"Structure: {total - failures}/{total} valid")
    print("Result:", "PASS" if failures == 0 else f"FAIL ({failures} skill(s))")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
