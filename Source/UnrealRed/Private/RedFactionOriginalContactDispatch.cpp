#include "RedFactionOriginalContactDispatch.h"

namespace RedFactionOriginalFacing
{
namespace DispatchPrivate
{
    float F32(double Value) { return static_cast<float>(Value); }
    double Dot(const FVector3f& A, const FVector3f& B)
    { return double(A.X)*B.X + double(A.Y)*B.Y + double(A.Z)*B.Z; }
    //40D1C0 rounds its return to float before returning through ST0.
    float SquaredLength(const FVector3f& V) { return F32(Dot(V, V)); }
}
FEffectResult DispatchNativeEntityContact(const FBodySnapshot& Body,
    const FDispatchInputs& Inputs, IContactDispatchBackend& Backend)
{
    using namespace DispatchPrivate;
    const auto Finish = [&](EStatus Status, const FString& Error, int32 Code = 0, bool Completed = false)
    {
        FEffectResult R;
        R.Status = !Backend.IsCurrent() ? EStatus::OwnerChanged : Status;
        R.bCompleted = R.Status != EStatus::OwnerChanged && Completed;
        R.NativeCode = R.bCompleted ? Code : 0;
        R.Diagnostic = Error;
        return R;
    };
    const auto Done = [&](int32 Code) { return Finish(EStatus::Ready, TEXT(""), Code, true); };
    const auto Missing = [&](const TCHAR* Error) { return Finish(EStatus::Unavailable, Error); };
    const auto Effect = [&](const FEffectResult& R, int32 Code)
    {
        return Finish(!R.bCompleted && R.Status == EStatus::Ready ? EStatus::Unavailable : R.Status,
            R.Diagnostic, Code, R.bCompleted);
    };
    if (!Body.Identity || !Body.Revision || !Backend.IsCurrent())
        return Finish(EStatus::OwnerChanged, TEXT("The contact dispatcher has no current body owner."));
    const auto& V = Body.Values;
    if (!V.bContactMetadataKnown)
        return Missing(TEXT("The contact dispatcher requires the current native68-byte hit record."));
    FString Error;
    EStatus Status;
    if (V.Liquid492 != 0)
    {
        uint8 Elapsed = 0;
        Status = Backend.ReadLiquidTimerElapsed5140(Elapsed, Error);
        if (Status != EStatus::Ready || !Backend.IsCurrent()) return Finish(Status, Error);
        //43469E compares AL to EXACT1, rather than testing nonzero.
        if (Elapsed != 1) return Done(2);
        if (!Inputs.CommonRadius120.bKnown)
            return Missing(TEXT("The liquid effect lacks native COMMON radius120."));
        return Effect(Backend.SpawnLiquidEffectAndArm5140(Body, Inputs.CommonRadius120.Value,
            Inputs.CommonRadius120.Value >= 2.5f), 2);
    }
    //Only ordered zero (including negative zero) reaches world effects.
    //Negative nonzero and NaN also use the other-object path here.
    if (V.ContactReciprocal468 == 0.0f)
    {
        if (!V.Class.Flags724.bKnown)
            return Missing(TEXT("Native definition flags0x724 are unavailable for contact effects."));
        const uint32 Flags = V.Class.Flags724.Value;
        if (Flags & 0x200u)
        {
            float Speed = 0;
            Status = Backend.CaptureSpeed2240(Speed, Error);
            if (Status != EStatus::Ready || !Backend.IsCurrent()) return Finish(Status, Error);
            //40D1C0 stores the squared length as float. The threshold remains
            //wide; the following common-forward dot is also stored to float.
            if (SquaredLength(V.Linear324) > double(Speed)*Speed*0.89999997615814208984375 &&
                F32(Dot(V.Common72.Forward, V.ContactNormal448)) < -0.89999997615814208984375)
            {
                if (!Inputs.CommonRadius120.bKnown)
                    return Missing(TEXT("The APC contact effect lacks native COMMON radius120."));
                return Effect(Backend.ApplyAPCGeomodAndDamage75(Body, Inputs.CommonRadius120.Value), 2);
            }
            //A set APC bit suppresses the sub bit even when its gates fail.
        }
        else if ((Flags & 0x400u) && V.ContactMaterial464 == 8 &&
            Dot(V.Linear324, V.ContactNormal448) < -3.0)
        {
            if (!Inputs.CommonRadius120.bKnown)
                return Missing(TEXT("The sub contact effect lacks native COMMON radius120."));
            return Effect(Backend.ApplySubGeomodDamage100AndPlayerEffects(Body,
                F32(double(Inputs.CommonRadius120.Value)*2.0)), 2);
        }
        if (!V.Class.Use436.bKnown)
            return Missing(TEXT("The native contact-foley vehicle classification is unavailable."));
        if (V.Class.Use436.Value != 1) return Done(2);
        //434B50: unordered speed comparison ADMITS; the later normal gate
        //remains ordered. Voice state is queried BEFORE that normal gate.
        float Speed = 0;
        Status = Backend.CaptureSpeed2240(Speed, Error);
        if (Status != EStatus::Ready || !Backend.IsCurrent()) return Finish(Status, Error);
        if (double(Speed)*Speed*0.20000000298023223876953125 > SquaredLength(V.Linear324)) return Done(2);
        bool Playing = false;
        Status = Backend.IsVehicleImpactVoicePlaying5240(Playing, Error);
        if (Status != EStatus::Ready || !Backend.IsCurrent()) return Finish(Status, Error);
        if (Playing || !(F32(Dot(V.Common72.Forward, V.ContactNormal448)) < -0.4000000059604644775390625))
            return Done(2);
        return Effect(Backend.PlayVehicleImpactAndStoreVoice5240(Body), 2);
    }
    FDispatchObject Other;
    const uint32 Handle = static_cast<uint32>(V.ContactHandle484);
    if (Handle == 0xffffffffu || (Handle & 0xffffu) >= 0x400u) return Done(2);
    Status = Backend.ResolveObject(V.ContactHandle484, Other, Error);
    if (Status != EStatus::Ready || !Backend.IsCurrent()) return Finish(Status, Error);
    if (!Other.bPresent) return Done(2);
    if (!Other.Type36.bKnown) return Missing(TEXT("The resolved native contact type36 is unavailable."));
    const uint32 Type = Other.Type36.Value;
    if (Type == 4)
    {
        bool Special = false;
        Status = Backend.IsSpecialClutter(V.ContactHandle484, Special, Error);
        if (Status != EStatus::Ready || !Backend.IsCurrent()) return Finish(Status, Error);
        if (Special) return Done(1); //Before own player flag.
    }
    if (!Inputs.SelfHasPlayerFlag.bKnown)
        return Missing(TEXT("The native contact dispatch self player flag is unavailable."));
    if (Inputs.SelfHasPlayerFlag.Value) return Done(2);
    if (Type == 0)
    {
        //421700. A rejected response may still require type9 damage/sound.
        if (!V.Class.Use436.bKnown)
            return Missing(TEXT("The entity-contact vehicle classification is unavailable."));
        if (V.Class.Use436.Value == 1)
        {
            if (!Other.EntityClassFlags724.bKnown)
                return Missing(TEXT("The contacted entity definition flags0x724 are unavailable."));
            if (Other.EntityClassFlags724.Value & 0x2000000u)
            {
                if (!Other.Scalar56.bKnown)
                    return Missing(TEXT("The contacted entity scalar56 predicate is unavailable."));
                if (Other.Scalar56.Value > 0.0f)
                {
                    if (!Other.RuntimeFlags814.bKnown)
                        return Missing(TEXT("The contacted entity0x814 bit20 predicate is unavailable."));
                    if (!(Other.RuntimeFlags814.Value & 0x20u)) return Done(2);
                }
            }
            if (!Other.Scalar152.bKnown)
                return Missing(TEXT("The contacted entity physical scalar152 is unavailable."));
            if (Other.Scalar152.Value < 30.0f)
            {
                if (SquaredLength(V.Linear324) > 0.0 || SquaredLength(V.Angular336) > 0.0)
                    return Effect(Backend.ApplyEntityType9DamageAndSound(Body, V.ContactHandle484), 1);
                return Done(1);
            }
        }
        if (!V.Class.Flags724.bKnown)
            return Missing(TEXT("The crusher contact definition flags0x724 are unavailable."));
        if ((V.Class.Flags724.Value & 0x8000u) && V.ContactMaterial464 == 3)
        {
            bool Damage = SquaredLength(V.Linear324) > 0.5 || SquaredLength(V.Angular336) > 0.5;
            if (!Damage && (V.Class.Flags724.Value & 0x200u))
            {
                if (!Inputs.RuntimeFlags810.bKnown)
                    return Missing(TEXT("The native crusher runtime0x810 bit10000 is unavailable."));
                Damage = (Inputs.RuntimeFlags810.Value & 0x10000u) != 0;
            }
            if (Damage) return Effect(Backend.ApplyEntityType9DamageAndSound(Body, V.ContactHandle484), 1);
            return Done(1);
        }
        if (!Other.HasPlayerFlag.bKnown)
            return Missing(TEXT("The contacted entity player flag is unavailable."));
        return Done(Other.HasPlayerFlag.Value ? 1 : 2);
    }
    if (Type == 1) return Effect(Backend.TryItemPickup(Body, V.ContactHandle484), 1);
    return Done(Type == 3 || Type == 4 || Type == 7 || Type == 9 ? 2 : 1);
}
}
