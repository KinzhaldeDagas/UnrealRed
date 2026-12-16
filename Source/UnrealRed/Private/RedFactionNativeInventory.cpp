#include "RedFactionNativeInventory.h"

#include <cstring>

namespace RedFactionNativeInventory
{
namespace NativeInventoryPrivate
{
int32_t SignedBits(uint32_t Value)
{
    int32_t Result = 0;
    static_assert(sizeof(Result) == sizeof(Value), "Native inventory requires 32-bit integers");
    std::memcpy(&Result, &Value, sizeof(Result));
    return Result;
}

bool WeaponInDomain(int32_t Index)
{
    return Index >= 0 && Index < 64;
}

FResult Unsupported()
{
    FResult Result;
    Result.Status = EStatus::Unsupported;
    return Result;
}

bool Equal(const FState& A, const FState& B)
{
    return A.Primary == B.Primary && A.Secondary == B.Secondary && A.Reserve == B.Reserve
        && A.Loaded == B.Loaded && A.Owned == B.Owned && A.bReloading == B.bReloading
        && A.PendingWeapon == B.PendingWeapon && A.PendingLoaded == B.PendingLoaded
        && A.PendingReserve == B.PendingReserve;
}

FResult Publish(FState& State, const FState& Next)
{
    FResult Result;
    Result.bChanged = !Equal(State, Next);
    State = Next;
    return Result;
}
}

int32_t WrapAdd(int32_t A, int32_t B)
{
    return NativeInventoryPrivate::SignedBits(static_cast<uint32_t>(A) + static_cast<uint32_t>(B));
}

int32_t WrapSub(int32_t A, int32_t B)
{
    return NativeInventoryPrivate::SignedBits(static_cast<uint32_t>(A) - static_cast<uint32_t>(B));
}

int32_t LowerFirstClamp(int32_t Value, int32_t Lower, int32_t Upper)
{
    if (Value < Lower) { return Lower; }
    if (Value > Upper) { return Upper; }
    return Value;
}

bool ReserveRaw(const FState& State, int32_t AmmoIndex, int32_t& Out)
{
    if (AmmoIndex == -1)
    {
        Out = State.Secondary;
        return true;
    }
    if (AmmoIndex < 0 || AmmoIndex >= 32) { return false; }
    Out = State.Reserve[static_cast<size_t>(AmmoIndex)];
    return true;
}

bool WriteReserveRaw(FState& State, int32_t AmmoIndex, int32_t Value)
{
    if (AmmoIndex == -1)
    {
        State.Secondary = Value;
        return true;
    }
    if (AmmoIndex < 0 || AmmoIndex >= 32) { return false; }
    State.Reserve[static_cast<size_t>(AmmoIndex)] = Value;
    return true;
}

bool ReserveSafe(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t& Out)
{
    //4391D0 rejects any negative weapon/ammo index before reserve access.
    if (WeaponIndex < 0) { Out = 0; return true; }
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return false; }
    if (Weapon.AmmoIndex < 0) { Out = 0; return true; }
    return ReserveRaw(State, Weapon.AmmoIndex, Out);
}

bool TotalSafe(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t& Out)
{
    if (WeaponIndex == -1) { Out = 0; return true; }
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return false; }
    int32_t Reserve = 0;
    if (!ReserveSafe(State, WeaponIndex, Weapon, Reserve)) { return false; }
    Out = WrapAdd(State.Loaded[static_cast<size_t>(WeaponIndex)], Reserve);
    return true;
}

bool TotalRaw(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t& Out)
{
    if (WeaponIndex == -1) { Out = 0; return true; }
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return false; }
    int32_t Reserve = 0;
    if (!ReserveRaw(State, Weapon.AmmoIndex, Reserve)) { return false; }
    Out = WrapAdd(State.Loaded[static_cast<size_t>(WeaponIndex)], Reserve);
    return true;
}

bool IsFull(const FState& State, int32_t WeaponIndex, const FWeapon& Weapon, bool& Out)
{
    if (WeaponIndex == -1) { Out = false; return true; }
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return false; }
    //4363F0 is equality, including negative and overfull native values.
    Out = State.Loaded[static_cast<size_t>(WeaponIndex)] == Weapon.ClipSize;
    return true;
}

FResult Grant(FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t Quantity)
{
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return NativeInventoryPrivate::Unsupported(); }
    const size_t Index = static_cast<size_t>(WeaponIndex);
    if (State.Owned[Index] != 0) { return {}; }
    FState Next = State;
    if (Weapon.ClipSize <= 0)
    {
        if (Weapon.AmmoIndex >= 0)
        {
            int32_t Reserve = 0;
            if (!ReserveRaw(Next, Weapon.AmmoIndex, Reserve)) { return NativeInventoryPrivate::Unsupported(); }
            WriteReserveRaw(Next, Weapon.AmmoIndex, LowerFirstClamp(WrapAdd(Reserve, Quantity), 0, Weapon.MaxAmmo));
        }
    }
    else if (Quantity == -1)
    {
        Next.Loaded[Index] = Weapon.ClipSize;
    }
    else
    {
        const int32_t Overflow = Quantity > Weapon.ClipSize ? WrapSub(Quantity, Weapon.ClipSize) : 0;
        Next.Loaded[Index] = Quantity < Weapon.ClipSize ? Quantity : Weapon.ClipSize;
        int32_t Reserve = 0;
        if (!ReserveRaw(Next, Weapon.AmmoIndex, Reserve)) { return NativeInventoryPrivate::Unsupported(); }
        WriteReserveRaw(Next, Weapon.AmmoIndex, LowerFirstClamp(WrapAdd(Reserve, Overflow), 0, Weapon.MaxAmmo));
    }
    Next.Owned[Index] = 1;
    FResult Result = NativeInventoryPrivate::Publish(State, Next);
    Result.bNewOwnership = true;
    Result.bSelectorRequested = true;
    // Actor must consume4014F0, including any4013A0 producer/callback effects.
    return Result;
}

