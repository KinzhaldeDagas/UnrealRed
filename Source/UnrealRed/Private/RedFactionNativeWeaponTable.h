#pragma once

#include "RedFactionNativeWeaponCursor.h"

namespace RedFactionNativeWeapons
{
// Entries contain decoded native values, not lines reparsed from source. Keys
// preserve the native spelling without ':'; strings retain their raw body bytes.
struct FEntry
{
    std::string Key;
    std::string Value;
};

struct FRow
{
    std::string Name;
    bool bSecondary = false;
    uint32_t Flags = 0;
    int32_t Cycle = -1;
    int32_t Preference = -1;
    size_t Begin = 0;
    size_t End = 0;
    std::vector<FEntry> Entries;
};

struct FParseResult
{
    EStatus Status = EStatus::Invalid;
    std::string Error;
    size_t Offset = 0;
    int32_t PrimaryCount = 0;
    std::vector<FRow> Rows;
};

// Replays RF.exe 50D5B0 -> 5087F0/50AC20 -> 508990 on original bytes.
// Publication is transactional: failures retain status/offset but no partial rows.
// Resource registration, localization lookup and renderer side effects are outside
// this raw cursor/record contract. Native unsafe storage domains are Unsupported.
FParseResult Parse(const std::vector<uint8_t>& Bytes);
}
