#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionAIPipeline.generated.h"

struct FRedFactionWaypointList;

UENUM(BlueprintType)
enum class ERedFactionAIPipeline : uint8
{
    Original UMETA(DisplayName="Original AI"),
    Unreal UMETA(DisplayName="Alt AI")
};

inline ERedFactionAIPipeline ResolveRedFactionAIPipeline(
    const ERedFactionAIPipeline Pipeline)
{
    return Pipeline == ERedFactionAIPipeline::Unreal
        ? ERedFactionAIPipeline::Unreal
        : ERedFactionAIPipeline::Original;
}

struct UNREALRED_API FRedFactionAIPipelineProfile
{
    bool bUseDecodedRoomAndAnchorSelection = true;
    bool bUseDecodedAmbientActionScheduler = true;
    bool bUseDecodedTargetCandidateEnumeration = true;
    bool bUseDecodedTargetRetention = true;
    bool bUseDecodedDamageResponse = true;
    bool bUseDecodedFriendlinessAdmission = true;
    bool bUseDecodedDirectionalAdmission = true;
    bool bUseUnrealPerception = false;
    bool bUseUnrealPathFollowing = false;
    bool bUseUnrealReachableRoaming = false;
    bool bUseAdvancedCombatIntelligence = false;
    bool bUseUnrealHearing = false;
    bool bUseUnrealDamageSense = false;
    float SightRadiusCentimeters = 2600.0f;
    float LoseSightRadiusCentimeters = 3510.0f;
    float HearingRangeCentimeters = 4200.0f;
    float ThreatMemorySeconds = 8.0f;
    float TacticalQueryIntervalSeconds = 0.45f;
    float MaximumProjectileLeadSeconds = 1.25f;
    float PeripheralVisionHalfAngleDegrees = 90.0f;
    float MoveAcceptanceRadiusCentimeters = 90.0f;

    static FRedFactionAIPipelineProfile ForPipeline(ERedFactionAIPipeline Pipeline);
};

struct UNREALRED_API FRedFactionOriginalAITargetCandidate
{
    int32 StableIdentifier = INDEX_NONE;
    float DistanceCentimeters = 0.0f;
    float DistanceMultiplier = 1.0f;
    bool bEligible = false;
    bool bPathClear = false;
};

struct UNREALRED_API FRedFactionOriginalAITargetSelection
{
    int32 StableIdentifier = INDEX_NONE;
    float WeightedDistanceCentimeters = TNumericLimits<float>::Max();

    static FRedFactionOriginalAITargetSelection SelectStrictMinimum(
        TConstArrayView<FRedFactionOriginalAITargetCandidate> Candidates,
        float MaximumWeightedDistanceCentimeters);
};

struct UNREALRED_API FRedFactionOriginalAIFriendlinessAdmission
{
    static constexpr int32 CodeCount = 4;
    static constexpr int32 LocalPlayerEntityCode = 2;

    static bool IsValidCode(int32 Code);
    static bool IsAdmitted(
        int32 OwnerCode,
        int32 CandidateCode,
        bool bExplicitIdentifierOverride = false);
};

struct UNREALRED_API FRedFactionOriginalAITargetAdmissionHistory
{
    static bool ShouldAppendChangedTarget(
        bool bIdentifierChanged,
        bool bHasIncomingIdentifier,
        int32 NumericMode);
};

struct UNREALRED_API FRedFactionOriginalAIDirectionalAdmission
{
    // Source scalar conversion from423760/4811C0. These do not represent the
    // mutable native view matrix or later runtime Entity+840 writers.
    static float ResolveNativeClassSourceDotThreshold(float FullFieldOfViewDegrees);
    static float ResolveNativeRflSourceDotThreshold(int32 FullFieldOfViewDegrees);

    // Bounded compatibility helper, independent of the native source rules.
    static bool TryResolveDotThreshold(
        int32 FullFieldOfViewDegrees,
        float& OutDotThreshold);
    static bool IsAdmitted(
        const FVector& OwnerForward,
        const FVector& DirectionToCandidate,
        float DotThreshold);
};

struct UNREALRED_API FRedFactionOriginalAIPeerDirectionalAdmission
{
    static bool ShouldArmRecipient(
        bool bMultiplayerOrSplitScreen,
        bool bSourceInactive,
        bool bRecipientIsSource,
        int32 SourceFriendlinessCode,
        int32 RecipientFriendlinessCode,
        int32 RecipientNumericMode);
    static bool ApplyOneShot(
        bool& bPendingBypass,
        const FVector& OwnerForward,
        const FVector& DirectionToCandidate,
        float DotThreshold);
};

