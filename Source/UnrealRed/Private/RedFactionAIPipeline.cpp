#include "RedFactionAIPipeline.h"
#include "RedFactionImportTypes.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include <cmath>

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionAIPipeline, Log, All);

FRedFactionAIPipelineProfile FRedFactionAIPipelineProfile::ForPipeline(
    const ERedFactionAIPipeline Pipeline)
{
    FRedFactionAIPipelineProfile Profile;
    if (ResolveRedFactionAIPipeline(Pipeline) == ERedFactionAIPipeline::Unreal)
    {
        Profile.bUseDecodedRoomAndAnchorSelection = false;
        Profile.bUseDecodedAmbientActionScheduler = false;
        Profile.bUseDecodedTargetCandidateEnumeration = false;
        Profile.bUseDecodedTargetRetention = false;
        Profile.bUseDecodedDamageResponse = false;
        Profile.bUseDecodedFriendlinessAdmission = false;
        Profile.bUseDecodedDirectionalAdmission = false;
        Profile.bUseUnrealPerception = true;
        Profile.bUseUnrealPathFollowing = true;
        Profile.bUseUnrealReachableRoaming = true;
        Profile.bUseAdvancedCombatIntelligence = true;
        Profile.bUseUnrealHearing = true;
        Profile.bUseUnrealDamageSense = true;
        Profile.SightRadiusCentimeters = 3600.0f;
        Profile.LoseSightRadiusCentimeters = 4800.0f;
        Profile.HearingRangeCentimeters = 5200.0f;
        Profile.ThreatMemorySeconds = 8.0f;
        Profile.TacticalQueryIntervalSeconds = 0.45f;
        Profile.MaximumProjectileLeadSeconds = 1.25f;
        Profile.PeripheralVisionHalfAngleDegrees = 100.0f;
        Profile.MoveAcceptanceRadiusCentimeters = 75.0f;
    }
    return Profile;
}

FRedFactionOriginalAITargetSelection
FRedFactionOriginalAITargetSelection::SelectStrictMinimum(
    const TConstArrayView<FRedFactionOriginalAITargetCandidate> Candidates,
    const float MaximumWeightedDistanceCentimeters)
{
    FRedFactionOriginalAITargetSelection Selection;
    if (!FMath::IsFinite(MaximumWeightedDistanceCentimeters) ||
        MaximumWeightedDistanceCentimeters <= 0.0f)
    {
        return Selection;
    }

    float BestWeightedDistance = MaximumWeightedDistanceCentimeters;
    for (const FRedFactionOriginalAITargetCandidate& Candidate : Candidates)
    {
        if (!Candidate.bEligible ||
            !Candidate.bPathClear ||
            Candidate.StableIdentifier == INDEX_NONE ||
            !FMath::IsFinite(Candidate.DistanceCentimeters) ||
            Candidate.DistanceCentimeters < 0.0f ||
            !FMath::IsFinite(Candidate.DistanceMultiplier) ||
            Candidate.DistanceMultiplier <= 0.0f)
        {
            continue;
        }

        const float WeightedDistance =
            Candidate.DistanceCentimeters * Candidate.DistanceMultiplier;
        if (!FMath::IsFinite(WeightedDistance) ||
            WeightedDistance >= BestWeightedDistance)
        {
            continue;
        }

        BestWeightedDistance = WeightedDistance;
        Selection.StableIdentifier = Candidate.StableIdentifier;
        Selection.WeightedDistanceCentimeters = WeightedDistance;
    }
    return Selection;
}

bool FRedFactionOriginalAIFriendlinessAdmission::IsValidCode(const int32 Code)
{
    return Code >= 0 && Code < CodeCount;
}

bool FRedFactionOriginalAIFriendlinessAdmission::IsAdmitted(
    const int32 OwnerCode,
    const int32 CandidateCode,
    const bool bExplicitIdentifierOverride)
{
    if (!IsValidCode(OwnerCode) || !IsValidCode(CandidateCode))
    {
        return false;
    }

    static constexpr uint8 AdmissionMatrix[CodeCount * CodeCount] = {
        0, 0, 1, 1,
        0, 0, 0, 0,
        1, 0, 0, 1,
        1, 1, 1, 1,
    };
    return AdmissionMatrix[OwnerCode * CodeCount + CandidateCode] != 0 ||
        bExplicitIdentifierOverride;
}

