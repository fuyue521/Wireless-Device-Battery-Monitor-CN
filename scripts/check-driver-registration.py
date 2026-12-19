#!/usr/bin/env python3
"""Fail when a device driver drifts out of the declaration/registration chain.

Every public Poll* driver must be declared exactly once in src/drivers/drivers.h, defined once
under src/drivers/, and called from the Windows (src/devices.cpp) or Linux
(src/linux/devices_linux.cpp) poll order.
"""
import re
import sys
from collections import Counter
from pathlib import Path

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
header = root / "src" / "drivers" / "drivers.h"
if not header.is_file():
    print(f"error: missing {header}", file=sys.stderr)
    raise SystemExit(2)

decl_re = re.compile(r"^\s*void\s+(Poll\w+)\s*\(\s*PollContext\s*&", re.M)
def_re = re.compile(r"^void\s+(Poll\w+)\s*\(\s*PollContext\s*&", re.M)

declarations = decl_re.findall(header.read_text(encoding="utf-8"))
counts = Counter(declarations)
duplicates = sorted(name for name, count in counts.items() if count > 1)
errors = []
if duplicates:
    errors.append(
        "duplicate Poll* declarations in src/drivers/drivers.h: " + ", ".join(duplicates)
    )

declared = set(declarations)
definitions = {}
for path in sorted((root / "src" / "drivers").glob("*.cpp")):
    names = def_re.findall(path.read_text(encoding="utf-8", errors="replace"))
    if names and not any(name in declared for name in names):
        errors.append(
            f"{path.relative_to(root)}: defines {', '.join(names)} but none is declared in src/drivers/drivers.h"
        )
    for name in names:
        definitions.setdefault(name, []).append(path.relative_to(root).as_posix())

for name in sorted(declared):
    files = definitions.get(name, [])
    if len(files) != 1:
        if not files:
            errors.append(f"{name}: declared in src/drivers/drivers.h but not defined anywhere in src/drivers/")
        else:
            errors.append(f"{name}: defined more than once: {', '.join(files)}")

def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)

calls = {}
for rel in ("src/devices.cpp", "src/linux/devices_linux.cpp"):
    path = root / rel
    if path.is_file():
        calls[rel] = strip_comments(path.read_text(encoding="utf-8", errors="replace"))

for name in sorted(declared):
    if not any(re.search(rf"\b{re.escape(name)}\s*\(", text) for text in calls.values()):
        errors.append(
            f"{name}: declared in src/drivers/drivers.h but not called from src/devices.cpp or src/linux/devices_linux.cpp"
        )

if errors:
    for error in errors:
        print("error: " + error, file=sys.stderr)
    raise SystemExit(1)

print(f"driver registration: {len(declared)} Poll* drivers declared, defined and wired in poll order")
