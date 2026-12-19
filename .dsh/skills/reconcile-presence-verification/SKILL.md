---
name: reconcile-presence-verification
description: "Bounded exhaustive verification of the device reconciler's presence rules in src/reconcile.cpp. Use when changing Reconciler::Reconcile, session aging, grace/miss/suspect removal, or the legacy observation adapter."
---

# Reconcile presence verification

Use this skill whenever a change touches how the tray's reconciled device snapshots decide that
a device is present, asleep, in grace, missing, or removed.

## The property

**A device may leave the reconciled snapshot only after two consecutive non-suspect missing
rounds, and only after its protocol-declared grace window has ended.**

Three user-visible harms follow from breaking it:

- Removing on a suspect round makes every icon blink out while a receiver locks HID enumeration
  (the "lose several devices at once" pass).
- Removing after one miss drops a device because of a single bad poll.
- Removing while `graceSec` is still active makes a sleeping wireless mouse or headset disappear
  instead of dimming with its last value.

When a missing device is kept by grace, the snapshot must keep its `lastPercent`, mark
`status.asleep = true`, `grace = true`, and report current `status.percent == -1`.

## Run

From the repository root on this Windows machine (the same MSYS2 toolchain as `make test`):

```powershell
$env:PATH='C:\msys64\mingw64\bin;C:\msys64\usr\bin;'+$env:PATH
bash .dsh/skills/reconcile-presence-verification/run-check.sh
```

On a Unix machine with a C++17 `g++` on `PATH`, run the same script directly:

```sh
bash .dsh/skills/reconcile-presence-verification/run-check.sh
```

The script compiles the repository's real `src/identity.cpp`, `src/reconcile.cpp`, and
`src/legacy_observations.cpp` together with `check_reconcile_presence.cpp` into
`build/reconcile_presence_check.exe`, prints the compiler version, and runs the check.

- Exit `0`: `PASS: no violation in scope ...`
- Exit `1`: `VIOLATION: ...` followed by a counterexample (a concrete round sequence).

The check takes about 8 seconds including compilation (g++ 16.2.0, C++17, no external
tools/libraries).

## How it is checked

No C++ model checker or proof assistant is installed in this repository's toolchain. This is an
exhaustive bounded check of the **real code**, not a hand model: `check_reconcile_presence.cpp`
constructs `DeviceStatus` values, passes them through the real `ObservationFromLegacy`, and calls
`Reconciler::Reconcile` for every generated sequence.

Scope of the exhaustive enumeration:

- 3 legacy observations (`verify:dev0`, `verify:dev1`, `verify:dev2`); dev1 has `graceSec = 5`,
  dev0/dev2 have `graceSec = 0`; all are connected and report 50/51/52%.
- Every sequence of up to **4 poll rounds**.
- Each round is one of `2^3` observation subsets (including empty) times one of 3 clock deltas
  (`0`, `3000`, `5000` ms), i.e. 24 actions per round.
- 346,201 root paths (sequence prefixes) and 1,369,752 round transitions are checked.

The harness exits on the first violation, in shortest/lexicographic path order, and prints the
round sequence with elapsed time, present devices, and the failed rule.

For the target on a second machine, the whole model is the `BaseObservation`, `CheckRound`, and
the `kMaxRounds`/`kDeltas` constants at the top of `check_reconcile_presence.cpp`. Changing those
constants changes the scope; update the counts in this skill when you do.

## Read a counterexample

A counterexample is an ordinary sequence of poll rounds, for example:

```
round 1: +0 ms (t=0 ms), present = [verify:dev0]
round 2: +0 ms (t=0 ms), present = []
round 3: +0 ms (t=0 ms), present = []
```

Rules map directly to `Reconciler::Reconcile` in `src/reconcile.cpp`:

- `result.suspectRound` is computed from the previous and current raw observation counts near
  the top of `Reconcile`; the aging loop uses `!result.suspectRound` in the `gone` expression.
- `inGrace` uses `status.graceSec > 0 && status.connected && nowMs >= lastSeenMs && elapsed <
  graceSec * 1000`.
- `gone` additionally requires `snapshot.miss >= 2`.

Replay the printed rounds against those lines and report the finding in plain words. **Do not
weaken the property or the harness to make it pass, and do not change product code unless the
user asks for the fix.** If the behavior change is intentional, update the property in
`check_reconcile_presence.cpp` and the corresponding tests first, then rerun and record the new
scope.

## Coverage record and sync commit

Last confirmed to describe the covered code at commit **`a3fa14e`** (`feat/524-persistent-identity`
branch; the presence code is also unchanged by the driver batch merges in `integration/517-524`).

Covered code:

- `src/reconcile.cpp`: `Reconciler::Reconcile` (suspect-round calculation around lines 235,
  aging/grace/removal loop around lines 401–410), `SameConnection`, `CandidateKey`,
  `SnapshotFromObservation`.
- `src/reconcile.h`: `DeviceObservation`, `DeviceSnapshot`, `Reconciler`, `ReconcileChangeKind`.
- `src/identity.h` / `src/identity.cpp`: `MakeIdentity` and the identity fields used for keys.
- `src/legacy_observations.h` / `src/legacy_observations.cpp`: `ObservationFromLegacy` (the
  harness builds observations through it).
- `src/devices.h`: `DeviceStatus` / `DeviceKind`.

Before acting on a change, check whether the covered code moved after the sync commit:

```bash
git diff --stat a3fa14e..HEAD -- src/reconcile.cpp src/reconcile.h src/identity.cpp src/identity.h src/legacy_observations.cpp src/legacy_observations.h src/devices.h
```

If that output is non-empty, read the diff. If it changes the covered presence/identity
behavior, rerun the check and update this skill's scope or harness; only move the sync commit
forward after confirming the verification still describes the code at the new commit. A change
that only touches drivers, README, or UI should still leave the covered code, so the check
remains valid; record the new commit only when you have confirmed that.

## Evidence that the check can fail

Before handoff the check was run on three scratch faults in `src/reconcile.cpp`, then reverted:

- Removing `!result.suspectRound` from the `gone` condition: caught a removal on a suspect
  round (`verify:dev0`).
- Changing `snapshot.miss >= 2` to `>= 1`: caught a removal with fewer than two misses.
- Disabling the grace condition (`status.graceSec > 0` → `< 0`): caught a device kept by grace
  not marked asleep/unavailable.

Baseline was re-run after reverting all three and passed with the counts above.

## What this does not cover

- Structured/cross-source observations, containers, instance suffixes, duplicate-source merging,
  or offline-residual/merged-session removal; the harness uses 3 distinct legacy identities only.
- More than 3 devices, more than 4 rounds, or clock deltas other than 0/3000/5000 ms.
- Threading/UI delivery (the reconciler is deliberately serial and clock-injected), real HID
  enumeration, tray/widget rendering, or persistence/settings aliases.
- Any promise other than the presence-removal and grace-state property above.
