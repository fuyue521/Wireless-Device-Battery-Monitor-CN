#!/usr/bin/env python3
"""Keep README.md the front door, and its relative links real.

The README once grew past 280 lines by collecting four audiences' material:
user docs, build instructions, release runbooks and the GPL modification
record. Details belong in docs/*.md and are linked from the README; this check
fails when the front page grows past its budget or a relative link rots.

Usage: check-docs.py [file]   (the file argument exists to prove the check
fails on the old README; without it the README and the guides it links to are
checked together.)
"""
from pathlib import Path
import re
import sys
import urllib.parse

ROOT = Path(__file__).resolve().parent.parent
MAX_LINES = 150
MAX_CHARS = 7000
GUIDES = ("docs/usage.md", "docs/devices.md", "docs/development.md", "docs/releasing.md", "docs/changes.md")

LINK = re.compile(r"!?\[[^\]]*\]\(\s*<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\s*\)")
IMG = re.compile(r"<img\b[^>]*\bsrc\s*=\s*\"([^\"]+)\"", re.IGNORECASE)


def check(path: Path, enforce_budget: bool):
    text = path.read_text(encoding="utf-8")
    problems = []
    lines = len(text.splitlines())

    if enforce_budget and lines > MAX_LINES:
        problems.append(
            f"{path.name} is {lines} lines (limit {MAX_LINES}). Keep it a front door: "
            "move detail into docs/*.md and link it from the README."
        )
    if enforce_budget and len(text) > MAX_CHARS:
        problems.append(
            f"{path.name} is {len(text)} characters (limit {MAX_CHARS}). Keep it a front door: "
            "move detail into docs/*.md and link it from the README."
        )

    targets = [m.group(1) for m in LINK.finditer(text)] + IMG.findall(text)
    checked = set()
    for target in targets:
        target = target.strip()
        if target.startswith("<") and target.endswith(">"):
            target = target[1:-1]
        if not target or target.startswith("#") or "://" in target or target.startswith("mailto:"):
            continue
        relative = urllib.parse.unquote(target.split("#", 1)[0].split("?", 1)[0])
        if not relative or relative in checked:
            continue
        checked.add(relative)
        if not (path.parent / relative).exists():
            problems.append(f"{path.name}: relative link target does not exist: {target}")

    return problems, lines, len(text), len(checked)


def main() -> int:
    if len(sys.argv) > 1:
        files = [(Path(sys.argv[1]), True)]
    else:
        files = [(ROOT / "README.md", True)] + [(ROOT / guide, False) for guide in GUIDES]

    failed = False
    summary = []
    for path, enforce_budget in files:
        problems, lines, chars, links = check(path, enforce_budget)
        for problem in problems:
            print("error: " + problem, file=sys.stderr)
            failed = True
        if path.name == "README.md":
            summary.append(f"{path.name}: {lines} lines, {chars} characters, {links} relative links resolve")
        elif enforce_budget:
            summary.append(f"{path.name}: {lines} lines, {chars} characters, {links} relative links")
    if failed:
        return 1
    print("README docs check: " + "; ".join(summary) + f"; {len(files) - 1} guides clean")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