bool FRedFactionOriginalAITargetAdmissionHistory::ShouldAppendChangedTarget(
    const bool bIdentifierChanged,
    const bool bHasIncomingIdentifier,
    const int32 NumericMode)
{
    return bIdentifierChanged &&
        bHasIncomingIdentifier &&
        (NumericMode == 3 || NumericMode == 7);
}

float FRedFactionOriginalAIDirectionalAdmission::ResolveNativeClassSourceDotThreshold(
    const float FullFieldOfViewDegrees)
{
    //631080 is the binary32 pi value promoted to double.423D07 stores the
    //angle to float before4108A0 consumes it; do not halve degrees first.
    constexpr double NativePi = 3.1415927410125732421875;
    const float Radians = static_cast<float>(
        static_cast<double>(FullFieldOfViewDegrees) * NativePi / 180.0 / 2.0);
    //The host libm cosine is the transcendental endpoint adapter for the
    //native x87 cosine wrapper; no bit-identical x87 result is claimed.
    return static_cast<float>(std::cos(static_cast<double>(Radians)));
}

float FRedFactionOriginalAIDirectionalAdmission::ResolveNativeRflSourceDotThreshold(
    const int32 FullFieldOfViewDegrees)
{
    //481AE0 FILD loads the signed integer directly. Casting it to float here
    //would lose authored low bits before the required481AF5 float store.
    constexpr double NativePi = 3.1415927410125732421875;
    const float Radians = static_cast<float>(
        static_cast<double>(FullFieldOfViewDegrees) * NativePi / 180.0 / 2.0);
    return static_cast<float>(std::cos(static_cast<double>(Radians)));
}

bool FRedFactionOriginalAIDirectionalAdmission::TryResolveDotThreshold(
    const int32 FullFieldOfViewDegrees,
    float& OutDotThreshold)
{
    if (FullFieldOfViewDegrees < 0 || FullFieldOfViewDegrees > 360)
    {
        OutDotThreshold = 0.0f;
        return false;
    }

    OutDotThreshold = FMath::Cos(
        FMath::DegreesToRadians(static_cast<float>(FullFieldOfViewDegrees) * 0.5f));
    return FMath::IsFinite(OutDotThreshold);
}

bool FRedFactionOriginalAIDirectionalAdmission::IsAdmitted(
    const FVector& OwnerForward,
    const FVector& DirectionToCandidate,
    const float DotThreshold)
{
    if (!FMath::IsFinite(DotThreshold))
    {
        return false;
    }

    const FVector NormalizedForward = OwnerForward.GetSafeNormal();
    const FVector NormalizedDirection = DirectionToCandidate.GetSafeNormal();
    if (NormalizedForward.IsNearlyZero() || NormalizedDirection.IsNearlyZero())
    {
        return false;
    }

    return FVector::DotProduct(NormalizedForward, NormalizedDirection) >= DotThreshold;
}

bool FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
    const bool bMultiplayerOrSplitScreen,
    const bool bSourceInactive,
    const bool bRecipientIsSource,
    const int32 SourceFriendlinessCode,
    const int32 RecipientFriendlinessCode,
    const int32 RecipientNumericMode)
{
    return !bMultiplayerOrSplitScreen &&
        !bSourceInactive &&
        !bRecipientIsSource &&
        RecipientFriendlinessCode == SourceFriendlinessCode &&
        (RecipientNumericMode == 2 || RecipientNumericMode == 4);
}

bool FRedFactionOriginalAIPeerDirectionalAdmission::ApplyOneShot(
    bool& bPendingBypass,
    const FVector& OwnerForward,
    const FVector& DirectionToCandidate,
    const float DotThreshold)
{
    if (bPendingBypass)
    {
        bPendingBypass = false;
        return true;
    }

    return FRedFactionOriginalAIDirectionalAdmission::IsAdmitted(
        OwnerForward,
        DirectionToCandidate,
        DotThreshold);
}

