#pragma once
#include "RedFactionOriginalFacing.h"

namespace RedFactionOriginalFacing
{
struct FResponseObject
{
    bool bPresent = false; //Ready resolver result, not a missing-record default
    TKnown<uint32> Type36;
    TKnown<float> Radius384;
    TKnown<bool> HasPlayerFlag;
};
struct FResponseInputs
{
    TKnown<uint8> MultiplayerRuntime;
    TKnown<bool> SelfHasPlayerFlag;
    TKnown<bool> HasRecord2420Or2404;
    TKnown<bool> IsCrouched810;
};
class IContactResponseBackend
{
public:
    virtual ~IContactResponseBackend() = default;
    virtual bool IsCurrent() const = 0;
    virtual EStatus ResolveObject(int32 Handle, FResponseObject& Out, FString& Error) = 0;
    virtual EStatus CaptureSphereCount(int32& OutCount, FString& Error) = 0;
    //Each effect owns its WHOLE native subtree. A partially executed subtree
    //must return Unsupported, never a replayable Unavailable result.
    virtual FEffectResult EnterCrushBodyState(const FBodySnapshot& Body) = 0;
    virtual FEffectResult DispatchCrushDamage(const FBodySnapshot& Body) = 0;
    virtual EStatus IsInPushRegionFlag40(const FVector3f& PositionRF, bool& Out, FString& Error) = 0;
    virtual FEffectResult DispatchFallDamageAndPresentation(const FBodySnapshot& Body, float Damage, uint8 MultiplayerRuntime) = 0;
};
//4D59C0 plus4D4BF0's value/admission prefix. Native effect owners remain typed
//backend requirements. Non-owner failures retain completed value stores once;
//OwnerChanged discards old pending values. No whole-frame completion implied.
FEffectResult ApplyNativeEntityContactResponse(const FBodySnapshot& Body, const FResponseInputs& Inputs,
    IContactResponseBackend& Backend, FMutation& Out);
}
