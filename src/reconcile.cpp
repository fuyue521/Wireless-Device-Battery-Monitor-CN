#include "reconcile.h"

#include <algorithm>
#include <cstdio>
#include <cwctype>

namespace {

std::wstring Hex4(unsigned short value) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", value);
    return text;
}

std::wstring Fold(const std::wstring& text) {
    std::wstring out;
    for (wchar_t ch : text) {
        if (iswspace(ch)) {
            if (!out.empty() && out.back() != L' ') out += L' ';
        } else {
            out += (wchar_t)towlower(ch);
        }
    }
    if (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

int SourcePriority(DeviceSource source) {
    switch (source) {
        case DeviceSource::Builtin: return 0;
        case DeviceSource::HeadsetControl: return 1;
        case DeviceSource::Bluetooth: return 2;
        case DeviceSource::GenericHid: return 3;
        default: return 4;
    }
}

// 0 = disconnected, 1 = connected but asleep (link only), 2 = live observation.
int OnlineTier(const DeviceObservation& o) {
    if (!o.connected) return 0;
    return o.asleep ? 1 : 2;
}

bool SameInstance(const std::wstring& a, const std::wstring& b) {
    return a.empty() || b.empty() || Fold(a) == Fold(b);
}

bool CompatibleVidPid(const ObservationIdentity& a, const ObservationIdentity& b) {
    if (a.vid && b.vid && a.vid != b.vid) return false;
    if (a.pid && b.pid && a.pid != b.pid) return false;
    return true;
}

// Two observations describe the same connection/link when an explicit relation hint agrees.
// Names are only used between structured observations, never to merge legacy opaque keys.
bool SameConnection(const DeviceObservation& a, const DeviceObservation& b) {
    const auto& ia = a.identity;
    const auto& ib = b.identity;
    if (!ia.legacyKey.empty() || !ib.legacyKey.empty()) {
        if (!ia.legacyKey.empty() && ia.legacyKey == ib.legacyKey) return true;
        if (!ia.container.empty() && !ib.container.empty())
            return Fold(ia.container) == Fold(ib.container) && SameInstance(ia.instance, ib.instance);
        return false;
    }
    // Exact structured identity fields always mean the same connection; in particular, a protocol
    // without instance hints keeps its single-instance behavior even if two reports use different
    // display names.
    if (ia.source == ib.source && ia.vid == ib.vid && ia.pid == ib.pid && ia.container == ib.container &&
        ia.instance == ib.instance)
        return true;
    if (!ia.container.empty() && !ib.container.empty()) {
        return Fold(ia.container) == Fold(ib.container) && SameInstance(ia.instance, ib.instance);
    }
    // At most one side has a container (or neither does): fall back to an exact name match for
    // structured observations that also agree on VID/PID and instance hints. This is the existing
    // verified same-device path; similar-looking names with conflicting containers never match
    // because the container comparison above already returned false.
    return !a.name.empty() && Fold(a.name) == Fold(b.name) && CompatibleVidPid(ia, ib) &&
           SameInstance(ia.instance, ib.instance) && (ia.vid || ia.pid || ib.vid || ib.pid);
}

bool CandidateWins(const DeviceObservation& candidate, const DeviceObservation& current) {
    // Legacy duplicates are the same tray entry: the old result map let the later observation
    // overwrite the earlier one, and `--list` compatibility relies on that.
    if (!candidate.identity.legacyKey.empty() &&
        candidate.identity.legacyKey == current.identity.legacyKey)
        return true;
    const int candidateTier = OnlineTier(candidate);
    const int currentTier = OnlineTier(current);
    if (candidateTier != currentTier) return candidateTier > currentTier;
    const int candidatePriority = SourcePriority(candidate.identity.source);
    const int currentPriority = SourcePriority(current.identity.source);
    if (candidatePriority != currentPriority) return candidatePriority < currentPriority;
    return true;  // stable tie: the later observation wins (same as the legacy tray map)
}

bool SamePhysicalDevice(const DeviceObservation& a, const DeviceObservation& b) {
    if (!a.identity.container.empty() && !b.identity.container.empty() &&
        Fold(a.identity.container) == Fold(b.identity.container))
        return true;
    return SameConnection(a, b);
}

bool HasReading(const DeviceObservation& o) {
    return o.percent >= 0 || !o.levelText.empty() || o.millivolts != 0;
}

std::wstring CandidateKey(const DeviceObservation& o) {
    const auto& id = o.identity;
    if (!id.legacyKey.empty()) return L"legacy|" + id.legacyKey;
    if (!id.container.empty()) return L"cont|" + Fold(id.container) + L"|" + Fold(id.instance);
    return L"model|" + Hex4(id.vid) + L":" + Hex4(id.pid) + L"|" + Fold(o.name) + L"|" + Fold(id.instance);
}

DeviceSnapshot SnapshotFromObservation(const DeviceObservation& o, const DeviceIdentity& id,
                                       unsigned long long nowMs) {
    DeviceSnapshot snapshot;
    snapshot.identity = id;
    snapshot.status.key = id.key;
    snapshot.status.name = o.name;
    snapshot.status.via = o.via;
    snapshot.status.kind = o.kind;
    snapshot.status.percent = o.percent;
    snapshot.status.detail = o.detail;
    snapshot.status.levelText = o.levelText;
    snapshot.status.charging = o.charging;
    snapshot.status.asleep = o.asleep;
    snapshot.status.connected = o.connected;
    snapshot.status.millivolts = o.millivolts;
    snapshot.status.graceSec = o.graceSec;
    snapshot.status.vid = o.identity.vid;
    snapshot.lastPercent = o.percent >= 0 ? o.percent : -1;
    snapshot.lastSeenMs = nowMs;
    return snapshot;
}

bool SameStatus(const DeviceStatus& a, const DeviceStatus& b) {
    return a.key == b.key && a.name == b.name && a.via == b.via && a.kind == b.kind && a.percent == b.percent &&
           a.detail == b.detail && a.levelText == b.levelText && a.charging == b.charging && a.asleep == b.asleep &&
           a.connected == b.connected && a.millivolts == b.millivolts && a.graceSec == b.graceSec && a.vid == b.vid;
}

// Fields the UI can observe; lastSeenMs is bookkeeping and does not make a snapshot "changed".
bool SameSnapshot(const DeviceSnapshot& a, const DeviceSnapshot& b) {
    return a.identity == b.identity && SameStatus(a.status, b.status) && a.lastPercent == b.lastPercent &&
           a.grace == b.grace && a.miss == b.miss;
}

struct DisjointSet {
    std::vector<size_t> parent;
    explicit DisjointSet(size_t n) : parent(n) {
        for (size_t i = 0; i < n; i++) parent[i] = i;
    }
    size_t Find(size_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }
    void Unite(size_t a, size_t b) {
        a = Find(a);
        b = Find(b);
        if (a != b) parent[b] = a;
    }
};

}  // namespace

struct Reconciler::Impl {
    struct Session {
        std::wstring key;       // canonical connection key (stable across source winner changes)
        DeviceSnapshot snapshot;
    };
    std::vector<Session> sessions;
    std::vector<DeviceSnapshot> snapshots;
    size_t prevObservationCount = 0;
};

Reconciler::Reconciler() : impl_(new Impl()) {}
Reconciler::~Reconciler() = default;

void Reconciler::Reset() { impl_.reset(new Impl()); }

const std::vector<DeviceSnapshot>& Reconciler::Snapshots() const { return impl_->snapshots; }

Reconciler::Result Reconciler::Reconcile(const std::vector<DeviceObservation>& observations,
                                         unsigned long long nowMs) {
    Result result;
    result.suspectRound = impl_->prevObservationCount >= 2 &&
                          observations.size() + 1 < impl_->prevObservationCount;
    impl_->prevObservationCount = observations.size();

    // Group observations that describe the same connection/link.
    DisjointSet dsu(observations.size());
    for (size_t i = 0; i < observations.size(); i++)
        for (size_t j = i + 1; j < observations.size(); j++)
            if (SameConnection(observations[i], observations[j])) dsu.Unite(i, j);

    struct Group {
        std::wstring key;
        size_t winner = 0;
        bool hasWinner = false;
    };
    std::vector<Group> groups;
    std::vector<size_t> rootGroup(observations.size(), (size_t)-1);
    for (size_t i = 0; i < observations.size(); i++) {
        const size_t root = dsu.Find(i);
        if (rootGroup[root] == (size_t)-1) {
            rootGroup[root] = groups.size();
            Group group;
            group.key = CandidateKey(observations[i]);
            group.winner = i;
            group.hasWinner = true;
            groups.push_back(group);
        }
        Group& group = groups[rootGroup[root]];
        const std::wstring candidate = CandidateKey(observations[i]);
        if (candidate < group.key) group.key = candidate;
        if (!group.hasWinner || CandidateWins(observations[i], observations[group.winner])) group.winner = i;
    }

    // A disconnected observation is a stale link of a physical device that another link reported
    // online this round (for example an old 2.4 GHz adapter row after the headset moved to
    // Bluetooth). Both links online stays two rows; this only drops the offline residual.
    std::vector<bool> dropped(groups.size(), false);
    for (size_t i = 0; i < groups.size(); i++) {
        const auto& candidate = observations[groups[i].winner];
        if (OnlineTier(candidate) != 0) continue;
        for (size_t j = 0; j < groups.size(); j++) {
            if (i == j || OnlineTier(observations[groups[j].winner]) == 0) continue;
            if (SamePhysicalDevice(candidate, observations[groups[j].winner])) {
                dropped[i] = true;
                break;
            }
        }
    }
    for (size_t i = 0; i < groups.size(); i++) {
        if (!dropped[i]) continue;
        auto session = std::find_if(impl_->sessions.begin(), impl_->sessions.end(),
                                    [&](const Impl::Session& s) { return s.key == groups[i].key; });
        if (session != impl_->sessions.end()) {
            result.changes.push_back({ ReconcileChangeKind::Removed, session->snapshot });
            impl_->sessions.erase(session);
        }
    }

    // Never create a row for a structured offline observation that has no reading and no session.
    // Legacy observations keep their old row (the drivers already decided what to list).
    std::vector<bool> skipped(groups.size(), false);
    for (size_t i = 0; i < groups.size(); i++) {
        if (dropped[i]) continue;
        const auto& winner = observations[groups[i].winner];
        if (!winner.identity.legacyKey.empty() || OnlineTier(winner) != 0 || HasReading(winner)) continue;
        const bool known = std::any_of(impl_->sessions.begin(), impl_->sessions.end(),
                                       [&](const Impl::Session& s) { return s.key == groups[i].key; });
        if (!known) skipped[i] = true;
    }

    std::vector<std::wstring> activeKeys;
    for (size_t gi = 0; gi < groups.size(); gi++)
        if (!dropped[gi] && !skipped[gi]) activeKeys.push_back(groups[gi].key);

    // Sessions that were not observed this round age; grace keeps them asleep for a while.
    for (auto it = impl_->sessions.begin(); it != impl_->sessions.end();) {
        if (std::find(activeKeys.begin(), activeKeys.end(), it->key) != activeKeys.end()) {
            ++it;
            continue;
        }
        DeviceSnapshot before = it->snapshot;
        DeviceSnapshot& snapshot = it->snapshot;
        snapshot.miss++;
        DeviceStatus& status = snapshot.status;
        const bool inGrace = status.graceSec > 0 && status.connected && nowMs >= snapshot.lastSeenMs &&
                             nowMs - snapshot.lastSeenMs < (unsigned long long)status.graceSec * 1000ULL;
        if (inGrace) {
            status.percent = -1;
            status.asleep = true;
            snapshot.grace = true;
        } else {
            snapshot.grace = false;
        }
        const bool gone = !inGrace && !result.suspectRound && snapshot.miss >= 2;
        if (gone) {
            result.changes.push_back({ ReconcileChangeKind::Removed, snapshot });
            it = impl_->sessions.erase(it);
        } else {
            if (!SameSnapshot(before, snapshot))
                result.changes.push_back({ ReconcileChangeKind::Updated, snapshot });
            ++it;
        }
    }

    // Update sessions in group (first-seen) order.
    for (size_t gi = 0; gi < groups.size(); gi++) {
        if (dropped[gi] || skipped[gi]) continue;
        const auto& group = groups[gi];
        const DeviceObservation& winner = observations[group.winner];
        const DeviceIdentity identity = MakeIdentity(winner.identity);
        DeviceSnapshot next = SnapshotFromObservation(winner, identity, nowMs);
        auto session = std::find_if(impl_->sessions.begin(), impl_->sessions.end(),
                                    [&](const Impl::Session& s) { return s.key == group.key; });
        if (session == impl_->sessions.end()) {
            result.changes.push_back({ ReconcileChangeKind::Added, next });
            impl_->sessions.push_back({ group.key, next });
        } else {
            if (session->snapshot.lastPercent >= 0 && next.lastPercent < 0)
                next.lastPercent = session->snapshot.lastPercent;
            const bool changed = !SameSnapshot(session->snapshot, next);
            session->snapshot = next;
            if (changed) result.changes.push_back({ ReconcileChangeKind::Updated, next });
        }
    }
    impl_->snapshots.clear();
    for (const auto& s : impl_->sessions) impl_->snapshots.push_back(s.snapshot);
    result.snapshots = impl_->snapshots;
    return result;
}

Reconciler::Result ReconcileOnce(const std::vector<DeviceObservation>& observations, unsigned long long nowMs) {
    Reconciler rec;
    return rec.Reconcile(observations, nowMs);
}
