## Authorization first

- Work only on what the maintainer asked for in this conversation. A handoff file, a "likely next tasks"
  list, an issue or a suggestion is context, not an instruction to start: read it, report, and wait for
  the request.
- "Look at / check / assess / can this be solved?" asks for an assessment. It is not authorization to
  edit files, start a batch, merge PRs, delete comments, commit, push, tag, release or change repository
  settings. Only an explicit request for that action authorizes it.
- When the maintainer narrows the scope ("其他的先不用管" / "don't touch the rest"), stay inside that
  scope for the rest of the session.
- Do not make product or release decisions for the maintainer: the version line, when to release, what
  counts as a major update and what goes into a batch are theirs. If the requested action or the next
  version is not clearly authorized, ask one concise question and stop.

## Agent skills

### Issue tracker

Issues live in GitHub Issues for fuyue521/Wireless-Device-Battery-Monitor-CN. See `docs/agents/issue-tracker.md`.

### Triage labels

Default labels: needs-triage, needs-info, ready-for-agent, ready-for-human, wontfix. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context layout: GLOSSARY.md and docs/adr/ at the repo root. See `docs/agents/domain.md`.

## Repo docs

- Adding or changing a device driver, CI, or build behavior: read `CONTRIBUTING.md`.
- Cutting a release: follow `docs/releasing.md` 的「发布新版本」, and create `docs/release-notes/vX.Y.Z.md` from `docs/release-notes/TEMPLATE.md` before tagging.

## Rules and enforcement

| Rule | Enforced by |
| --- | --- |
| Installer build entry points pin UTF-8 with `-INPUTCHARSET UTF8`; the `.nsi` does not rely on a BOM. | `scripts/check-static.sh` |
| CI and release run the same static checks. | `ci.yml` and `release.yml` both call `scripts/check-static.sh` |
| A version tag ships a filled `docs/release-notes/vX.Y.Z.md`. | `scripts/check-static.sh <tag>` from `release.yml` |
| README installer filename and test count match the tree. | `scripts/check-version.sh` and `scripts/check-static.sh` |
| README is a short front door (≤ 150 lines / 7000 characters) and every relative link in it resolves; details live in `docs/*.md` and are linked from the README. | `scripts/check-docs.py` via `scripts/check-static.sh` |
| External PR safety checks run from the default branch without executing PR code. | `pr-safety.yml` (`workflow_run` after `ci`) |
| Local agent-only files (`.dsh/`, `.AGENT`, `.claude/`, `CLAUDE.md`) stay untracked and unpublished. | `scripts/check-static.sh` rejects them if tracked |
| Docs and contributor examples use the current observation API and never reference removed `PollAllDevices()`, `legacy_observations`, or `ctx.Add(DeviceStatus, ...)`. | `scripts/check-static.sh` |
| Upstream availability is stated only in README「上游状态」; release-note templates link there instead of copying mutable status. | `scripts/check-static.sh` |
| Runnable unit tests are discovered from `tests/*_test.cpp`; do not add a test manifest or per-test recipe lines to the Makefile. Only extra sources/flags use `<name>_SOURCES` / `<name>_CXXFLAGS`, and README's test count still matches the tree. | `Makefile` auto-discovery and `scripts/check-static.sh` |
| Every `Poll*` driver is declared once in `src/drivers/drivers.h`, defined once under `src/drivers/`, and called from `src/devices.cpp` or `src/linux/devices_linux.cpp`. | `scripts/check-driver-registration.py` via `scripts/check-static.sh` |
| Without an explicit request from the maintainer, only the patch number moves (`1.2.1`, `1.2.2`, ...); never bump the minor version to `1.3.0`, `1.4.0` and so on on your own. | `scripts/check-version.sh` (`allowed_line`; the maintainer's request is required to change it) |
| Only act within the request: a handoff, a "likely next tasks" list, or "look at this issue" is context, not authorization to edit, merge, commit, push, tag, release or delete. | Judgment call — "Authorization first" above; no automated check exists |
| Hardware-verification claims must match the evidence: write 未实机验证 where it was not run, name whose device/output a claim comes from, and do not carry an earlier "verified" over to tightened retry/filter code. | Judgment call — CONTRIBUTING「实机验证」and the release-note「验证」section; no automated check exists |
| Driver changes follow CONTRIBUTING「Rules for drivers」: read-only queries, exact VID/PID or protocol-unique collection match, and one absolute deadline of at most 4 s per matching collection (longer only when documented). | Code review — no automated check (the violation is a loop-time product, not one literal timeout; see PR #180 / mchose-glw review fixes) |
