#pragma once

#include "CoreMinimal.h"

// Native RF row axes, without UE axis conversion or quaternion normalization.
struct FRedFactionEntitySpeechReferenceFrame
{
    FVector3f PositionRF=FVector3f::ZeroVector;
    FVector3f Rows[3]={FVector3f(1,0,0),FVector3f(0,1,0),FVector3f(0,0,1)};
};

struct FRedFactionEntitySpeechEyeOffsets
{
    FVector3f StandingRF=FVector3f::ZeroVector;
    FVector3f CrouchedRF=FVector3f::ZeroVector;
    bool bStandingAvailable=false;
    bool bCrouchedAvailable=false;
};

namespace RedFactionEntitySpeechReference
{
    struct FOneStatePhase
    {
        int32 DeltaTicks=0;
        float Phase=0.0f;
        int32 SampleTick=0;
    };

    // 586890's positive-duration one-state/mix1 domain. Resetting cyclic
    // mixes does not reset OldPhase; the crouch preparation inherits it.
    bool AdvanceOneState(int32 StartTick,int32 EndTick,float DeltaSeconds,
        float OldPhase,FOneStatePhase& Out);

    // 420870's ordinary cached-offset branch. Native current/pending slots
    // 8,9,10 are crouched. Elapsed/total is deliberately not clamped.
    // false is an explicit nonfinite/missing host-provider boundary.
    bool ComposeCached(const FRedFactionEntitySpeechEyeOffsets& Offsets,
        int32 CurrentSlot,int32 PendingSlot,float Total,float Elapsed,
        const FRedFactionEntitySpeechReferenceFrame& CommonFrame,
        FVector3f& OutPositionRF);
}
