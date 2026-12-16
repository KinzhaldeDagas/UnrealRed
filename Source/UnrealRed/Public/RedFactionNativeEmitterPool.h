#pragma once

#include "CoreMinimal.h"
#include "RedFactionWeaponParticleFxActor.h"

struct FRedFactionNativeEmitterRef
{
    uint64 PoolIdentity = 0;
    int32 Slot = INDEX_NONE;
    uint64 Generation = 0;
    bool IsSet() const { return PoolIdentity != 0 && Slot >= 0 && Slot < 128 && Generation != 0; }
    bool operator==(const FRedFactionNativeEmitterRef& Other) const
    { return PoolIdentity == Other.PoolIdentity && Slot == Other.Slot && Generation == Other.Generation; }
    bool operator!=(const FRedFactionNativeEmitterRef& Other) const { return !(*this == Other); }
};

enum class ERedFactionNativeEmitterPoolOutcome : uint8 { Ready, NativeNull, Unavailable };
enum class ERedFactionNativeEmitterSlotState : uint8
{
    Free, Reserved, NativeInFlight, Active, Destroying
};

// The slot owns the only mutable control. Caller copies are calculation frames.
// The raw deadline and its clock domain live once, inside Control.
struct FRedFactionNativeEmitterPayload
{
    FRedFactionWeaponParticleEmitterState Control;
    int32 ParentHandle = 0;
    // Host common identities are not fabricated RF slot/generation handles.
    bool bParentHandleKnown = false;
    FRedFactionNativeEmitterRef OwnerNext;
    float ConservativeExtentRF = 0.0f;
    float CurrentExtentRF = 0.0f;
    FVector3f ExtentOriginRF = FVector3f::ZeroVector;
    bool bConservativeExtentKnown = false;
    bool bCurrentExtentKnown = false;
    bool bExtentOriginKnown = false;
};

struct FRedFactionNativeEmitterSnapshot
{
    FRedFactionNativeEmitterRef Ref;
    uint64 Revision = 0;
    ERedFactionNativeEmitterSlotState State = ERedFactionNativeEmitterSlotState::Free;
    FRedFactionNativeEmitterPayload Payload;
};

struct FRedFactionNativeEmitterReservation
{
    ERedFactionNativeEmitterPoolOutcome Outcome = ERedFactionNativeEmitterPoolOutcome::Unavailable;
    FRedFactionNativeEmitterRef Ref;
    uint64 Revision = 0;
    FString Diagnostic;
};

struct FRedFactionNativeEmitterDestroyTicket
{
    FRedFactionNativeEmitterRef Ref;
    uint64 Revision = 0;
    FRedFactionNativeEmitterPayload Payload;
};

// Pure game-thread resource owner for native 4CEC90/4CEDE0. No UObject, clock
// producer, automatic refcount release, generic emitter tick, or level reset.
class UNREALRED_API FRedFactionNativeEmitterPool
{
public:
    static constexpr int32 Capacity = 128;
    explicit FRedFactionNativeEmitterPool(uint64 PoolIdentity);
    FRedFactionNativeEmitterPool(const FRedFactionNativeEmitterPool&) = delete;
    FRedFactionNativeEmitterPool& operator=(const FRedFactionNativeEmitterPool&) = delete;
    FRedFactionNativeEmitterPool(FRedFactionNativeEmitterPool&&) = delete;
    FRedFactionNativeEmitterPool& operator=(FRedFactionNativeEmitterPool&&) = delete;
    bool IsAlive() const { return bAlive; }
    uint64 GetIdentity() const { return Identity; }
    void Revoke();

    // Ready reserves a host continuation, not a completed native allocation.
    // Empty capacity with any host-deferred reservation is Unavailable, not
    // a native NULL. NativeInFlight/Active/Destroying allocations exert pressure.
    FRedFactionNativeEmitterReservation Reserve();
    bool Capture(const FRedFactionNativeEmitterRef& Ref, FRedFactionNativeEmitterSnapshot& Out) const;
    bool Commit(const FRedFactionNativeEmitterRef& Ref, uint64 ExpectedRevision,
        const FRedFactionNativeEmitterPayload& Payload, uint64& OutRevision);
    bool BeginNativeInitialization(const FRedFactionNativeEmitterRef& Ref,
        uint64 ExpectedRevision, uint64& OutRevision);
    // Only after the typed initializer reports no completed native phase.
    bool DeferNativeInitialization(const FRedFactionNativeEmitterRef& Ref,
        uint64 ExpectedRevision, uint64& OutRevision);
    // Only a completed initializer may activate; incidental native AL is ignored.
    bool Activate(const FRedFactionNativeEmitterRef& Ref,
        uint64 ExpectedRevision, uint64& OutRevision);
    bool CancelReserved(const FRedFactionNativeEmitterRef& Ref);

    // Begin revokes writers before callback cleanup. Ticket owns a payload copy;
    // detach particles using that value, then finish only this exact retirement.
    bool BeginDestroy(const FRedFactionNativeEmitterRef& Ref, FRedFactionNativeEmitterDestroyTicket& Out);
    bool FinishDestroy(const FRedFactionNativeEmitterDestroyTicket& Ticket);

    int32 GetFreeCount() const { return FreeCount; }
    int32 GetActiveCount() const { return ActiveCount; }
    int32 GetHostDeferredCount() const;
    void CaptureActiveOrder(TArray<FRedFactionNativeEmitterRef>& Out) const;

private:
    struct FSlot
    {
        FRedFactionNativeEmitterPayload Payload;
        uint64 Generation = 0;
        uint64 Revision = 0;
        ERedFactionNativeEmitterSlotState State = ERedFactionNativeEmitterSlotState::Free;
        int32 Next = INDEX_NONE;
        int32 Previous = INDEX_NONE;
        bool bLinkedActive = false;
        bool bNativeAllocation = false;
    };
    FSlot Slots[Capacity];
    uint64 Identity = 0;
    bool bAlive = false;
    int32 FreeHead = INDEX_NONE;
    int32 ActiveHead = INDEX_NONE;
    int32 FreeCount = Capacity;
    int32 ActiveCount = 0;

    bool Matches(const FRedFactionNativeEmitterRef& Ref) const;
    FRedFactionNativeEmitterRef MakeRef(int32 Slot) const;
    static bool CanAdvance(uint64 Revision, uint64 Steps = 1);
    void Append(int32& Head, int32 Slot);
    void Unlink(int32& Head, int32 Slot);
    void ReturnFree(int32 Slot);
};
