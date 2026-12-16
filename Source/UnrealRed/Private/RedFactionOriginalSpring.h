#pragma once
#include "RedFactionOriginalFacing.h"
#include "RedFactionOriginalPhysicalSpheres.h"
#include "RedFactionNativeGeometryShapeSweep.h"

namespace RedFactionOriginalFacing
{
struct FSpringContact
{
    bool bGeometryKnown = false;
    //A geometric hit supplies fraction even if native hit-record payload is
    //unavailable. Contact.bKnown means the ENTIRE native68-byte payload exists.
    FContact Contact;
};
class ISpringBackend
{
public:
    virtual ~ISpringBackend() = default;
    virtual bool IsCurrent() const = 0; //pure allocation/revision/phase fence
    virtual EStatus CaptureSpheres(TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& Out, FString& Error) = 0;
    virtual EStatus Sweep(const FRedFactionNativeGeometryShapeSweepInput& Query, FSpringContact& Out, FString& Error) = 0;
    virtual EStatus ResolveSupport(int32 Handle, bool& bResolved, int32& OutHandle, FString& Error) = 0;
};
//Whole4D9410 value/ordered-query leaf. A non-owner failure retains the exact
//completed mutation prefix and becomes terminal once native stores occurred.
//OwnerChanged discards the pending value frame. Caller applies prefix once,
//even if bCompleted is false; it must never replay that physical trajectory.
FEffectResult PrepareNativeSpringForces(const FBodySnapshot& Body, ISpringBackend& Backend, FMutation& Out);
}
