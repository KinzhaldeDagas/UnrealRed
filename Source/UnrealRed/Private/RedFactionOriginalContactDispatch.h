#pragma once
#include "RedFactionOriginalFacing.h"

namespace RedFactionOriginalFacing
{
    // Values from a generation-checked COMMON record. Unknown fields remain
    // unknown until reached; no host actor/type or authored UID substitutes.
    struct FDispatchObject
    {
        bool bPresent = false;
        TKnown<uint32> Type36;
        TKnown<uint32> RuntimeFlags814; // Native entity offset0x814.
        TKnown<uint32> EntityClassFlags724; // Native definition offset0x724.
        TKnown<float> Scalar56, Scalar152;
        TKnown<bool> HasPlayerFlag;
    };
    struct FDispatchInputs
    {
        TKnown<bool> SelfHasPlayerFlag;
        TKnown<uint32> RuntimeFlags810; // Native entity offset0x810.
        TKnown<float> CommonRadius120; // Distinct from physical radius384.
    };
    class IContactDispatchBackend
    {
    public:
        virtual ~IContactDispatchBackend() = default;
        virtual bool IsCurrent() const = 0;
        virtual EStatus CaptureSpeed2240(float& Out, FString& Error) = 0;
        virtual EStatus ReadLiquidTimerElapsed5140(uint8& Out, FString& Error) = 0;
        virtual EStatus ResolveObject(int32 Handle, FDispatchObject& Out, FString& Error) = 0;
        virtual EStatus IsSpecialClutter(int32 Handle, bool& Out, FString& Error) = 0;
        virtual EStatus IsVehicleImpactVoicePlaying5240(bool& Out, FString& Error) = 0;
        // Effects own the WHOLE named native subtree. Partial execution must
        // report Unsupported rather than a retryable Unavailable result.
        virtual FEffectResult SpawnLiquidEffectAndArm5140(const FBodySnapshot&, float Radius120, bool Large) = 0;
        virtual FEffectResult ApplyAPCGeomodAndDamage75(const FBodySnapshot&, float Radius120) = 0;
        virtual FEffectResult ApplySubGeomodDamage100AndPlayerEffects(const FBodySnapshot&, float TwiceRadius120) = 0;
        virtual FEffectResult PlayVehicleImpactAndStoreVoice5240(const FBodySnapshot&) = 0;
        virtual FEffectResult ApplyEntityType9DamageAndSound(const FBodySnapshot&, int32 OtherHandle) = 0;
        virtual FEffectResult TryItemPickup(const FBodySnapshot&, int32 OtherHandle) = 0;
    };
    //434670, entity predicate421700 and vehicle-foley admission434B50.
    //A completed result contains ONLY native code1 or2. No velocity mutation,
    //frame publication or success claim for an unimplemented reached effect.
    FEffectResult DispatchNativeEntityContact(const FBodySnapshot& Body,
        const FDispatchInputs& Inputs, IContactDispatchBackend& Backend);
}
