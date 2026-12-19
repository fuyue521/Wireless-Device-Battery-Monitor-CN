#include "identity.h"

#include <cstdio>

namespace {

std::wstring Hex4(unsigned short value) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", value);
    return text;
}

}  // namespace

bool DeviceIdentity::operator==(const DeviceIdentity& other) const {
    return source == other.source && vid == other.vid && pid == other.pid && container == other.container &&
           instance == other.instance && key == other.key && legacyKey == other.legacyKey;
}

const wchar_t* SourceToken(DeviceSource source) {
    switch (source) {
        case DeviceSource::Builtin: return L"builtin";
        case DeviceSource::HeadsetControl: return L"headsetcontrol";
        case DeviceSource::Bluetooth: return L"bluetooth";
        case DeviceSource::GenericHid: return L"generic";
        default: return L"unknown";
    }
}

DeviceIdentity MakeIdentity(const ObservationIdentity& hints) {
    DeviceIdentity id;
    id.source = hints.source;
    id.vid = hints.vid;
    id.pid = hints.pid;
    id.container = hints.container;
    id.instance = hints.instance;
    id.legacyKey = hints.legacyKey;
    if (!hints.legacyKey.empty()) {
        id.key = hints.legacyKey;
        if (!hints.instance.empty()) id.key += L":" + hints.instance;
        return id;
    }
    id.key = std::wstring(SourceToken(hints.source)) + L":" + Hex4(hints.vid) + L":" + Hex4(hints.pid);
    std::wstring suffix = hints.container;
    if (!hints.instance.empty()) {
        if (!suffix.empty()) suffix += L":";
        suffix += hints.instance;
    }
    if (!suffix.empty()) id.key += L":" + suffix;
    return id;
}

bool IdentityMatchesKey(const DeviceIdentity& identity, const std::wstring& persistedKey) {
    if (persistedKey == identity.key) return true;
    return !identity.legacyKey.empty() && persistedKey == identity.legacyKey;
}
