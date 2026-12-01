#!/usr/bin/env python3
"""Asserts the owner's two rendering/hardware policy statements in AGENTS.md, verbatim.

Why a script instead of trust: these two sentences decide what every future agent may build. They
were corrected on 2026-12-01 after contradicting approved direction (Vulkan backend at P6; the A17 as
a floor). A silent edit must fail loudly, in CI and locally.

    python3 scripts/verify-agent-policy.py        # exit 0 = policy intact

Wire into CI when .github/workflows changes are approved (packet qa-ci-sanitizer-job is separate).
"""

import pathlib
import sys

STATEMENTS = [
    (
        "rendering architecture",
        "The engine must use a scalable, backend-independent rendering architecture. OpenGL ES 3.0 is "
        "the current Android backend, not the engine's graphics ceiling. The architecture must "
        "accommodate future Vulkan and other rendering backends without requiring them to be "
        "implemented immediately.",
    ),
    (
        "reference hardware",
        "Samsung Galaxy A17 5G / Mali-G68 is the minimum development and compatibility reference, not "
        "the engine's performance or graphics ceiling. The engine must scale to more capable hardware.",
    ),
]

# The file wraps prose across lines; compare on normalised whitespace.
def normalise(text: str) -> str:
    return " ".join(text.split())


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    agent_doc = root / "AGENTS.md"
    if not agent_doc.is_file():
        print("error: AGENTS.md is missing", file=sys.stderr)
        return 1
    document = normalise(agent_doc.read_text(encoding="utf-8"))
    failures = 0
    for name, statement in STATEMENTS:
        if normalise(statement) in document:
            print(f"ok   {name} policy present")
        else:
            failures += 1
            print(f"MISSING {name} policy: {statement}", file=sys.stderr)
    if failures:
        print(
            f"\n{failures} owner policy statement(s) missing or altered. This is a protected decision: "
            "ask the owner before changing it.",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