bool FRedFactionOriginalAIAuthoredMode::TryTranslate(
    const uint8 AuthoredOption,
    int32& OutNumericMode)
{
    static constexpr int32 TranslationTable[5] = {1, 2, 4, 5, 11};
    if (AuthoredOption >= UE_ARRAY_COUNT(TranslationTable))
    {
        OutNumericMode = INDEX_NONE;
        return false;
    }

    OutNumericMode = TranslationTable[AuthoredOption];
    return true;
}

int32 FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(
    const FString& Name,
    const TArray<FRedFactionWaypointList>& Lists)
{
    if (Name.IsEmpty())
    {
        return INDEX_NONE;
    }
    return Lists.IndexOfByPredicate([&Name](const FRedFactionWaypointList& List)
    {
        return List.Name.Equals(Name, ESearchCase::IgnoreCase);
    });
}

bool FRedFactionOriginalAITargetWritePolicy::CanAcceptChangedTarget(
    const bool bOwnerPlayerAssociated, const bool bOwnerRuntimeAIEnabled,
    const bool bOwnerSentient, const int32 CurrentNumericMode,
    const bool bPlayerOnlyTargets, const bool bTargetPlayerAssociated)
{
    // 0x40BA80 -> 0x434010. Equal/self identities are handled by the caller.
    const bool bOwnerAdmitted = CurrentNumericMode == 15 ||
        (!bOwnerPlayerAssociated && (bOwnerRuntimeAIEnabled || bOwnerSentient));
    return bOwnerAdmitted && (!bPlayerOnlyTargets || bTargetPlayerAssociated);
}

bool FRedFactionOriginalAISavedState::Configure(
    const uint8 AuthoredOption,
    const FString& EntityClassName,
    const bool bHasSavedWaypointList)
{
    bHasWaypointList = bHasSavedWaypointList;
    if (!FRedFactionOriginalAIAuthoredMode::TryTranslate(AuthoredOption, NumericMode))
    {
        SecondaryState = INDEX_NONE;
        bHasWaypointList = false;
        return false;
    }
    // 0x4811C0 applies this before 0x40A260 saves the mode/secondary.
    if (NumericMode == 2 && EntityClassName.Equals(TEXT("camera2"), ESearchCase::IgnoreCase))
    {
        NumericMode = 15;
    }
    SecondaryState = NumericMode == 5 ? 4 : 0;
    return true;
}

bool FRedFactionOriginalAISavedState::RestoreWithoutRoute(
    const bool bMultiplayerOrSplitScreen,
    int32& InOutNumericMode,
    int32& InOutSecondaryState) const
{
    if (NumericMode == INDEX_NONE)
    {
        return false;
    }
    if (NumericMode == 4)
    {
        // 0x40A2A0 requires admission before restoring an existing list.
        if (bHasWaypointList) { return false; }
        InOutNumericMode = FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(
            2, bMultiplayerOrSplitScreen);
        // Missing list: do not overwrite the caller's secondary state.
        return true;
    }
    InOutNumericMode = FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(
        NumericMode, bMultiplayerOrSplitScreen);
    InOutSecondaryState = SecondaryState;
    return true;
}

bool FRedFactionOriginalAIAuthoredMode::TryResolveInitialStateWithoutRoute(
    const uint8 AuthoredOption,
    const FString& EntityClassName,
    const bool bHasSavedWaypointList,
    const bool bMultiplayerOrSplitScreen,
    int32& OutNumericMode,
    int32& OutSecondaryState)
{
    FRedFactionOriginalAISavedState Saved;
    if (!Saved.Configure(AuthoredOption, EntityClassName, bHasSavedWaypointList))
    {
        OutNumericMode = OutSecondaryState = INDEX_NONE;
        return false;
    }
    // RF 0x4033C0 initializes current fields before the loader restores.
    OutNumericMode = OutSecondaryState = 0;
    return Saved.RestoreWithoutRoute(bMultiplayerOrSplitScreen, OutNumericMode, OutSecondaryState);
}

