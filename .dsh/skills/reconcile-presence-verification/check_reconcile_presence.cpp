// Exhaustively drives the real Reconciler over every bounded round sequence and checks one
// presence-safety property: a legacy device may leave the snapshot only after two consecutive
// non-suspect missing rounds and only after its grace window has ended.
//
// This is NOT a hand model of the reconciler. It compiles the repository's actual
// src/reconcile.cpp / src/identity.cpp / src/legacy_observations.cpp and calls
// Reconciler::Reconcile for each generated round sequence.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../../src/identity.h"
#include "../../../src/reconcile.h"

namespace {

constexpr int kDevices = 3;
constexpr int kMaxRounds = 4;
const unsigned long long kDeltas[] = { 0, 3000, 5000 };

struct Step {
    unsigned presentMask = 0;  // bit i set means device i is reported this round
    unsigned long long deltaMs = 0;
};

std::vector<Step> g_actions;
std::vector<Step> g_path;
unsigned long long g_pathsChecked = 0;
unsigned long long g_roundsChecked = 0;
bool g_failed = false;

std::wstring Widen(const char* ascii) {
    std::wstring out;
    for (const char* p = ascii; *p; ++p) out.push_back((wchar_t)(unsigned char)*p);
    return out;
}

std::string Narrow(const std::wstring& wide) {
    std::string out;
    for (wchar_t c : wide) out.push_back(c < 128 ? (char)c : '?');
    return out;
}

DeviceObservation BaseObservation(int i) {
    DeviceObservation o;
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = 0x1234;
    o.identity.pid = (unsigned short)(0x5600 + i);
    o.identity.legacyKey = Widen(("verify:dev" + std::to_string(i)).c_str());
    o.name = Widen(("Verify device " + std::to_string(i)).c_str());
    o.via = L"test";
    o.kind = DeviceKind::Mouse;
    o.percent = 50 + i;
    o.connected = true;
    // Device 1 has a protocol-declared grace window; the others have none.
    o.graceSec = (i == 1) ? 5 : 0;
    return o;
}

const std::vector<DeviceObservation>& BaseObservations() {
    static const std::vector<DeviceObservation> base = [] {
        std::vector<DeviceObservation> v;
        for (int i = 0; i < kDevices; ++i) v.push_back(BaseObservation(i));
        return v;
    }();
    return base;
}

std::vector<DeviceObservation> ObservationsFor(const Step& step) {
    std::vector<DeviceObservation> out;
    for (int i = 0; i < kDevices; ++i)
        if (step.presentMask & (1u << i)) out.push_back(BaseObservations()[i]);
    return out;
}

bool ContainsKey(const std::vector<DeviceSnapshot>& snapshots, const std::wstring& key) {
    return std::any_of(snapshots.begin(), snapshots.end(),
                       [&](const DeviceSnapshot& s) { return s.identity.key == key; });
}

const DeviceSnapshot* FindSnapshot(const std::vector<DeviceSnapshot>& snapshots, const std::wstring& key) {
    auto it = std::find_if(snapshots.begin(), snapshots.end(),
                           [&](const DeviceSnapshot& s) { return s.identity.key == key; });
    return it == snapshots.end() ? nullptr : &*it;
}

bool GraceActive(const DeviceSnapshot& s, unsigned long long nowMs) {
    return s.status.graceSec > 0 && s.status.connected && nowMs >= s.lastSeenMs &&
           nowMs - s.lastSeenMs < (unsigned long long)s.status.graceSec * 1000ULL;
}

[[noreturn]] void Fail(const std::string& rule, const Step* current, unsigned long long nowMs) {
    g_failed = true;
    std::printf("VIOLATION: %s\n", rule.c_str());
    std::printf("Counterexample (bounded root path, %zu round(s)):\n", g_path.size());
    unsigned long long t = 0;
    for (size_t i = 0; i < g_path.size(); ++i) {
        t += g_path[i].deltaMs;
        std::printf("  round %zu: +%llu ms (t=%llu ms), present = [", i + 1, g_path[i].deltaMs, t);
        bool first = true;
        for (int d = 0; d < kDevices; ++d)
            if (g_path[i].presentMask & (1u << d)) {
                std::printf("%sverify:dev%d", first ? "" : ", ", d);
                first = false;
            }
        std::printf("]\n");
    }
    if (current) std::printf("  failing round: t=%llu ms, mask=%u\n", nowMs, current->presentMask);
    std::printf("Replay this sequence against src/reconcile.cpp and report it as a finding. Do not weaken the property.\n");
    std::exit(1);
}

void CheckRound(const Step& step, unsigned long long nowMs, const std::vector<DeviceSnapshot>& before,
                const Reconciler::Result& result) {
    ++g_roundsChecked;

    std::vector<std::wstring> presentKeys;
    for (int i = 0; i < kDevices; ++i)
        if (step.presentMask & (1u << i)) presentKeys.push_back(BaseObservations()[i].identity.legacyKey);

    for (const auto& change : result.changes) {
        if (change.kind != ReconcileChangeKind::Removed) continue;
        const auto& removed = change.snapshot;
        if (result.suspectRound)
            Fail("a device was removed on a suspect round (" + Narrow(removed.identity.key) + ")", &step, nowMs);
        if (removed.miss < 2)
            Fail("a device was removed with fewer than two consecutive misses (" + Narrow(removed.identity.key) + ")",
                 &step, nowMs);
        if (GraceActive(removed, nowMs))
            Fail("a device was removed while its grace window was still active (" + Narrow(removed.identity.key) + ")",
                 &step, nowMs);
        if (std::find(presentKeys.begin(), presentKeys.end(), removed.identity.key) != presentKeys.end())
            Fail("a device observed this round was removed (" + Narrow(removed.identity.key) + ")", &step, nowMs);
    }

    for (const auto& previous : before) {
        if (std::find(presentKeys.begin(), presentKeys.end(), previous.identity.key) != presentKeys.end()) continue;
        const bool retained = ContainsKey(result.snapshots, previous.identity.key);
        if (!retained && result.suspectRound)
            Fail("an unobserved device left on a suspect round (" + Narrow(previous.identity.key) + ")", &step, nowMs);
        if (!retained && GraceActive(previous, nowMs))
            Fail("an unobserved device left during its grace window (" + Narrow(previous.identity.key) + ")", &step,
                 nowMs);
        if (!retained && previous.miss == 0)
            Fail("an unobserved device left on its first missing round (" + Narrow(previous.identity.key) + ")", &step,
                 nowMs);
        if (retained && GraceActive(previous, nowMs)) {
            const DeviceSnapshot* now = FindSnapshot(result.snapshots, previous.identity.key);
            if (!now || !now->grace || !now->status.asleep || now->status.percent != -1 ||
                now->lastPercent != previous.lastPercent) {
                Fail("a device kept by grace is not marked asleep with an unavailable current percentage (" +
                         Narrow(previous.identity.key) + ")",
                     &step, nowMs);
            }
        }
    }
}

// Replays the current g_path against a fresh Reconciler and checks every round.
void ReplayAndCheck() {
    Reconciler reconciler;
    std::vector<DeviceSnapshot> previous;
    unsigned long long nowMs = 0;
    for (const Step& step : g_path) {
        nowMs += step.deltaMs;
        auto observations = ObservationsFor(step);
        auto result = reconciler.Reconcile(observations, nowMs);
        CheckRound(step, nowMs, previous, result);
        previous = result.snapshots;
    }
}

void Explore(int depth) {
    ++g_pathsChecked;
    ReplayAndCheck();
    if (depth == kMaxRounds) return;
    for (const Step& action : g_actions) {
        g_path.push_back(action);
        Explore(depth + 1);
        g_path.pop_back();
    }
}

}  // namespace

int main() {
    for (unsigned mask = 0; mask < (1u << kDevices); ++mask)
        for (unsigned long long delta : kDeltas) g_actions.push_back({ mask, delta });

    std::printf("Reconcile presence bounded check\n");
    std::printf("  devices: %d legacy observations (dev1 graceSec=5s, others 0)\n", kDevices);
    std::printf("  rounds: all sequences of length <= %d\n", kMaxRounds);
    std::printf("  round alphabet: 2^%d observation subsets x %zu clock deltas = %zu\n", kDevices,
                sizeof(kDeltas) / sizeof(kDeltas[0]), g_actions.size());
    std::printf("  property: removal only after >=2 consecutive misses, never on a suspect round, never inside grace\n");
    Explore(0);

    if (g_failed) return 1;  // Fail() exits earlier; kept for clarity.
    std::printf("PASS: no violation in scope (%llu paths, %llu round transitions).\n", g_pathsChecked,
                g_roundsChecked);
    return 0;
}
