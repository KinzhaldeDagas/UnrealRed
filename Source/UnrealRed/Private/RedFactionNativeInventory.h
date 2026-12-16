#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace RedFactionNativeInventory
{
enum class EStatus { Ready, Unsupported };

// A transient calculation frame exported from the actor's existing owners.
// This type is not a second persistent inventory or source/lifetime owner.
struct FState
{
    int32_t Primary = -1;
    int32_t Secondary = -1;
    std::array<int32_t, 32> Reserve{};
    std::array<int32_t, 64> Loaded{};
    std::array<uint8_t, 64> Owned{};
    bool bReloading = false;
    int32_t PendingWeapon = -1;
    int32_t PendingLoaded = 0;
    int32_t PendingReserve = 0;
};

struct FWeapon
{
    int32_t AmmoIndex = -1;
    int32_t ClipSize = 0;
    int32_t MaxAmmo = 0;
};

struct FResult
{
    EStatus Status = EStatus::Ready;
    bool bChanged = false;
    bool bNewOwnership = false;
    bool bSelectorRequested = false;
    bool bReloadRequested = false;
};

int32_t WrapAdd(int32_t A, int32_t B);
int32_t WrapSub(int32_t A, int32_t B);
int32_t LowerFirstClamp(int32_t Value, int32_t Lower, int32_t Upper);

// Accessor return values mean "represented domain", not the queried predicate.
// Failed accesses leave Out untouched. Raw -1 aliases the secondary selection.
bool ReserveRaw(const FState& State, int32_t AmmoIndex, int32_t& Out);
bool WriteReserveRaw(FState& State, int32_t AmmoIndex, int32_t Value);
bool ReserveSafe(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t& Out);
bool TotalSafe(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t& Out);
bool TotalRaw(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t& Out);
bool IsFull(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, bool& Out);

// Unsupported mutations are atomic: State is unchanged. Native early exits run
// before later operands are accessed. Thus an already-owned Grant never reads
// ammo storage, and positive-clip sentinel grants do not access reserve storage.
FResult Grant(FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t Quantity);
FResult Remove(FState& State, int32_t WeaponIndex);
FResult Decrement(FState& State, int32_t WeaponIndex, const FWeapon& Weapon);
FResult AddAmmo(FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t Quantity);

// Only the arithmetic/staged counter portion of 431790. Actor entry gates,
// timers, body actions, authority and source/lifetime callbacks remain outside.
FResult PrepareReload(FState& State, int32_t WeaponIndex, const FWeapon& Weapon,
    bool bPreserveNPCReserve, bool bImmediateCommit);
}
