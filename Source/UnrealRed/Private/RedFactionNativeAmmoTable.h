#pragma once

#include "RedFactionNativeWeaponCursor.h"

namespace RedFactionNativeAmmo
{
using EStatus = RedFactionNativeWeapons::EStatus;

struct FRow
{
    std::string Name;
    std::string HudIconFilename;
};

struct FParseResult
{
    EStatus Status = EStatus::Invalid;
    std::string Error;
    size_t Offset = 0;
    std::vector<FRow> Rows;
};

// RF507AD0 ->507B00/507BF0: exact current-cursor #Ammo records. Duplicate and
// empty names occupy physical ordinals. Icon resource loading is not admission.
// Failed/unsupported candidates publish no partial rows.
FParseResult Parse(const std::vector<uint8_t>& Bytes);

// RF507CE0: first whole byte-string match under default-C-locale ASCII folding.
// Empty and "none" are ordinary names; no match is the native -1 sentinel.
int32_t Find(const std::vector<FRow>& Rows, const std::string& Name);
}
