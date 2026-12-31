#include "RedFactionWeaponGeomod.h"

#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    constexpr float RetailMinimumGeomodRadiusCentimeters = 100.0f;
}

bool RedFactionWeaponGeomod::ResolveImpactIdentity(
    const ARedFactionImportedLevelActor* LevelActor,
    const FHitResult& ImpactResult,
    FRedFactionGeomodImpactIdentity& OutIdentity)
{
    OutIdentity = FRedFactionGeomodImpactIdentity();
    if (!IsValid(LevelActor))
    {
        return false;
    }
    OutIdentity.bAuthoritative = LevelActor->ResolveGeomodImpactContext(
        ImpactResult,
        OutIdentity.SourceRoomId,
        OutIdentity.SourceRoomIndex,
        OutIdentity.SurfaceTextureName,
        OutIdentity.bOriginalWorldSurface);
    return OutIdentity.IsValid();
}

bool RedFactionWeaponGeomod::ResolveSpatialIdentity(
    const ARedFactionImportedLevelActor* LevelActor,
    const FVector& WorldPosition,
    FRedFactionGeomodImpactIdentity& OutIdentity)
{
    OutIdentity = FRedFactionGeomodImpactIdentity();
    if (!IsValid(LevelActor))
    {
        return false;
    }
    OutIdentity.bAuthoritative = LevelActor->ResolveGeomodSpatialContext(
        WorldPosition,
        OutIdentity.SourceRoomId,
        OutIdentity.SourceRoomIndex);
    return OutIdentity.IsValid();
}

bool RedFactionWeaponGeomod::ShouldRouteAuthoritativeImpact(
    const ERedFactionWeaponGeomodMode Mode,
    const float Damage)
{
    return Mode != ERedFactionWeaponGeomodMode::None ||
        (FMath::IsFinite(Damage) && Damage > 0.0f);
}

namespace
{
    // Each try costs a frame or more, so not many.
    constexpr int32 MaximumNudgedCuts = 2;

    // Only a cut that failed on its geometry; not one that was not allowed.
    bool IsCutWorthNudging(const EUnrealGeoCutFailureStage Stage)
    {
        switch (Stage)
        {
        case EUnrealGeoCutFailureStage::CutterConstruction:
        case EUnrealGeoCutFailureStage::SectionSubtraction:
        case EUnrealGeoCutFailureStage::Mode3Classification:
        case EUnrealGeoCutFailureStage::InteriorConstruction:
        case EUnrealGeoCutFailureStage::TopologyBuild:
        case EUnrealGeoCutFailureStage::GeneratedSeamValidation:
        case EUnrealGeoCutFailureStage::RetainedBoundaryValidation:
        case EUnrealGeoCutFailureStage::TopologyDeltaValidation:
            return true;
        default:
            return false;
        }
    }

    // Uneven steps, so that no attempt lines up with the level's grid.
    FVector NudgeForCut(const int32 Attempt)
    {
        const double Side = Attempt % 2 ? 1.0 : -1.0;
        return FVector(3.137, -2.713, 1.931) * Side * ((Attempt + 1) / 2);
    }
}

