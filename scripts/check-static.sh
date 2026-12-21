#!/usr/bin/env bash
# Static checks shared by ci.yml and release.yml.
# Usage: scripts/check-static.sh [tag]
set -euo pipefail

cd "$(dirname "$0")/.."
tag="${1:-}"

# The version lives in the installer, res/app.rc and the README download filename.
if [ -n "$tag" ]; then
  bash scripts/check-version.sh "$tag"
else
  bash scripts/check-version.sh
fi

# Pick a working Python 3 interpreter: Windows ships python, Ubuntu ships python3.
# Skip the Windows Store stub, whose python3 alias can open the Store instead of running.
py=""
for candidate in python python3; do
  candidate_path=$(command -v "$candidate" 2>/dev/null || true)
  case "$candidate_path" in
    *WindowsApps*) continue ;;
  esac
  if [ -n "$candidate_path" ] &&
     "$candidate" -c 'import sys; raise SystemExit(0 if sys.version_info.major == 3 else 1)' >/dev/null 2>&1; then
    py="$candidate"
    break
  fi
done
if [ -z "$py" ]; then
  echo "error: Python 3 is required for scripts/check-lang.py" >&2
  exit 1
fi
"$py" scripts/check-lang.py
"$py" scripts/check-driver-registration.py
# README is the front door: keep it short, with working relative links (scripts/check-docs.py).
"$py" scripts/check-docs.py

# README test counts must match the tests the Windows target actually runs (linux_hid_test is skipped).
test_count=$(ls tests/*_test.cpp | grep -v 'linux_hid_test\.cpp$' | wc -l | tr -d ' ')
readme_counts=$(grep -oE '[0-9]+ 个单元测试' README.md | awk '{print $1}' | sort -u || true)
if [ -z "$readme_counts" ] || printf '%s\n' "$readme_counts" | grep -vx "$test_count" >/dev/null; then
  echo "error: README test count does not match the $test_count runnable tests in tests/*_test.cpp" >&2
  exit 1
fi

# Build output must stay out of the repository.
tracked=$(git ls-files '*.exe' '*.o' '*.dll' '*.zip' 'dist/*' 'build/*' | head -n 20)
if [ -n "$tracked" ]; then
  echo "error: build output is tracked by git:" >&2
  echo "$tracked" >&2
  exit 1
fi

# Local agent-only notes/skills stay on the machine; they must not be published.
tracked_local=$(git ls-files -- '.dsh' '.dsh/**' '.AGENT' '.claude' '.claude/**' 'CLAUDE.md' | head -n 20)
if [ -n "$tracked_local" ]; then
  echo "error: local agent-only files must stay untracked/unpublished:" >&2
  printf '%s\n' "$tracked_local" >&2
  exit 1
fi

# Living docs/contributor examples must not show removed observation APIs.
stale_docs=$(grep -rnE 'PollAllDevices\(|legacy_observations|ctx\.Add\(s,|DeviceStatus s;' \
  README.md CONTRIBUTING.md installer/README.txt docs/*.md docs/agents/*.md 2>/dev/null || true)
if [ -n "$stale_docs" ]; then
  echo "error: docs/contributor examples reference removed observation APIs:" >&2
  printf '%s\n' "$stale_docs" >&2
  exit 1
fi

# Upstream availability is external state with one source (README「上游状态」). The release-note
# template must link there instead of copying a status that goes stale.
if ! grep -q '^### 上游状态' README.md; then
  echo "error: README.md is missing the「上游状态」section" >&2
  exit 1
fi
stale_template=$(grep -nE '失联|无法访问|不可访问|已 404|返回 404|上游仓库已' docs/release-notes/TEMPLATE.md 2>/dev/null || true)
if [ -n "$stale_template" ]; then
  echo "error: docs/release-notes/TEMPLATE.md duplicates mutable upstream status;" >&2
  echo "       link to README.md「上游状态」 instead:" >&2
  printf '%s\n' "$stale_template" >&2
  exit 1
fi
if ! grep -q 'README.md.*上游状态' docs/release-notes/TEMPLATE.md; then
  echo "error: docs/release-notes/TEMPLATE.md must link to README.md「上游状态」" >&2
  exit 1
fi

# Every makensis invocation pins UTF-8 explicitly; the .nsi must not depend on a BOM.
makensis_calls=$(
  {
    grep -nE '^[[:space:]]*makensis([[:space:]]|$)' installer/*.cmd 2>/dev/null || true
    grep -nE '^[[:space:]]*run:[[:space:]]*makensis([[:space:]]|$)' .github/workflows/*.yml 2>/dev/null || true
  }
)
if [ -z "$makensis_calls" ]; then
  echo "error: no makensis invocation found in installer/*.cmd or .github/workflows/*.yml" >&2
  exit 1
fi
if printf '%s\n' "$makensis_calls" | grep -v -- '-INPUTCHARSET UTF8' >/dev/null; then
  echo "error: every makensis invocation must pass -INPUTCHARSET UTF8:" >&2
  printf '%s\n' "$makensis_calls" | grep -v -- '-INPUTCHARSET UTF8' >&2
  exit 1
fi

# A tagged release needs filled-in notes generated from docs/release-notes/TEMPLATE.md.
if [ -n "$tag" ]; then
  notes="docs/release-notes/${tag}.md"
  if [ ! -f "$notes" ]; then
    echo "error: missing release notes: $notes (copy docs/release-notes/TEMPLATE.md and fill it in before tagging)" >&2
    exit 1
  fi
  if ! grep -q '[^[:space:]]' "$notes"; then
    echo "error: empty release notes: $notes" >&2
    exit 1
  fi
  if grep -Eq 'X\.Y\.Z|YYYY-MM-DD|\{\{' "$notes"; then
    echo "error: release notes still contain template placeholders: $notes" >&2
    exit 1
  fi
fi
