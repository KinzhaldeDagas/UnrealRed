#pragma once

#include "RedFactionNativeWeaponCursor.h"

namespace RedFactionNativeItems
{
using EStatus = RedFactionNativeWeapons::EStatus;

enum class EHandler
{
    None,
    SuitRepair,          // 474A90
    MinerEnvirosuit,     // 474800
    Health,              // 474BD0: Medical Kit and First Aid Kit
    MultiplayerPowerup   // 4755E0
};

struct FXstr
{
    bool bPresent = false;
    int32_t Id = 0;
    std::string Literal;
};

struct FDirectSound
{
    bool bPresent = false;
    std::string Filename;
    float MinimumDistance = 0.0f;
    float Volume = 0.0f;
};

struct FRow
{
    std::string ClassName;
    FXstr HudMessage;
    FXstr PickupMessageSingle;
    FXstr PickupMessageMulti;
    FXstr PickupMessageWeaponAmmoSingle;
    FXstr PickupMessageWeaponAmmoMulti;
    std::string MeshFilename;
    std::string V3dType;
    int32_t ModelKind = 0; // Native: unknown0, static1, character2, anim3.
    int32_t CountSinglePlayer = 0;
    int32_t CountMultiplayer = 0;
    bool bHasCountMulti = false;
    int32_t RespawnTimeSeconds = 0;
    int32_t RespawnMilliseconds = 0;
    FDirectSound PickupSound;
    bool bHasAmmoFor = false;
    std::string AmmoFor;
    int32_t AmmoForWeaponIndex = -1;
    bool bHasGivesWeapon = false;
    std::string GivesWeapon;
    int32_t GivesWeaponIndex = -1;
    uint32_t Flags = 0; // no_pickup1, spins_in_multi2.
    EHandler Handler = EHandler::None;
};

struct FParseResult
{
    EStatus Status = EStatus::Invalid;
    std::string Error;
    size_t Offset = 0;
    std::vector<FRow> Rows;
};

// WeaponNames are original raw bytes in the already-admitted native registry
// order. Bind optional field presence, including present-empty, to its first
// whole ASCII-CI weapon ordinal. No UI names/aliases or localized conversion.
FParseResult Parse(const std::vector<uint8_t>& Bytes,
    const std::vector<std::string>& WeaponNames);
int32_t FindClass(const std::vector<FRow>& Rows, const std::string& ClassName);
//474080: Gives Weapon binding only.4740D0 is a distinct Ammo For lookup.
int32_t FindForWeapon(const std::vector<FRow>& Rows, int32_t NativeWeaponIndex);
int32_t FindAmmoForWeapon(const std::vector<FRow>& Rows, int32_t NativeWeaponIndex);
}
