#include "RedFactionEntitySpeechReference.h"

namespace RedFactionEntitySpeechReference
{
namespace Private
{
    bool Finite(const FVector3f& V)
    {
        return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
    }

    FVector3f Rotate(const FVector3f& V,const FRedFactionEntitySpeechReferenceFrame& Frame)
    {
        return FVector3f(
            static_cast<float>(static_cast<double>(V.X)*Frame.Rows[0].X+static_cast<double>(V.Y)*Frame.Rows[1].X+static_cast<double>(V.Z)*Frame.Rows[2].X),
            static_cast<float>(static_cast<double>(V.X)*Frame.Rows[0].Y+static_cast<double>(V.Y)*Frame.Rows[1].Y+static_cast<double>(V.Z)*Frame.Rows[2].Y),
            static_cast<float>(static_cast<double>(V.X)*Frame.Rows[0].Z+static_cast<double>(V.Y)*Frame.Rows[1].Z+static_cast<double>(V.Z)*Frame.Rows[2].Z));
    }

    FVector3f Scale(const FVector3f& V,const float Weight)
    {
        return FVector3f(static_cast<float>(static_cast<double>(V.X)*Weight),
            static_cast<float>(static_cast<double>(V.Y)*Weight),static_cast<float>(static_cast<double>(V.Z)*Weight));
    }

    FVector3f Add(const FVector3f& A,const FVector3f& B)
    {
        return FVector3f(static_cast<float>(static_cast<double>(A.X)+B.X),
            static_cast<float>(static_cast<double>(A.Y)+B.Y),static_cast<float>(static_cast<double>(A.Z)+B.Z));
    }

    bool Crouched(const int32 Slot) { return Slot==8 || Slot==9 || Slot==10; }
}

bool AdvanceOneState(const int32 StartTick,const int32 EndTick,const float DeltaSeconds,
    const float OldPhase,FOneStatePhase& Out)
{
    Out=FOneStatePhase();
    const int64 Duration=static_cast<int64>(EndTick)-StartTick;
    if (Duration<=0 || Duration>MAX_int32 || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds<0.0f ||
        !FMath::IsFinite(OldPhase) || OldPhase<0.0f || OldPhase>=1.0f) return false;
    const double QuantizedDelta=static_cast<double>(DeltaSeconds)*30.0*160.0;
    if (!FMath::IsFinite(QuantizedDelta) || QuantizedDelta>=static_cast<double>(MAX_int32)+1.0) return false;
    Out.DeltaTicks=static_cast<int32>(QuantizedDelta);
    const float Inverse=static_cast<float>(1.0/static_cast<double>(Duration));
    const float Rate=static_cast<float>(static_cast<double>(Inverse)/1.0);
    float Phase=static_cast<float>(static_cast<double>(Out.DeltaTicks)*Rate+OldPhase);
    if (!FMath::IsFinite(Phase) || Phase<0.0f) return false;
    int32 Wraps=0;
    while (Phase>=1.0f)
    {
        // Keep native repeated binary32 subtraction; bound pathological host
        // inputs instead of replacing it with a double modulo or clamp.
        if (++Wraps>4096) return false;
        const float Next=static_cast<float>(static_cast<double>(Phase)-1.0);
        if (Next>=Phase) return false;
        Phase=Next;
    }
    const float LocalFloat=static_cast<float>(static_cast<double>(Duration)*Phase);
    const double LocalTick=FMath::FloorToDouble(static_cast<double>(LocalFloat));
    const double AbsoluteTick=static_cast<double>(StartTick)+LocalTick;
    if (!FMath::IsFinite(LocalFloat) || LocalTick<0.0 || LocalTick>Duration ||
        AbsoluteTick<MIN_int32 || AbsoluteTick>MAX_int32) return false;
    Out.Phase=Phase;
    Out.SampleTick=static_cast<int32>(AbsoluteTick);
    return true;
}

bool ComposeCached(const FRedFactionEntitySpeechEyeOffsets& Offsets,
    const int32 CurrentSlot,const int32 PendingSlot,const float Total,const float Elapsed,
    const FRedFactionEntitySpeechReferenceFrame& CommonFrame,FVector3f& OutPositionRF)
{
    OutPositionRF=FVector3f::ZeroVector;
    if (!FMath::IsFinite(Total) || !FMath::IsFinite(Elapsed) || !Private::Finite(CommonFrame.PositionRF) ||
        !Private::Finite(CommonFrame.Rows[0]) || !Private::Finite(CommonFrame.Rows[1]) ||
        !Private::Finite(CommonFrame.Rows[2])) return false;
    const bool bCurrentCrouched=Private::Crouched(CurrentSlot);
    const bool bPendingCrouched=Private::Crouched(PendingSlot);
    FVector3f Rotated;
    if (Total<=0.0f || bCurrentCrouched==bPendingCrouched)
    {
        if (bCurrentCrouched)
        {
            if (!Offsets.bCrouchedAvailable || !Private::Finite(Offsets.CrouchedRF)) return false;
            Rotated=Private::Rotate(Offsets.CrouchedRF,CommonFrame);
        }
        else
        {
            if (!Offsets.bStandingAvailable || !Private::Finite(Offsets.StandingRF)) return false;
            Rotated=Private::Rotate(Offsets.StandingRF,CommonFrame);
        }
    }
    else
    {
        if (!Offsets.bStandingAvailable || !Offsets.bCrouchedAvailable ||
            !Private::Finite(Offsets.StandingRF) || !Private::Finite(Offsets.CrouchedRF)) return false;
        float CrouchWeight=static_cast<float>(static_cast<double>(Elapsed)/Total);
        if (bCurrentCrouched) CrouchWeight=static_cast<float>(1.0-static_cast<double>(CrouchWeight));
        const float StandWeight=static_cast<float>(1.0-static_cast<double>(CrouchWeight));
        const FVector3f Stand=Private::Scale(Private::Rotate(Offsets.StandingRF,CommonFrame),StandWeight);
        const FVector3f Crouch=Private::Scale(Private::Rotate(Offsets.CrouchedRF,CommonFrame),CrouchWeight);
        Rotated=Private::Add(Stand,Crouch);
    }
    OutPositionRF=Private::Add(CommonFrame.PositionRF,Rotated);
    return Private::Finite(OutPositionRF);
}
}