ERedFactionWeaponGeomodApplyResult RedFactionWeaponGeomod::ApplyImpact(
    ARedFactionImportedLevelActor* LevelActor,
    const ERedFactionWeaponGeomodMode Mode,
    const float GeomodRadius,
    const float TunnelStepDistance,
    const int32 TunnelMaxSteps,
    const float ImpulseStrength,
    const FVector& WorldOrigin,
    const FVector& WorldDirection,
    FString& OutError,
    const FRedFactionGeomodImpactIdentity* ImpactIdentity,
    ARedFactionBrowserCharacter* GeomodOwner)
{
    OutError.Reset();
    if (Mode == ERedFactionWeaponGeomodMode::None)
    {
        return ERedFactionWeaponGeomodApplyResult::NotRequested;
    }
    if (!IsValid(LevelActor))
    {
        OutError = TEXT("Weapon GeoMod requires a valid imported level actor.");
        return ERedFactionWeaponGeomodApplyResult::Rejected;
    }
    if (!FMath::IsFinite(GeomodRadius) ||
        GeomodRadius < RetailMinimumGeomodRadiusCentimeters)
    {
        OutError = TEXT("Weapon GeoMod radius is below RF's one-unit admission floor.");
        return ERedFactionWeaponGeomodApplyResult::Rejected;
    }
    if (!ImpactIdentity || !ImpactIdentity->IsValid())
    {
        OutError = FString::Printf(TEXT("Weapon GeoMod requires an authoritative pre-mutation impact room at %s."), *WorldOrigin.ToCompactString());
        return ERedFactionWeaponGeomodApplyResult::Rejected;
    }

    FUnrealGeoApplyOutcome ApplyOutcome;
    switch (Mode)
    {
    case ERedFactionWeaponGeomodMode::HoleyCavity:
        // RF's ordinary weapon callers submit cutter zero with random
        // orientation. ApplyGeomodSphereDamage is the exact Holey01 volume;
        // despite its legacy name, it does not substitute a sphere.
        ApplyOutcome = LevelActor->ApplyGeomodSphereDamageDetailed(
            WorldOrigin,
            GeomodRadius,
            ImpulseStrength,
            ImpactIdentity->SourceRoomId,
            OutError);
        // Now and then the cutter meets a wall edge so exactly that no clean cut
        // exists, and the blast would leave no hole at all. A few centimetres
        // to the side the same cut works. The original's own rules stay as is.
        for (int32 Attempt = 1; Attempt <= MaximumNudgedCuts && !ApplyOutcome.bRetailAdmissionSucceeded &&
             LevelActor->GetUnrealGeoDestructionPipeline() == EUnrealGeoDestructionPipeline::Unreal &&
             IsCutWorthNudging(LevelActor->GetLastUnrealGeoCutDiagnostic().FailureStage); ++Attempt)
        {
            ApplyOutcome = LevelActor->ApplyGeomodSphereDamageDetailed(
                WorldOrigin + NudgeForCut(Attempt), GeomodRadius, ImpulseStrength, ImpactIdentity->SourceRoomId, OutError);
        }
        break;

    case ERedFactionWeaponGeomodMode::DrillerTunnel:
        if (!IsValid(GeomodOwner) || !GeomodOwner->HasAuthority())
        {
            OutError = TEXT("Driller GeoMod requires its authoritative character owner.");
            return ERedFactionWeaponGeomodApplyResult::Rejected;
        }
        if (!GeomodOwner->CanSubmitDrillerGeomodContact())
        {
            return ERedFactionWeaponGeomodApplyResult::OwnerLimitSuppressed;
        }
        if (WorldDirection.IsNearlyZero() ||
            !FMath::IsFinite(TunnelStepDistance) ||
            TunnelStepDistance <= 0.0f ||
            TunnelMaxSteps <= 0)
        {
            OutError = TEXT("Driller GeoMod requires a valid direction and contact-step profile.");
            return ERedFactionWeaponGeomodApplyResult::Rejected;
        }
        ApplyOutcome = LevelActor->ApplyUnrealGeoTunnelDamageDetailed(
            WorldOrigin,
            WorldDirection.GetSafeNormal(),
            GeomodRadius,
            TunnelStepDistance,
            TunnelMaxSteps,
            ImpulseStrength,
            ImpactIdentity->SourceRoomId,
            OutError);
        if (ApplyOutcome.bRetailAdmissionSucceeded)
        {
            ensureAlwaysMsgf(
                GeomodOwner->RecordSuccessfulDrillerGeomodContact(),
                TEXT("The authoritative Drill owner changed between admission and counter commit."));
        }
        break;

    case ERedFactionWeaponGeomodMode::None:
    default:
        return ERedFactionWeaponGeomodApplyResult::NotRequested;
    }

    if (ApplyOutcome.bRetailAdmissionSucceeded)
    {
        return ERedFactionWeaponGeomodApplyResult::Applied;
    }
    if (ApplyOutcome.Disposition ==
        EUnrealGeoApplyDisposition::DuplicateSuppressed)
    {
        return ERedFactionWeaponGeomodApplyResult::DuplicateSuppressed;
    }
    return ERedFactionWeaponGeomodApplyResult::Rejected;
}

const TCHAR* RedFactionWeaponGeomod::DescribeMode(
    const ERedFactionWeaponGeomodMode Mode)
{
    switch (Mode)
    {
    case ERedFactionWeaponGeomodMode::HoleyCavity:
        return TEXT("holey_cavity");
    case ERedFactionWeaponGeomodMode::DrillerTunnel:
        return TEXT("driller_tunnel");
    case ERedFactionWeaponGeomodMode::None:
    default:
        return TEXT("none");
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponGeomodRoutingTest,
    "UnrealRed.Weapon.GeomodRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponGeomodRoutingTest::RunTest(const FString& Parameters)
{
    FString Error;
    TestTrue(
        TEXT("An AI impact with an authored cutter routes independently of actor damage"),
        RedFactionWeaponGeomod::ShouldRouteAuthoritativeImpact(
            ERedFactionWeaponGeomodMode::HoleyCavity,
            0.0f));
    TestTrue(
        TEXT("An ordinary damaging AI impact still routes"),
        RedFactionWeaponGeomod::ShouldRouteAuthoritativeImpact(
            ERedFactionWeaponGeomodMode::None,
            10.0f));
    TestFalse(
        TEXT("A zero-damage non-GeoMod AI impact has no gameplay route"),
        RedFactionWeaponGeomod::ShouldRouteAuthoritativeImpact(
            ERedFactionWeaponGeomodMode::None,
            0.0f));
    TestEqual(
        TEXT("A non-GeoMod weapon does not require a level actor"),
        RedFactionWeaponGeomod::ApplyImpact(
            nullptr,
            ERedFactionWeaponGeomodMode::None,
            0.0f,
            0.0f,
            0,
            0.0f,
            FVector::ZeroVector,
            FVector::ZeroVector,
            Error),
        ERedFactionWeaponGeomodApplyResult::NotRequested);
    TestTrue(TEXT("A non-GeoMod weapon leaves no rejection text"), Error.IsEmpty());
    TestEqual(
        TEXT("An authored cavity request cannot silently run without terrain"),
        RedFactionWeaponGeomod::ApplyImpact(
            nullptr,
            ERedFactionWeaponGeomodMode::HoleyCavity,
            500.0f,
            0.0f,
            0,
            1000.0f,
            FVector::ZeroVector,
            FVector::ForwardVector,
            Error),
        ERedFactionWeaponGeomodApplyResult::Rejected);
    return TestFalse(TEXT("A rejected cavity request explains the failure"), Error.IsEmpty());
}
#endif