struct UNREALRED_API FRedFactionOriginalAITargetWritePolicy
{
    static bool CanAcceptChangedTarget(
        bool bOwnerPlayerAssociated, bool bOwnerRuntimeAIEnabled,
        bool bOwnerSentient, int32 CurrentNumericMode,
        bool bPlayerOnlyTargets, bool bTargetPlayerAssociated);
};

// Native AI+0x284/+0x2B8 remain separate from current mode/secondary. Script
// mode writes and Goto must not replace this authored restoration state.
struct UNREALRED_API FRedFactionOriginalAISavedState
{
    int32 NumericMode = 2;
    int32 SecondaryState = 0;
    bool bHasWaypointList = false;

    bool Configure(uint8 AuthoredOption, const FString& EntityClassName, bool bHasSavedWaypointList);
    // Existing mode-4 lists require route admission. On failure, leave both
    // current fields untouched. Missing lists write only current mode.
    bool RestoreWithoutRoute(bool bMultiplayerOrSplitScreen,
        int32& InOutNumericMode, int32& InOutSecondaryState) const;
};

struct UNREALRED_API FRedFactionOriginalAIAuthoredMode
{
    static bool TryTranslate(uint8 AuthoredOption, int32& OutNumericMode);
    // Loader lookup: empty names leave the saved index unset; otherwise use
    // the first exact case-insensitive name, including a literal "none".
    static int32 FindAuthoredWaypointList(
        const FString& Name,
        const TArray<FRedFactionWaypointList>& Lists);
    // Applies the decoded constructor -> authored save -> restore chain for
    // entities that do not require waypoint route admission. False for an
    // existing mode-4 list: the route owner must finish initialization.
    static bool TryResolveInitialStateWithoutRoute(
        uint8 AuthoredOption,
        const FString& EntityClassName,
        bool bHasSavedWaypointList,
        bool bMultiplayerOrSplitScreen,
        int32& OutNumericMode,
        int32& OutSecondaryState);
    static int32 ResolveModeWriterValue(
        int32 RequestedNumericMode,
        bool bMultiplayerOrSplitScreen);
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Red Faction AI"))
class UNREALRED_API URedFactionAIPipelineSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    URedFactionAIPipelineSettings();

    virtual FName GetCategoryName() const override;

    UPROPERTY(EditAnywhere, Config, Category="AI")
    ERedFactionAIPipeline DefaultAIPipeline;
};

DECLARE_MULTICAST_DELEGATE_OneParam(
    FRedFactionAIPipelineChanged,
    ERedFactionAIPipeline);

UCLASS()
class UNREALRED_API URedFactionAIPipelineSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;

    UFUNCTION(BlueprintCallable, Category="Red Faction|AI")
    void SetAIPipeline(ERedFactionAIPipeline NewPipeline);

    // The server selection broadcasts to every local controller in this game
    // instance. Keep its origin visible for the entire synchronous broadcast.
    void ApplyAuthoritativeAIPipeline(ERedFactionAIPipeline NewPipeline);
    bool IsApplyingAuthoritativeAIPipeline() const
    {
        return bApplyingAuthoritativeAIPipeline;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|AI")
    ERedFactionAIPipeline GetAIPipeline() const
    {
        return AIPipeline;
    }

    static ERedFactionAIPipeline ResolveAIPipeline(const UObject* WorldContextObject);
    // Red Faction had no bots, so match bots use the Unreal AI until somebody
    // picks a pipeline in the Dev menu or on the command line.
    static ERedFactionAIPipeline ResolveMatchBotAIPipeline(const UObject* WorldContextObject);
    static FString DescribeAIPipeline(ERedFactionAIPipeline Pipeline);

    FRedFactionAIPipelineChanged& OnAIPipelineChanged()
    {
        return AIPipelineChanged;
    }

private:
    UPROPERTY(Transient)
    ERedFactionAIPipeline AIPipeline = ERedFactionAIPipeline::Original;
    bool bPipelineChosen = false;

    FRedFactionAIPipelineChanged AIPipelineChanged;
    bool bApplyingAuthoritativeAIPipeline = false;
};
