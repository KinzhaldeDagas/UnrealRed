#pragma once
#include "RedFactionNativeWeaponCursor.h"

namespace RedFactionNativeMaterials
{
using EStatus = RedFactionNativeWeapons::EStatus;
struct FRow
{
    bool bKnown = false;
    float Elasticity = 0, Friction = 0, Density = 0, Buoyancy = 0, Traction = 0;
    std::string DebrisBitmap;
};
struct FPrefix { std::string Text; int32_t Material = 0; };
struct FTable
{
    std::array<FRow, 10> Rows;
    std::vector<FPrefix> Prefixes;
    std::array<int32_t, 100> HitCounts{};
    std::array<bool, 100> HitCountsKnown{};
};
struct FParseResult
{
    EStatus Status = EStatus::Invalid;
    std::string Error;
    size_t Offset = 0;
    FTable Table;
};
//485B90's materials.tbl value/recipe phase. Debris bitmap handles and subsequent
//foley/sound loading belong to separate resource owners, never fabricated here.
//A prior table may be supplied ONLY for the same native resource lifetime.
FParseResult Parse(const std::vector<uint8_t>& Bytes, const FTable* Prior = nullptr);
int32_t FindName(const std::string& Name);
//486A10: signed IDs1..9 select their row; every other ID selects Default0.
bool ReadTraction(const FTable& Table, int32_t Material, float& Out);
}
