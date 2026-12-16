#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"

enum class ERedFactionMoverEffect : uint8
{
    DepartAudio,
    StopAudio,
    StopLoopAudio,
    ActivateKeyEvent,
    SetLinkedPickupEnabled
};

struct FRedFactionMoverEffect
{
    ERedFactionMoverEffect Kind;
    int64 Uid = -1;
    bool bForward = true;
    int32 TargetKey = INDEX_NONE;
};

struct FRedFactionMoverFrameContext
{
    float DeltaSeconds = 0.0f;
    int64 NowMilliseconds = 0;
    bool bWorldPaused = false;
    bool bEndpointTriggerOccupied = false;
    bool bClosingTriggerOccupied = false;
};

// RF common type-8 motion state. Source units are retained until composition.
// Effects are ordered requests for the owning world; this class owns no actors,
// voices, portal registry or mission graph and does not infer their lifetimes.
class UNREALRED_API FRedFactionMoverRuntime
{
public:
    bool Initialize(const FRedFactionLevelMovingGroup& Group, FString& OutError);
    void AppendInitialEffects(TArray<FRedFactionMoverEffect>& OutEffects) const;
    bool Activate(int64 TriggerUid, TArray<FRedFactionMoverEffect>& OutEffects);
    bool Stop();
    void ApplyNewLevelSolidBinding();
    bool ReverseForEvent(bool bReverseForwardDirection);
    bool SetPausedForEvent(bool bPaused);
    bool ModifyTravelTimesForEvent(bool bIncrease, float Percent);
    void Step(const FRedFactionMoverFrameContext& Context, TArray<FRedFactionMoverEffect>& OutEffects);
    static bool ComposeChildPose(const FTransform& AuthoredPose,
        const TArray<const FRedFactionMoverRuntime*>& Contributors, FTransform& OutPose, FString& OutError);
    bool IsInitialized() const { return bInitialized; }
    bool IsActive() const { return TargetKey != INDEX_NONE; }
    const FRedFactionLevelMovingGroup& GetSource() const { return Source; }

    int32 CurrentKey = 0;
    int32 TargetKey = INDEX_NONE;
    int32 TerminalKey = INDEX_NONE;
    uint32 Flags = 0;
    FVector3f RawPosition = FVector3f::ZeroVector;
    float AngleRadians = 0.0f;
    float Speed = 0.0f;
    float ElapsedSeconds = 0.0f;
    float TravelledDistance = 0.0f;
    float RampSeconds = 0.0f;
    int64 WaitDeadlineMilliseconds = 0;
    int64 TriggerUid = -1;

private:
    void StepLinear(const FRedFactionMoverFrameContext& Context, TArray<FRedFactionMoverEffect>& Effects);
    void StepRotating(const FRedFactionMoverFrameContext& Context, TArray<FRedFactionMoverEffect>& Effects);
    void ReverseLinear();
    void Arrive(const FRedFactionMovingGroupKey& Key, TArray<FRedFactionMoverEffect>& Effects);
    void Emit(ERedFactionMoverEffect Kind, TArray<FRedFactionMoverEffect>& Effects, int64 Uid = -1) const;
    void ArmWait(float Seconds, int64 NowMilliseconds);
    FRedFactionLevelMovingGroup Source;
    bool bInitialized = false;
};
