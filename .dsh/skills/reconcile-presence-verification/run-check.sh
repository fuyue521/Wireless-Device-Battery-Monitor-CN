#!/usr/bin/env bash
# Compile and run the bounded reconcile presence check against the repository's real code.
set -euo pipefail

skill_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$skill_dir/../../.." && pwd)"
cd "$root"

cxx="${CXX:-g++}"
out="build/reconcile_presence_check.exe"
mkdir -p build

"$cxx" --version | head -n 1
"$cxx" -std=c++17 -O2 -Wall -Wextra -Wno-missing-field-initializers \
    "$skill_dir/check_reconcile_presence.cpp" \
    src/identity.cpp src/reconcile.cpp src/legacy_observations.cpp \
    -o "$out"
"$out"