int32 FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(
    const int32 RequestedNumericMode,
    const bool bMultiplayerOrSplitScreen)
{
    return bMultiplayerOrSplitScreen && RequestedNumericMode == 2
        ? 3
        : RequestedNumericMode;
}

URedFactionAIPipelineSettings::URedFactionAIPipelineSettings()
{
    DefaultAIPipeline = ERedFactionAIPipeline::Original;
}

FName URedFactionAIPipelineSettings::GetCategoryName() const
{
    return TEXT("Game");
}

void URedFactionAIPipelineSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    if (const URedFactionAIPipelineSettings* Settings =
            GetDefault<URedFactionAIPipelineSettings>())
    {
        AIPipeline = ResolveRedFactionAIPipeline(Settings->DefaultAIPipeline);
    }

    FString CommandLinePipeline;
    if (FParse::Value(FCommandLine::Get(), TEXT("RFAIPipeline="), CommandLinePipeline))
    {
        bPipelineChosen = true;
        CommandLinePipeline.TrimStartAndEndInline();
        if (CommandLinePipeline.Equals(TEXT("Original"), ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(TEXT("OriginalAI"), ESearchCase::IgnoreCase))
        {
            AIPipeline = ERedFactionAIPipeline::Original;
        }
        else if (CommandLinePipeline.Equals(TEXT("Alt"), ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(TEXT("AltAI"), ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(TEXT("Unreal"), ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(TEXT("UnrealAI"), ESearchCase::IgnoreCase))
        {
            AIPipeline = ERedFactionAIPipeline::Unreal;
        }
        else
        {
            bPipelineChosen = false;
            UE_LOG(
                LogRedFactionAIPipeline,
                Warning,
                TEXT("Ignoring unknown -RFAIPipeline value '%s'; expected Original or AltAI."),
                *CommandLinePipeline);
        }
    }

    UE_LOG(
        LogRedFactionAIPipeline,
        Log,
        TEXT("Initialized Red Faction AI pipeline: %s."),
        *DescribeAIPipeline(AIPipeline));
}

void URedFactionAIPipelineSubsystem::SetAIPipeline(
    const ERedFactionAIPipeline NewPipeline)
{
    const ERedFactionAIPipeline ResolvedPipeline =
        ResolveRedFactionAIPipeline(NewPipeline);
    bPipelineChosen = true;
    if (AIPipeline == ResolvedPipeline)
    {
        return;
    }

    AIPipeline = ResolvedPipeline;
    UE_LOG(
        LogRedFactionAIPipeline,
        Log,
        TEXT("Selected Red Faction AI pipeline: %s."),
        *DescribeAIPipeline(AIPipeline));
    AIPipelineChanged.Broadcast(AIPipeline);
}

void URedFactionAIPipelineSubsystem::ApplyAuthoritativeAIPipeline(
    const ERedFactionAIPipeline NewPipeline)
{
    TGuardValue<bool> AuthorityGuard(bApplyingAuthoritativeAIPipeline, true);
    SetAIPipeline(NewPipeline);
}

ERedFactionAIPipeline URedFactionAIPipelineSubsystem::ResolveAIPipeline(
    const UObject* WorldContextObject)
{
    const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    if (const URedFactionAIPipelineSubsystem* Subsystem = GameInstance
            ? GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>()
            : nullptr)
    {
        return Subsystem->GetAIPipeline();
    }

    if (const URedFactionAIPipelineSettings* Settings =
            GetDefault<URedFactionAIPipelineSettings>())
    {
        return ResolveRedFactionAIPipeline(Settings->DefaultAIPipeline);
    }

    return ERedFactionAIPipeline::Original;
}

ERedFactionAIPipeline URedFactionAIPipelineSubsystem::ResolveMatchBotAIPipeline(
    const UObject* WorldContextObject)
{
    const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    const auto* Subsystem = GameInstance ? GameInstance->GetSubsystem<URedFactionAIPipelineSubsystem>() : nullptr;
    return Subsystem && !Subsystem->bPipelineChosen
        ? ERedFactionAIPipeline::Unreal : ResolveAIPipeline(WorldContextObject);
}

FString URedFactionAIPipelineSubsystem::DescribeAIPipeline(
    const ERedFactionAIPipeline Pipeline)
{
    return ResolveRedFactionAIPipeline(Pipeline) == ERedFactionAIPipeline::Unreal
        ? TEXT("Alt AI")
        : TEXT("Original AI");
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAIPipelineProfileTest,
    "UnrealRed.AI.PipelineProfiles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIPipelineProfileTest::RunTest(const FString& Parameters)
{
    const FRedFactionAIPipelineProfile Original =
        FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Original);
    const FRedFactionAIPipelineProfile Unreal =
        FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal);

    TestTrue(
        TEXT("Original AI preserves decoded room and anchor selection"),
        Original.bUseDecodedRoomAndAnchorSelection);
    TestTrue(
        TEXT("Original AI preserves the decoded ambient action scheduler"),
        Original.bUseDecodedAmbientActionScheduler);
    TestTrue(
        TEXT("Original AI uses decoded target-candidate enumeration"),
        Original.bUseDecodedTargetCandidateEnumeration);
    TestTrue(
        TEXT("Original AI preserves a validated target when enumeration has no replacement"),
        Original.bUseDecodedTargetRetention);
    TestTrue(
        TEXT("Original AI routes damage sources through the decoded target response"),
        Original.bUseDecodedDamageResponse);
    TestTrue(
        TEXT("Original AI uses the decoded directional friendliness admission matrix"),
        Original.bUseDecodedFriendlinessAdmission);
    TestTrue(
        TEXT("Original AI applies authored field-of-view admission"),
        Original.bUseDecodedDirectionalAdmission);
    TestFalse(
        TEXT("Original AI does not delegate decisions to Unreal perception"),
        Original.bUseUnrealPerception);
    TestFalse(
        TEXT("Original AI does not delegate locomotion to Unreal path following"),
        Original.bUseUnrealPathFollowing);
    TestTrue(
        TEXT("Alt AI uses Unreal perception"),
        Unreal.bUseUnrealPerception);
    TestTrue(
        TEXT("Alt AI uses Unreal path following"),
        Unreal.bUseUnrealPathFollowing);
    TestTrue(
        TEXT("Alt AI chooses roaming goals from reachable navigation"),
        Unreal.bUseUnrealReachableRoaming);
    TestTrue(
        TEXT("Alt AI enables the advanced tactical combat policy"),
        Unreal.bUseAdvancedCombatIntelligence);
    TestTrue(
        TEXT("Alt AI listens for weapon noise"),
        Unreal.bUseUnrealHearing);
    TestTrue(
        TEXT("Alt AI reacts to UE damage stimuli"),
        Unreal.bUseUnrealDamageSense);
    TestFalse(
        TEXT("Original AI does not use the Alt AI tactical policy"),
        Original.bUseAdvancedCombatIntelligence);
    TestFalse(
        TEXT("Alt AI does not apply the Original friendliness matrix"),
        Unreal.bUseDecodedFriendlinessAdmission);
    TestFalse(
        TEXT("Alt AI owns its perception field of view"),
        Unreal.bUseDecodedDirectionalAdmission);
    TestTrue(
        TEXT("Alt AI has a larger lose-sight envelope than acquisition envelope"),
        Unreal.LoseSightRadiusCentimeters > Unreal.SightRadiusCentimeters);
    TestEqual(
        TEXT("Invalid serialized AI modes fail closed to Original AI"),
        ResolveRedFactionAIPipeline(static_cast<ERedFactionAIPipeline>(255)),
        ERedFactionAIPipeline::Original);
    TestEqual(
        TEXT("Original pipeline has the exact Dev Menu label"),
        URedFactionAIPipelineSubsystem::DescribeAIPipeline(ERedFactionAIPipeline::Original),
        FString(TEXT("Original AI")));
    return TestEqual(
        TEXT("Alternate pipeline has the exact Dev Menu label"),
        URedFactionAIPipelineSubsystem::DescribeAIPipeline(ERedFactionAIPipeline::Unreal),
        FString(TEXT("Alt AI")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalAITargetSelectionTest,
    "UnrealRed.AI.Original.TargetSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalAITargetSelectionTest::RunTest(const FString& Parameters)
{
    TArray<FRedFactionOriginalAITargetCandidate> Candidates;
    Candidates.Add({11, 900.0f, 1.0f, true, true});
    Candidates.Add({22, 450.0f, 1.0f, true, false});
    Candidates.Add({33, 700.0f, 1.0f, true, true});
    Candidates.Add({44, 700.0f, 1.0f, true, true});

    const FRedFactionOriginalAITargetSelection Selection =
        FRedFactionOriginalAITargetSelection::SelectStrictMinimum(
            Candidates,
            1000.0f);
    TestEqual(
        TEXT("The minimum accepted weighted-distance candidate is selected"),
        Selection.StableIdentifier,
        33);
    TestEqual(
        TEXT("Equal weighted scores retain the earlier active-list candidate"),
        Selection.WeightedDistanceCentimeters,
        700.0f);

    Candidates[0].DistanceCentimeters = 1000.0f;
    Candidates[2].bEligible = false;
    Candidates[3].bEligible = false;
    const FRedFactionOriginalAITargetSelection ThresholdSelection =
        FRedFactionOriginalAITargetSelection::SelectStrictMinimum(
            Candidates,
            1000.0f);
    TestEqual(
        TEXT("A score equal to the caller threshold is rejected"),
        ThresholdSelection.StableIdentifier,
        INDEX_NONE);

    Candidates[0] = {55, 300.0f, 2.0f, true, true};
    Candidates[2] = {66, 500.0f, 1.0f, true, true};
    const FRedFactionOriginalAITargetSelection WeightedSelection =
        FRedFactionOriginalAITargetSelection::SelectStrictMinimum(
            Candidates,
            1000.0f);
    return TestEqual(
        TEXT("Per-candidate distance multipliers participate in strict ordering"),
        WeightedSelection.StableIdentifier,
        66);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalAIAdmissionContractsTest,
    "UnrealRed.AI.Original.DecodedAdmissionContracts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalAIAdmissionContractsTest::RunTest(const FString& Parameters)
{
    static constexpr bool ExpectedMatrix[4][4] = {
        {false, false, true, true},
        {false, false, false, false},
        {true, false, false, true},
        {true, true, true, true},
    };
    for (int32 OwnerCode = 0; OwnerCode < 4; ++OwnerCode)
    {
        for (int32 CandidateCode = 0; CandidateCode < 4; ++CandidateCode)
        {
            TestEqual(
                *FString::Printf(
                    TEXT("Friendliness matrix pair [%d][%d] matches RF.exe"),
                    OwnerCode,
                    CandidateCode),
                FRedFactionOriginalAIFriendlinessAdmission::IsAdmitted(
                    OwnerCode,
                    CandidateCode),
                ExpectedMatrix[OwnerCode][CandidateCode]);
        }
    }

    TestTrue(
        TEXT("A valid exact-identifier override admits a zero matrix pair"),
        FRedFactionOriginalAIFriendlinessAdmission::IsAdmitted(1, 2, true));
    TestFalse(
        TEXT("Robust admission rejects an invalid owner code before indexing"),
        FRedFactionOriginalAIFriendlinessAdmission::IsAdmitted(4, 2, true));
    TestEqual(
        TEXT("The local player-associated entity uses decoded numeric code 2"),
        FRedFactionOriginalAIFriendlinessAdmission::LocalPlayerEntityCode,
        2);
    TestTrue(
        TEXT("A changed non-sentinel target is recorded in numeric mode 3"),
        FRedFactionOriginalAITargetAdmissionHistory::ShouldAppendChangedTarget(
            true,
            true,
            3));
    TestTrue(
        TEXT("A changed non-sentinel target is recorded in numeric mode 7"),
        FRedFactionOriginalAITargetAdmissionHistory::ShouldAppendChangedTarget(
            true,
            true,
            7));
    TestFalse(
        TEXT("An equal target is not appended again"),
        FRedFactionOriginalAITargetAdmissionHistory::ShouldAppendChangedTarget(
            false,
            true,
            3));
    TestFalse(
        TEXT("The sentinel target is not recorded"),
        FRedFactionOriginalAITargetAdmissionHistory::ShouldAppendChangedTarget(
            true,
            false,
            3));
    TestFalse(
        TEXT("Other numeric modes do not append target admission history"),
        FRedFactionOriginalAITargetAdmissionHistory::ShouldAppendChangedTarget(
            true,
            true,
            2));

    float FullHemisphereThreshold = 1.0f;
    TestTrue(
        TEXT("A 180-degree authored field of view resolves"),
        FRedFactionOriginalAIDirectionalAdmission::TryResolveDotThreshold(
            180,
            FullHemisphereThreshold));
    TestTrue(
        TEXT("A 180-degree authored field of view has a zero dot threshold"),
        FMath::IsNearlyZero(FullHemisphereThreshold, KINDA_SMALL_NUMBER));
    TestTrue(
        TEXT("The inclusive threshold admits a perpendicular candidate"),
        FRedFactionOriginalAIDirectionalAdmission::IsAdmitted(
            FVector::ForwardVector,
            FVector::RightVector,
            FullHemisphereThreshold));
    TestFalse(
        TEXT("The directional gate rejects a candidate behind the owner"),
        FRedFactionOriginalAIDirectionalAdmission::IsAdmitted(
            FVector::ForwardVector,
            -FVector::ForwardVector,
            FullHemisphereThreshold));
    TestFalse(
        TEXT("An invalid authored field of view fails closed"),
        FRedFactionOriginalAIDirectionalAdmission::TryResolveDotThreshold(
            361,
            FullHemisphereThreshold));

    TestTrue(
        TEXT("Standalone mode 2 with equal raw friendliness arms a peer"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            false,
            false,
            2,
            2,
            2));
    TestTrue(
        TEXT("Standalone mode 4 with equal raw friendliness arms a peer"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            false,
            false,
            1,
            1,
            4));
    TestTrue(
        TEXT("Peer propagation compares raw friendliness values without clamping"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            false,
            false,
            99,
            99,
            2));
    TestFalse(
        TEXT("Multiplayer or split-screen suppresses peer propagation"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            true,
            false,
            false,
            2,
            2,
            2));
    TestFalse(
        TEXT("An inactive source suppresses peer propagation"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            true,
            false,
            2,
            2,
            2));
    TestFalse(
        TEXT("The source owner is not armed as its own peer"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            false,
            true,
            2,
            2,
            2));
    TestFalse(
        TEXT("Unequal friendliness does not arm a peer"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            false,
            false,
            2,
            3,
            2));
    TestFalse(
        TEXT("Numeric values outside 2 and 4 do not arm a peer"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ShouldArmRecipient(
            false,
            false,
            false,
            2,
            2,
            3));

    bool bPendingDirectionalBypass = true;
    TestTrue(
        TEXT("The armed one-shot bypass admits a candidate behind the owner"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ApplyOneShot(
            bPendingDirectionalBypass,
            FVector::ForwardVector,
            -FVector::ForwardVector,
            FullHemisphereThreshold));
    TestFalse(
        TEXT("The one-shot bypass is consumed immediately"),
        bPendingDirectionalBypass);
    TestFalse(
        TEXT("The next candidate is evaluated by the directional dot test"),
        FRedFactionOriginalAIPeerDirectionalAdmission::ApplyOneShot(
            bPendingDirectionalBypass,
            FVector::ForwardVector,
            -FVector::ForwardVector,
            FullHemisphereThreshold));

    const int32 ExpectedModes[5] = {1, 2, 4, 5, 11};
    for (uint8 AuthoredOption = 0; AuthoredOption < UE_ARRAY_COUNT(ExpectedModes); ++AuthoredOption)
    {
        int32 NumericMode = INDEX_NONE;
        TestTrue(
            *FString::Printf(TEXT("Authored AI option %u translates"), AuthoredOption),
            FRedFactionOriginalAIAuthoredMode::TryTranslate(AuthoredOption, NumericMode));
        TestEqual(
            *FString::Printf(TEXT("Authored AI option %u retains its exact numeric mode"), AuthoredOption),
            NumericMode,
            ExpectedModes[AuthoredOption]);
    }

    int32 InvalidMode = 99;
    TestFalse(
        TEXT("An out-of-range authored AI option fails safely"),
        FRedFactionOriginalAIAuthoredMode::TryTranslate(5, InvalidMode));
    TestEqual(TEXT("A failed mode translation clears its output"), InvalidMode, INDEX_NONE);
    TestEqual(
        TEXT("Standalone mode writes retain numeric mode 2"),
        FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(2, false),
        2);
    TestEqual(
        TEXT("RF multiplayer or split-screen mode writes replace numeric mode 2 with 3"),
        FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(2, true),
        3);
    TestEqual(
        TEXT("RF multiplayer mode writes retain every non-2 numeric mode"),
        FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(11, true),
        11);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalAIAuthoredStartupTest,
    "UnrealRed.AI.Original.AuthoredStartup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalAIAuthoredStartupTest::RunTest(const FString& Parameters)
{
    struct FCase
    {
        uint8 Option;
        const TCHAR* Class;
        bool bList;
        bool bMultiplayer;
        bool bResolved;
        int32 Mode;
        int32 Secondary;
    };
    const FCase Cases[] = {
        {0, TEXT("guard"), false, false, true, 1, 0},
        {1, TEXT("guard"), false, false, true, 2, 0},
        {1, TEXT("guard"), false, true, true, 3, 0},
        {1, TEXT("CAMERA2"), false, true, true, 15, 0},
        {1, TEXT("camera2 "), false, false, true, 2, 0},
        {2, TEXT("guard"), false, false, true, 2, 0},
        {2, TEXT("camera2"), false, true, true, 3, 0},
        {2, TEXT("guard"), true, false, false, 0, 0},
        {2, TEXT("guard"), true, true, false, 0, 0},
        {3, TEXT("guard"), false, false, true, 5, 4},
        {3, TEXT("guard"), true, true, true, 5, 4},
        {4, TEXT("guard"), true, false, true, 11, 0},
        {255, TEXT("guard"), false, false, false, INDEX_NONE, INDEX_NONE},
    };
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Cases); ++Index)
    {
        const FCase& Case = Cases[Index];
        int32 Mode = 123;
        int32 Secondary = 456;
        const FString Label = FString::Printf(TEXT("Startup case %d"), Index);
        TestEqual(*Label, FRedFactionOriginalAIAuthoredMode::TryResolveInitialStateWithoutRoute(
            Case.Option, Case.Class, Case.bList, Case.bMultiplayer, Mode, Secondary), Case.bResolved);
        TestEqual(*(Label + TEXT(" mode")), Mode, Case.Mode);
        TestEqual(*(Label + TEXT(" secondary")), Secondary, Case.Secondary);
    }

    TArray<FRedFactionWaypointList> Lists;
    Lists.AddDefaulted_GetRef().Name = TEXT("Patrol");
    Lists.AddDefaulted_GetRef().Name = TEXT("PATROL");
    Lists.AddDefaulted_GetRef().Name = TEXT("none");
    Lists.AddDefaulted_GetRef().Name = TEXT("");
    TestEqual(TEXT("First exact case-insensitive list wins"),
        FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(TEXT("patrol"), Lists), 0);
    TestEqual(TEXT("No prefix match"),
        FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(TEXT("pat"), Lists), INDEX_NONE);
    TestEqual(TEXT("Names are not trimmed"),
        FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(TEXT(" patrol"), Lists), INDEX_NONE);
    TestEqual(TEXT("A real list named none is not a sentinel"),
        FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(TEXT("NONE"), Lists), 2);
    TestEqual(TEXT("Empty authored name skips even an empty-named list"),
        FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(TEXT(""), Lists), INDEX_NONE);
    Lists.Reset();
    TestEqual(TEXT("Replacement level cannot reuse an old list index"),
        FRedFactionOriginalAIAuthoredMode::FindAuthoredWaypointList(TEXT("patrol"), Lists), INDEX_NONE);
    return !HasAnyErrors();
}
#endif