FResult Remove(FState& State, int32_t WeaponIndex)
{
    // Explicit native0..63 guard exits before all accesses.
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return {}; }
    FState Next = State;
    Next.Owned[static_cast<size_t>(WeaponIndex)] = 0;
    return NativeInventoryPrivate::Publish(State, Next);
}

FResult Decrement(FState& State, int32_t WeaponIndex, const FWeapon& Weapon)
{
    // Explicit native0..63 guard exits before all accesses.
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return {}; }
    FState Next = State;
    if (Weapon.ClipSize > 0)
    {
        int32_t& Loaded = Next.Loaded[static_cast<size_t>(WeaponIndex)];
        Loaded = WrapSub(Loaded, 1);
        if (Loaded < 0) { Loaded = 0; }
    }
    else
    {
        int32_t Reserve = 0;
        if (!ReserveRaw(Next, Weapon.AmmoIndex, Reserve)) { return NativeInventoryPrivate::Unsupported(); }
        Reserve = WrapSub(Reserve, 1);
        if (Reserve < 0) { Reserve = 0; }
        WriteReserveRaw(Next, Weapon.AmmoIndex, Reserve);
    }
    return NativeInventoryPrivate::Publish(State, Next);
}

FResult AddAmmo(FState& State, int32_t WeaponIndex, const FWeapon& Weapon, int32_t Quantity)
{
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return NativeInventoryPrivate::Unsupported(); }
    if (Weapon.AmmoIndex < 0) { return {}; }
    FState Next = State;
    int32_t Reserve = 0;
    if (!ReserveRaw(Next, Weapon.AmmoIndex, Reserve)) { return NativeInventoryPrivate::Unsupported(); }
    if (Reserve < 0) { Reserve = 0; }
    Reserve = WrapAdd(Reserve, Quantity);
    if (Next.bReloading && Next.Primary == WeaponIndex)
    {
        // Raw delta, before live max clamp; same ammo but another WID does not
        // receive this pending update. PendingWeapon is not this native gate.
        Next.PendingReserve = WrapAdd(Next.PendingReserve, Quantity);
    }
    if (Reserve > Weapon.MaxAmmo) { Reserve = Weapon.MaxAmmo; }
    WriteReserveRaw(Next, Weapon.AmmoIndex, Reserve);
    FResult Result = NativeInventoryPrivate::Publish(State, Next);
    Result.bReloadRequested = Weapon.ClipSize > 0 && Next.Loaded[static_cast<size_t>(WeaponIndex)] <= 0
        && Next.Primary == WeaponIndex;
    return Result;
}

FResult PrepareReload(FState& State, int32_t WeaponIndex, const FWeapon& Weapon,
    bool bPreserveNPCReserve, bool bImmediateCommit)
{
    if (!NativeInventoryPrivate::WeaponInDomain(WeaponIndex)) { return NativeInventoryPrivate::Unsupported(); }
    int32_t Reserve = 0;
    if (!ReserveRaw(State, Weapon.AmmoIndex, Reserve)) { return NativeInventoryPrivate::Unsupported(); }
    bool Full = false;
    if (!IsFull(State, WeaponIndex, Weapon, Full)) { return NativeInventoryPrivate::Unsupported(); }
    if (State.bReloading || Reserve <= 0 || Full) { return {}; }
    FState Next = State;
    const size_t Index = static_cast<size_t>(WeaponIndex);
    const int32_t Needed = WrapSub(Weapon.ClipSize, Next.Loaded[Index]);
    if (Reserve >= Needed)
    {
        Next.PendingLoaded = Weapon.ClipSize;
        Next.PendingReserve = WrapSub(Reserve, Needed);
    }
    else
    {
        Next.PendingLoaded = WrapAdd(Next.Loaded[Index], Reserve);
        Next.PendingReserve = 0;
    }
    Next.PendingWeapon = WeaponIndex;
    if (bPreserveNPCReserve) { Next.PendingReserve = Reserve; }
    Next.bReloading = true;
    if (bImmediateCommit)
    {
        Next.Loaded[Index] = Next.PendingLoaded;
        WriteReserveRaw(Next, Weapon.AmmoIndex, Next.PendingReserve);
    }
    return NativeInventoryPrivate::Publish(State, Next);
}
}
