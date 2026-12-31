#include "RedFactionBrowserCharacter.h"

#include "AIController.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionNativeDeadline.h"
#include "RedFactionRoomVisibilitySubsystem.h"
#include "RedFactionNativeEvasion.h"
#include "RedFactionNativeGeometryScene.h"
#include "RedFactionCorpseActor.h"
#include "EngineUtils.h"
#include "RedFactionNativeRandomSubsystem.h"
#include "RedFactionNativeMissionImportLease.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionOriginalAIRoute.h"
#include "RedFactionOriginalAIGoto.h"
#include "RedFactionNativeDirectedRoute.h"
#include "RedFactionOriginalAITargetScan.h"
#include "RedFactionOriginalFacing.h"
#include "RedFactionOriginalFacingPhase.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionOriginalMovementRuntime.h"
#include "RedFactionOriginalSpeechRuntime.h"
#include "RedFactionSelectedWeaponDropRuntime.h"

namespace RedFactionCharacterPanicPrivate
{
    bool IsFinite(const FVector& Value)
    {
        return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
    }

    FVector3f ToRaw(const FTransform& LevelFrame, const FVector& World)
    {
        const FVector Local = LevelFrame.InverseTransformPosition(World) / 100.0;
        return FVector3f(static_cast<float>(Local.X), static_cast<float>(Local.Z),
            static_cast<float>(-Local.Y));
    }

    FVector ToWorld(const FTransform& LevelFrame, const FVector3f& Raw)
    {
        return LevelFrame.TransformPosition(FVector(Raw.X, -Raw.Z, Raw.Y) * 100.0);
    }

    bool IsOrdinaryMovementMode(const int32 Mode)
    {
        // 40F320/40ECE0 use the CURRENT descriptor through437F60/437FD0.
        // This is neither the authored default name nor a humanoid test.
        switch (Mode)
        {
            case 12: case 15: case 13: case 11: case 9: case 4: case 7:
                return false;
            default:
                return Mode >= 0 && Mode < FRedFactionOriginalMovementModes::Count;
        }
    }
}

bool ARedFactionBrowserCharacter::GetDecodedOriginalAIInitializationDimensions(
    float& OutRadiusRF, float& OutHeightRF) const
{
    if (bRuntimeMemoryReleased || !bCharacterVisualLoaded || CharacterMetadata.NativeEntityModelKind != 2 ||
        !LoadedVisualMeshAsset.IsValid() || LoadedVisualMeshAsset->Submeshes.IsEmpty() ||
        !FMath::IsFinite(CharacterMetadata.NativeMovementRadiusRF)) return false;
    // Tag2's reference mesh is overwritten by each source MSUB. The LAST
    // MSUB owns the bounds read by564EC0; render sections, pose and scale do not.
    const auto& Source = LoadedVisualMeshAsset->Submeshes.Last();
    if (!Source.bHasNativeBounds ||
        !RedFactionCharacterPanicPrivate::IsFinite(Source.NativeBoundsMinRF) ||
        !RedFactionCharacterPanicPrivate::IsFinite(Source.NativeBoundsMaxRF)) return false;
    const FVector3f Minimum(Source.NativeBoundsMinRF);
    const FVector3f Maximum(Source.NativeBoundsMaxRF);
    if (!FMath::IsFinite(Minimum.X) || !FMath::IsFinite(Minimum.Y) || !FMath::IsFinite(Minimum.Z) ||
        !FMath::IsFinite(Maximum.X) || !FMath::IsFinite(Maximum.Y) || !FMath::IsFinite(Maximum.Z) ||
        Minimum.X > Maximum.X || Minimum.Y > Maximum.Y || Minimum.Z > Maximum.Z) return false;
    const float WidthX = static_cast<float>(static_cast<double>(Maximum.X) - Minimum.X);
    const float WidthZ = static_cast<float>(static_cast<double>(Maximum.Z) - Minimum.Z);
    const float Height = static_cast<float>(static_cast<double>(Maximum.Y) - Minimum.Y);
    const float Radius = CharacterMetadata.NativeMovementRadiusRF != 0.0f
        ? CharacterMetadata.NativeMovementRadiusRF
        : FMath::Max(WidthX, WidthZ) * 0.5f;
    if (!FMath::IsFinite(Radius) || !FMath::IsFinite(Height) || Radius < 0.0f || Height < 0.0f) return false;
    OutRadiusRF = Radius;
    OutHeightRF = Height;
    return true;
}

bool ARedFactionBrowserCharacter::GetDecodedOriginalAICommonModelRadius(float& OutRadiusRF) const
{
    if (bRuntimeMemoryReleased || !bCharacterVisualLoaded || CharacterMetadata.NativeEntityModelKind != 2 ||
        !LoadedVisualMeshAsset.IsValid() || LoadedVisualMeshAsset->Submeshes.IsEmpty()) return false;
    const auto& Source = LoadedVisualMeshAsset->Submeshes.Last();
    if (!Source.bHasNativeBounds ||
        !RedFactionCharacterPanicPrivate::IsFinite(Source.NativeBoundsOriginRF) ||
        !FMath::IsFinite(Source.NativeBoundsRadiusRF) || Source.NativeBoundsRadiusRF < 0.0f) return false;
    const FVector3f Center(Source.NativeBoundsOriginRF);
    if (!FMath::IsFinite(Center.X) || !FMath::IsFinite(Center.Y) || !FMath::IsFinite(Center.Z)) return false;
    //40CFA0 stores the squared sum,40D010 stores sqrt, then4BC133 stores
    // the sum with the source radius. Preserve all three binary32 stores.
    const float SquaredLength = static_cast<float>(
        static_cast<double>(Center.X) * Center.X +
        static_cast<double>(Center.Y) * Center.Y +
        static_cast<double>(Center.Z) * Center.Z);
    const float Length = FMath::Sqrt(SquaredLength);
    const float Radius = static_cast<float>(static_cast<double>(Length) + Source.NativeBoundsRadiusRF);
    if (!FMath::IsFinite(Radius) || Radius < 0.0f) return false;
    // Zero is a valid native common radius; there is no capsule/1m fallback.
    OutRadiusRF = Radius;
    return true;
}

// Successful constructor operands survive a host resource retry. They are
// single-assignment receipts for this unpublished body/source birth, never
// new random draws requested by a later Goto or policy toggle.
struct ARedFactionBrowserCharacter::FOriginalAIConstructorOperands
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TSharedPtr<const FOriginalAIImportedBirthContext> ImportedBirth;
    TSharedPtr<FRedFactionVirtualFileSourceIdentity> VisualSource;
    uint64 Life = 0, SelectedLife = 0, Publication = 0, ConstructorModeValuesRevision = 0;
    int64 SourceUid = 0, Generation = INDEX_NONE;
    bool bNowKnown = false, bRandomKnown = false;
    bool bInitializationInProgress = false;
    int32 NativeNow = 0;
    uint32 Random15 = 0;
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> BodyRegistry;
    uint64 CommonIdentity = 0;
    bool bBodyConstructorClaimed = false, bCaptureBodyTimer = false, bBodyDelayKnown = false;
    int32 BodyDelayMilliseconds = 0;
    bool PureBodyTagsCurrent(const ARedFactionBrowserCharacter& Body) const
    {
        return Body.PendingOriginalAIConstructorOperands.Get() == this && !Body.OriginalAIPanicState &&
            Body.OriginalAIPanicLifeSerial == Life && Body.NativeSelectedWeaponLifeSerial == SelectedLife &&
            Body.PreviewEnemySourceEntityUid == SourceUid && Body.ImportedOriginalAIBirth.Get() == ImportedBirth.Get() &&
            Body.LoadedVisualMeshSourceIdentity.Get() == VisualSource.Get() &&
            !Body.bRuntimeMemoryReleased && !Body.IsActorBeingDestroyed();
    }
    bool LocalCurrent(const ARedFactionBrowserCharacter& Body) const
    {
        // Query virtual World endpoints before the final pure receipt checks.
        const auto* BodyWorld = Body.GetWorld();
        const auto* LevelWorld = Level.IsValid() ? Level->GetWorld() : nullptr;
        return World.IsValid() && !World->bIsTearingDown && BodyWorld == World.Get() && LevelWorld == World.Get() &&
            Body.PendingOriginalAIConstructorOperands.Get() == this && !Body.OriginalAIPanicState &&
            Body.OriginalAIPanicLifeSerial == Life && Body.NativeSelectedWeaponLifeSerial == SelectedLife &&
            Body.PreviewEnemySourceEntityUid == SourceUid && Body.ImportedOriginalAIBirth.Get() == ImportedBirth.Get() &&
            Body.LoadedVisualMeshSourceIdentity.Get() == VisualSource.Get() && Level.IsValid() &&
            Body.GetDecodedBurnLevelActor() == Level.Get() && Level->GetImportedLevelGeneration() == Generation &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            !Body.bRuntimeMemoryReleased && !Body.IsActorBeingDestroyed() &&
            (!bBodyConstructorClaimed || (Body.NativeOriginalIdleVariationRegistry == BodyRegistry &&
                Body.NativeOriginalIdleVariationBodyIdentity == CommonIdentity));
    }
};

// The graph, deadline and identity outlive individual ignition calls. UE component
// transforms supply common/reference positions and execute movement requests;
// this is an explicit host pose/motion adapter, not an RF physics-body replica.
struct ARedFactionBrowserCharacter::FOriginalAIPanicState final : IRedFactionOriginalAIRouteBackend
{
    TWeakObjectPtr<ARedFactionBrowserCharacter> Owner;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    // Birth ownership is independent of optional navigation binding. Retiring
    // a route cannot let an old AI value owner rebind into another world/level.
    TWeakObjectPtr<UWorld> BirthWorld;
    TWeakObjectPtr<ARedFactionImportedLevelActor> BirthLevel;
    int64 BirthGeneration = INDEX_NONE;
    uint64 BirthPublication = 0;
    FRedFactionOriginalAIRoute Route;
    TOptional<int32> CoverState24C;
    bool bEvasionBusy = false;
    FString EvasionDiagnostic;
    // Host continuation metadata for one native410ED0 call. The native route,
    // destination and canonical mode values remain on this sole value owner.
    struct FGotoRequest
    {
        FOriginalAICanonicalWriteLease Lease;
        FVector3f Destination;
        uint8 Boolean0, Boolean1, Integer0, Integer1;
        FRedFactionOriginalAIGotoResult Result;
        FRedFactionNativeDirectedRouteBuildTicket BuildTicket;
        FRedFactionOriginalAIRouteResetReceipt ResetReceipt;
        uint8 Step = 0;
        bool bBusy = false, bRevoked = false;
        bool bAdmissionWriterStarted = false, bAdmissionWriterComplete = false;
        bool bAdmissionUsesSecondary = false;
        bool bFinalModeStarted = false, bFinalModeComplete = false;
        bool bFinalSecondaryStarted = false, bFinalSecondaryComplete = false;
        bool bResetStarted = false, bResetComplete = false;
        bool bMovementAttempted = false;
        bool bEntryComplete = false;
        bool bBuildTailComplete = false;
        bool bMovementComplete = false;
        FGotoRequest(ARedFactionBrowserCharacter& Body, const FVector3f& Raw,
            uint8 B0, uint8 B1, uint8 I0, uint8 I1)
            : Lease(Body), Destination(Raw), Boolean0(B0), Boolean1(B1), Integer0(I0), Integer1(I1)
        { Result.bHandled = true; Result.bRequestRetained = true;
          Result.CommittedEffects = RedFactionGotoEventContextCleared | RedFactionGotoEventTargetClearAttempted; }
    };
    TSharedPtr<FGotoRequest> GotoRequest;
    bool bBuildingGotoEntry = false;
    FRedFactionNativeDirectedRouteResult LastDirectedBuild;
    bool bLastDirectedHostMotionRequested = false;
    FVector3f GotoDestination = FVector3f::ZeroVector; // Entity+6EC, not a second route.
    bool bGotoDestinationKnown = false;
    FRedFactionOriginalAIRouteResetReceipt LastArrivalReset;
    struct FGotoArrival
    {
        FOriginalAICanonicalWriteLease Lease;
        uint8 CommonStep = 0, Step = 0;
        bool bBusy = false, bTerminalCommon = false, bResetStarted = false, bRevoked = false;
        FRedFactionOriginalAIGotoResult TerminalResult;
        bool bSecondaryStarted = false, bSecondaryComplete = false;
        bool bSavedCaptured = false, bModeStarted = false, bModeComplete = false;
        bool bSavedSecondaryStarted = false, bSavedSecondaryComplete = false;
        bool bAmbientChoiceAttempted = false, bAmbientChoiceKnown = false;
        float AmbientChoice = 0.0f;
        int32 RestoredMode = INDEX_NONE, RestoredSecondary = 0;
        FRedFactionOriginalAISavedState Saved;
        FRedFactionOriginalAIRouteResetReceipt Reset;
        uint32 CommittedEffects = 0;
        explicit FGotoArrival(ARedFactionBrowserCharacter& Body) : Lease(Body) {}
    };
    TSharedPtr<FGotoArrival> GotoArrival;
    struct FGotoDriver
    {
        FOriginalAICanonicalWriteLease Lease;
        uint8 Step = 0;
        bool bBusy = false, bShouldSeek = false, bRevoked = false;
        bool bModeStarted = false, bModeComplete = false;
        bool bRetrySecondaryStarted = false, bRetrySecondaryComplete = false;
        bool bRetryDeadlineArmed = false, bRetryResetStarted = false;
        bool bRouteBuildKnown = false, bRouteBuildAccepted = false;
        //One retained404740 operation on this canonical driver. These are
        //receipts/frontiers, not a second target or entity-list owner.
        FRedFactionOriginalAITargetScanCoordinator TargetScan;
        FRedFactionNativeEntityRosterLease TargetRoster;
        TWeakObjectPtr<URedFactionBurnWorldSubsystem> TargetRegistry;
        TWeakObjectPtr<URedFactionInstallSubsystem> TargetInstall;
        TSharedPtr<const FRedFactionNativeMissionImportLease> TargetImport;
        uint64 TargetOwner = 0, TargetPlayerKey = 0, TargetRegistryIdentity = 0;
        bool bTargetPlayerCaptured = false;
        uint32 ExpectedTargetRevision = 0;
        uint64 ExpectedObservationRevision = 0, ExpectedTargetKey = 0;
        TArray<FOriginalAITargetAdmissionEntry> ExpectedHistory;
        bool bTargetOwnerCaptured = false, bSeekKnown = false, bTargetScanStarted = false;
        bool bTargetPermanentGap = false;
        bool bTargetTemporaryPending = false;
        bool bRangePredicateKnown = false, bRangeSelectedPresent = false;
        bool bRangeSecondaryKnown = false, bRangePrimaryKnown = false;
        float RangeSecondary = 0.0f, RangePrimary = 0.0f;
        FString TargetDiagnostic;
        struct FTargetWrite
        {
            uint8 Step = 0;
            uint64 RequestedKey = 0, ResolvedKey = 0;
            TWeakObjectPtr<ARedFactionBrowserCharacter> ResolvedActor;
            bool bStarted = false, bComplete = false, bRejected = false;
        } TargetWrite;
        TWeakObjectPtr<APawn> Player;
        FRedFactionNativeDirectedRouteBuildTicket BuildTicket;
        FRedFactionOriginalAIRouteResetReceipt RetryReset;
        FString Diagnostic;
        TArray<FString> DiagnosticEntries;
        uint32 CommittedEffects = 0;
        explicit FGotoDriver(ARedFactionBrowserCharacter& Body) : Lease(Body) {}
    };
    TSharedPtr<FGotoDriver> GotoDriver;
    struct FTargetScanBackend;
    bool bBuildingMode2Retry = false;
    FString GotoLastDiagnostic;
    struct FDirectedRetry
    {
        FOriginalAICanonicalWriteLease Lease;
        uint64 RouteEpoch = 0;
        bool bBusy = false, bSecondaryStarted = false, bSecondaryComplete = false, bDeadlineComplete = false;
        explicit FDirectedRetry(ARedFactionBrowserCharacter& Body) : Lease(Body) {}
    };
    TSharedPtr<FDirectedRetry> DirectedRetry;
    TSharedPtr<FOriginalAICanonicalWriteLease> DirectedUpdateLease;

    uint64 LifeToken = 0;
    uint64 DirectiveRevision = 0;
    uint64 PublicationEpoch = 0;
    int64 Generation = INDEX_NONE;
    int64 SourceUid = 0;
    int32 Deadline = -1; // 412A80; Remaining(-1) is the full period, not zero.
    int32 PickupRecoveryDeadline = -1; // AI+23C / Entity+4DC;4033C0Arm0,473800rearms0.
    int32 AlarmDeadline = -1; // AI+230 / Entity+4D0;4034C7Arm0, distinct alarm owner.
    bool bAlarmDeadlineKnown = false;
    uint64 AlarmDeadlineRevision = 0; // Host callback fence, not another timer.
    int32 Mode10ProbeDeadline = -1; // AI+2DC;40366FArm0,406130 checks/rearms500ms.
    //40BA80 writes these independent native target operands in order. The
    //Character's full COMMON target key remains the sole mutable target ID.
    float TargetAcquisitionSeconds298 = 0.0f;
    FVector3f TargetPoint2C4 = FVector3f::ZeroVector;
    uint8 Probe668 = 0, Probe669 = 0;
    bool bProbesReady = true;
    int32 TargetPointDeadline2D0 = -1, TargetAcquisitionDeadline294 = -1;
    bool bTargetAcquisitionSecondsKnown = false, bTargetPointKnown = false;
    bool bTargetPointDeadlineKnown = false, bTargetAcquisitionDeadlineKnown = false;
    int32 AcquisitionOverrideSpeechDeadline4A4 = -1;
    bool bAcquisitionOverrideSpeechDeadlineKnown = false;
    int32 Mode2HummingDeadline4D8 = -1; //412A80 ctor-1,4033C0 rand%30000+60000 Arm.
    int32 Mode2RestoreDeadline4DC = -1; //AI+4DC, NOT Entity+4DC/PickupRecovery23C.
    int32 Mode2HolsterDeadline4E0 = -1; //412A80 ctor-1;4033C0 leaves unchanged.
    int32 Mode2LookDeadline4E8 = -1; //412A80 ctor-1;4033C0 Reset.
    FVector3f Mode2LookPoint4EC = FVector3f::ZeroVector;
    FRedFactionSpeechCadenceState SpeechCadence; //4033C0 AI+4E4, distinct from panic expiry.
    float Lateral = 0.0f;
    //4033C0 initializes these once for this native AI value owner. A visual
    // reload may change common+78, but does not rewrite AI+520/+524.
    float MovementRadiusRF = 0.0f;
    float MovementHeightRF = 0.0f;
    FRedFactionOriginalMovementModeSnapshot MovementSnapshot;
    FRedFactionOriginalMovementSpeedOutputs MovementSpeed;
    FString MovementClassName;
    FString MovementError;
    int32 CurrentMovementMode = INDEX_NONE;
    //4033C0 block+4BC (Entity+75C) starts at-1. Carry interactions are not
    // represented yet; keep the retained handle semantics in4344D0 distinct
    // from whether a corpse currently resolves.
    int64 CarriedBodyHandle = -1;
    bool bMovementReady = false;
    bool bReportedMovementUnavailable = false;
    bool bBound = false;
    bool bRetired = false;
    bool bReportedIncomplete = false;
    bool bReportedSpeechUnavailable = false;
    ERedFactionOriginalAIRouteResult LastRouteResult = ERedFactionOriginalAIRouteResult::NoRoute;

    // The logical writer already ran. Adopt only its exact local revision
    // increment even if a source provider became unavailable afterward.
    static bool AcceptModePrefix(ARedFactionBrowserCharacter& Body, FOriginalAICanonicalWriteLease& Lease)
    {
        auto Expected = Lease; ++Expected.Directive;
        if (++Expected.ValuesRevision == 0) ++Expected.ValuesRevision;
        if (!Expected.LocalCurrent(Body) || Body.OriginalAIPanicState.Get() != Expected.PanicOwner.Get() ||
            Body.OriginalAIPanicLifeSerial != Expected.Life || Body.NativeSelectedWeaponLifeSerial != Expected.SelectedLife ||
            Body.PreviewEnemySourceEntityUid != Expected.SourceUid || Body.PreviewEnemyOriginalDirectiveRevision != Expected.Directive ||
            Body.PreviewEnemyOriginalModeValuesRevision != Expected.ValuesRevision) return false;
        Lease = Expected; return true;
    }
    static bool AcceptSecondaryPrefix(ARedFactionBrowserCharacter& Body, FOriginalAICanonicalWriteLease& Lease)
    {
        auto Expected = Lease; if (++Expected.ValuesRevision == 0) ++Expected.ValuesRevision;
        if (!Expected.LocalCurrent(Body) || Body.OriginalAIPanicState.Get() != Expected.PanicOwner.Get() ||
            Body.OriginalAIPanicLifeSerial != Expected.Life || Body.NativeSelectedWeaponLifeSerial != Expected.SelectedLife ||
            Body.PreviewEnemySourceEntityUid != Expected.SourceUid || Body.PreviewEnemyOriginalDirectiveRevision != Expected.Directive ||
            Body.PreviewEnemyOriginalModeValuesRevision != Expected.ValuesRevision) return false;
        Lease = Expected; return true;
    }

    bool ReadSelectedWeaponPredicate(bool& OutPresent, FString& OutError) const
    {
        if (!IsCurrent(false)) return false;
        const auto* Body = Owner.Get();
        int32 Selected = INDEX_NONE;
        //40B6D0 tests literal retained IDs. An unowned/empty-ammo selected
        // weapon still wins before the other slot or the class/child reads.
        if (!Body->CaptureDecodedOriginalAISelectedWeapon(false, Selected, OutError)) return false;
        if (Selected != INDEX_NONE) { OutPresent = true; return true; }
        if (!Body->CaptureDecodedOriginalAISelectedWeapon(true, Selected, OutError)) return false;
        if (Selected != INDEX_NONE) { OutPresent = true; return true; }
        if (!Body->CharacterMetadata.bHasNativeMaximumVelocity ||
            !FMath::IsFinite(Body->CharacterMetadata.NativeMaximumVelocityRF) ||
            Body->CharacterMetadata.bNanoShieldEntityClass)
        {
            OutError = TEXT("The current native class MaxVel owner is unavailable.");
            return false;
        }
        if (Body->CharacterMetadata.NativeMaximumVelocityRF == 0.0f)
        {
            //40D380/435170/40B6D0 repeat first-child resolution twice. The
            // imported interface associations are not yet represented; neither
            // a missing provider nor an empty host attachment list proves false.
            OutError = TEXT("Native zero-MaxVel selected-weapon child associations are unavailable.");
            return false;
        }
        OutPresent = false;
        OutError.Reset();
        return true;
    }

    bool ReadSpeedInputs(FRedFactionOriginalMovementSpeedInputs& Out)
    {
        const auto* Body = Owner.Get();
        if (!Body || !Body->CharacterMetadata.bHasNativeMaximumVelocity ||
            !Body->CharacterMetadata.bHasNativeAcceleration)
        {
            MovementError = TEXT("Native entity movement requires authored $Max Vel and $Acceleration.");
            return false;
        }
        //42CB80 mutates the shared class speed/mode for the nano-shield
        // alternate owner. Its dynamic class record has not been reconstructed.
        if (Body->CharacterMetadata.bNanoShieldEntityClass ||
            Body->CharacterMetadata.bNativeAIFighterClass)
        {
            MovementError = TEXT("Native alternate-class or fighter physics ownership is unavailable.");
            return false;
        }
        const UGameInstance* Instance = Body->GetGameInstance();
        if (!Body->GetWorld() || (Instance && Instance->GetLocalPlayers().Num() > 1))
        {
            MovementError = TEXT("Native movement mode is unavailable for this host session.");
            return false;
        }
        const auto* Game = Body->GetWorld()->GetGameState<ARedFactionMultiplayerGameState>();
        if (Game && Game->IsLocalMultiplayerSession()) Out.MultiplayerMode = 1;
        else if (Body->GetNetMode() == NM_Standalone) Out.MultiplayerMode = 0;
        else
        {
            MovementError = TEXT("Native movement mode is unavailable for this host network owner.");
            return false;
        }
        Out.MaxVel = Body->CharacterMetadata.NativeMaximumVelocityRF;
        Out.SlowFactor = Body->CharacterMetadata.NativeSlowFactor;
        Out.FastFactor = Body->CharacterMetadata.NativeFastFactor;
        Out.AccelerationRF = Body->CharacterMetadata.NativeAccelerationRF;
        Out.bFighter = Body->CharacterMetadata.bNativeAIFighterClass;
        Out.RequestedMode = 1;
        Out.CarriedHandle = CarriedBodyHandle;
        return true;
    }

    bool InitializeMovement()
    {
        auto* Body = Owner.Get();
        if (!Body || !Body->CaptureDecodedOriginalMovementModes(MovementSnapshot, MovementError)) return false;
        FRedFactionOriginalMovementSpeedInputs Inputs;
        if (!ReadSpeedInputs(Inputs)) return false;
        //42CB80 initializes the current descriptor and requests speedmode1.
        CurrentMovementMode = MovementSnapshot.Modes.ResolveName(Body->CharacterMetadata.NativeMoveModeName);
        MovementSpeed = FRedFactionOriginalMovementRuntime::ComputeSpeed(Inputs);
        MovementClassName = Body->CharacterMetadata.NativeEntityClassName;
        bMovementReady = true;
        return true;
    }

    bool ApplyPanicMovementReset()
    {
        if (!IsCurrent(false) || !bMovementReady) return false;
        FRandomLease Receipt;
        if (!CaptureRandomLease(Receipt, false)) return false;
        auto* Body = Owner.Get();
        const TWeakObjectPtr<UCharacterMovementComponent> HeldMovement = Body->GetCharacterMovement();
        auto* Movement = HeldMovement.Get();
        if (Body->CharacterMetadata.bNativeWalkClass && (!Movement || Movement->IsCrouching()))
        {
            //4361B0 requires its native stand-clearance/physics transaction.
            // An unavailable provider is not a proved clearance rejection.
            MovementError = TEXT("Native crouch-clearance ownership is unavailable.");
            return false;
        }
        FRedFactionOriginalMovementSpeedInputs Inputs;
        if (!ReadSpeedInputs(Inputs) || !IsRandomLeaseCurrent(Receipt, false) ||
            Body->GetCharacterMovement() != Movement) return false;
        MovementSpeed = FRedFactionOriginalMovementRuntime::ComputeSpeed(Inputs);
        if (!Body->CharacterMetadata.bNativeWalkClass) return true; // speed only
        CurrentMovementMode = MovementSnapshot.Modes.ResolveName(Body->CharacterMetadata.NativeMoveModeName);
        const auto* SourceLevel = Body->GetDecodedBurnLevelActor();
        if (!IsValid(SourceLevel) || !IsRandomLeaseCurrent(Receipt, false) ||
            !HeldMovement.IsValid() || Body->GetCharacterMovement() != Movement) return false;
        const FTransform Frame = SourceLevel->GetActorTransform();
        const FVector Scale = Frame.GetScale3D();
        if (Frame.ContainsNaN() || Scale.X <= 0.0 ||
            !FMath::IsNearlyEqual(Scale.X, Scale.Y) || !FMath::IsNearlyEqual(Scale.X, Scale.Z) ||
            !RedFactionCharacterPanicPrivate::IsFinite(Movement->Velocity))
        {
            MovementError = TEXT("Native vertical velocity is unavailable from this host frame.");
            return false; // retain the already committed speed/descriptor writes
        }
        FVector LocalVelocity = Frame.InverseTransformVectorNoScale(Movement->Velocity);
        LocalVelocity.Z = 0.0; // raw RF Y, not world UE Z for rotated levels
        Movement->Velocity = Frame.TransformVectorNoScale(LocalVelocity);
        //13EC's region owner and85C's native physical reference matrix remain
        // unrepresented. This is a consumed prefix, not full4355A0 parity.
        return true;
    }

    bool GetHostMovementSpeed(float& OutCentimeters) const
    {
        const auto* Body = Owner.Get();
        const auto* SourceLevel = Level.Get();
        if (!bMovementReady || !Body || !SourceLevel || CurrentMovementMode < 0 ||
            CurrentMovementMode >= FRedFactionOriginalMovementModes::Count ||
            !FMath::IsFinite(MovementSpeed.SpeedRF) || MovementSpeed.SpeedRF < 0.0f) return false;
        const auto& Mode = MovementSnapshot.Modes.Entries[CurrentMovementMode];
        // The existing CharacterMovement adapter represents body-relative
        // horizontal run/fall controls. Missing/none, eye/parent, vehicle and
        // edited reference layouts must not silently become generic walking.
        if (!Mode.bDefined || (CurrentMovementMode != 1 && CurrentMovementMode != 3) ||
            Mode.MoveReferences[0] != 2 || Mode.MoveReferences[1] != 0 || Mode.MoveReferences[2] != 2 ||
            Mode.RotationReferences[0] != 1 || Mode.RotationReferences[1] != 3 || Mode.RotationReferences[2] != 0 ||
            !Body->GetCharacterMovement() || Body->GetCharacterMovement()->IsCrouching() ||
            !RedFactionCharacterPanicPrivate::IsFinite(Body->GetCharacterMovement()->Velocity)) return false;
        const FTransform Frame = SourceLevel->GetActorTransform();
        const FVector Scale = Frame.GetScale3D();
        if (Frame.ContainsNaN() || !RedFactionCharacterPanicPrivate::IsFinite(Scale) || Scale.X <= 0.0 ||
            !FMath::IsNearlyEqual(Scale.X, Scale.Y) || !FMath::IsNearlyEqual(Scale.X, Scale.Z)) return false;
        // CharacterMovement still uses world-Z gravity/walking. Yaw-only
        // imported frames are supported; tilted RF-up needs its own adapter.
        if (!Frame.TransformVectorNoScale(FVector(0,0,1)).Equals(FVector(0,0,1), 0.0001)) return false;
        OutCentimeters = static_cast<float>(static_cast<double>(MovementSpeed.SpeedRF) * 100.0 * Scale.X);
        return FMath::IsFinite(OutCentimeters);
    }

    bool IsCurrent(const bool bRequireBinding = true) const
    {
        const auto LocalCurrent = [this]()
        {
            const auto* Body = Owner.Get();
            const auto* World = BirthWorld.Get();
            const auto* SourceLevel = BirthLevel.Get();
            return IsValid(Body) && !Body->IsActorBeingDestroyed() && !Body->bRuntimeMemoryReleased &&
                !Body->bMultiplayerCorpsePresentation && Body->HasAuthority() &&
                Body->bPreviewEnemy && Body->bPreviewEnemyHasOriginalSourceEntity && !bRetired &&
                Body->OriginalAIPanicState.Get() == this && Body->OriginalAIPanicLifeSerial == LifeToken &&
                Body->PreviewEnemySourceEntityUid == SourceUid && IsValid(World) && !World->bIsTearingDown &&
                Body->GetWorld() == World && IsValid(SourceLevel) && SourceLevel->GetWorld() == World &&
                Body->GetDecodedBurnLevelActor() == SourceLevel && SourceLevel->IsImportedRuntimeGeometryPublished() &&
                SourceLevel->GetImportedLevelGeneration() == BirthGeneration &&
                SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == BirthPublication &&
                SourceLevel->ResolveRuntimeCharacterForImportedEntity(SourceUid) == Body;
        };
        if (!LocalCurrent()) return false;
        const auto* Body = Owner.Get();
        if ((Body->AIPipeline == ERedFactionAIPipeline::Original && !Body->IsDecodedOriginalDropBodySourceCurrent()) ||
            !LocalCurrent() || (bMovementReady && (!Body->IsDecodedOriginalMovementSourceCurrent(MovementSnapshot) ||
                !LocalCurrent() || Body->CharacterMetadata.NativeEntityClassName != MovementClassName))) return false;
        if (!bRequireBinding) return LocalCurrent();
        const auto* SourceLevel = Level.Get();
        return bBound && SourceLevel == BirthLevel.Get() && IsValid(SourceLevel) &&
            SourceLevel->GetImportedLevelGeneration() == Generation &&
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == PublicationEpoch && LocalCurrent();
    }

    bool Bind()
    {
        if (!IsCurrent(false)) return false;
        auto* Body = Owner.Get();
        auto* SourceLevel = Body->GetDecodedBurnLevelActor();
        if (!IsValid(SourceLevel) || !SourceLevel->IsImportedRuntimeGeometryPublished() ||
            SourceLevel->ResolveRuntimeCharacterForImportedEntity(SourceUid) != Body)
        {
            return false;
        }
        Level = SourceLevel;
        Generation = SourceLevel->GetImportedLevelGeneration();
        PublicationEpoch = SourceLevel->GetImportedRuntimeGeometryPublicationEpoch();
        FString Error;
        const auto NavigationScene = SourceLevel->GetOriginalAINavigationScene(Error);
        if (!NavigationScene || !Route.Initialize(NavigationScene, Lateral,
                INDEX_NONE, INDEX_NONE, Error))
        {
            return false;
        }
        bBound = true;
        return true;
    }

    void RetireBinding()
    {
        // A same-generation quarantine/republication cannot revive old graph
        // pointers, endpoint hints or an old body identity.
        bRetired = true;
        bBound = false;
        Route.Retire();
        Level.Reset();
    }

    bool Clock(int32& OutNow) const
    {
        const auto* Body = Owner.Get();
        const auto* WorldOwner = Body ? URedFactionBurnWorldSubsystem::Find(Body) : nullptr;
        return IsCurrent(false) && WorldOwner &&
            WorldOwner->GetNativeSimulationMilliseconds(OutNow) &&
            FRedFactionNativeDeadline::IsValidNow(OutNow);
    }

    virtual bool GetCurrentBody(FRedFactionOriginalAIRouteBody& OutBody) override
    {
        if (!IsCurrent(false) || (!bBound && !Route.HasSceneIndependentDirectedRoute())) return false;
        const auto* Body = Owner.Get();
        if (Body->bCombatDead || Body->bMissionInactive || Body->bPreviewWorldPaused ||
            Body->PreviewEnemyOriginalDirectiveRevision != DirectiveRevision)
        {
            return false;
        }
        FTransform ModelFrame;
        if (!Body->GetDecodedBurnModelWorldFrame(ModelFrame) ||
            !RedFactionCharacterPanicPrivate::IsFinite(ModelFrame.GetLocation())) return false;
        const auto* SourceLevel = bBound ? Level.Get() : BirthLevel.Get();
        OutBody.OwnerToken = LifeToken;
        OutBody.RawPosition = RedFactionCharacterPanicPrivate::ToRaw(
            SourceLevel->GetActorTransform(), ModelFrame.GetLocation());
        FVector ReferenceWorld;
        FString ReferenceError;
        if (!Body->CaptureDecodedEntitySpeechReferencePoint(ReferenceWorld, ReferenceError)) return false;
        //40ECE0 consumes the retained Entity+7D4 point, also used by speech.
        // The rendered body origin is not a substitute for this reference.
        OutBody.RawReferencePosition = RedFactionCharacterPanicPrivate::ToRaw(
            SourceLevel->GetActorTransform(), ReferenceWorld);
        OutBody.Radius = MovementRadiusRF;
        OutBody.Height = MovementHeightRF;
        OutBody.NativeArrivalDistance = 0.30000001192092896f;
        if (Body->CharacterMetadata.bNativeAIFighterClass) OutBody.NativeArrivalDistance = 2.0f;
        if (Body->CharacterMetadata.bNativeAIJeepClass || Body->CharacterMetadata.bNativeAIAPCClass)
            OutBody.NativeArrivalDistance = 3.0f;
        if (Body->CharacterMetadata.bNativeAILinkedEyeClass)
        {
            float CommonRadiusRF = 0.0f;
            if (!Body->GetDecodedOriginalAICommonModelRadius(CommonRadiusRF)) return false;
            OutBody.NativeArrivalDistance = CommonRadiusRF <= 2.5f ? 0.5f : 1.3f;
        }
        if (!bMovementReady || CurrentMovementMode < 0 ||
            CurrentMovementMode >= FRedFactionOriginalMovementModes::Count) return false;
        const auto& CurrentMode = MovementSnapshot.Modes.Entries[CurrentMovementMode];
        //445740 can return an undefined slot0 pointer. Its loaded byte does
        //not establish a usable index/reference payload for this host adapter.
        if (!CurrentMode.bDefined) return false;
        OutBody.bOrdinaryGrounded = RedFactionCharacterPanicPrivate::IsOrdinaryMovementMode(CurrentMode.NativeIndex);
        if (Body->AIPipeline == ERedFactionAIPipeline::Original &&
            (Body->PreviewEnemyOriginalNumericAIMode == 7 || Body->PreviewEnemyOriginalNumericAIMode == 12))
            OutBody.AvoidMode = Body->PreviewEnemyOriginalNumericAIMode;
        OutBody.bPanicMode = Body->AIPipeline == ERedFactionAIPipeline::Original &&
            Body->PreviewEnemyOriginalNumericAIMode == 17;
        const UGameInstance* GameInstance = Body->GetGameInstance();
        OutBody.bMultiplayerOrSplit = Body->GetNetMode() != NM_Standalone ||
            (GameInstance && GameInstance->GetLocalPlayers().Num() > 1);
        return true;
    }

    virtual bool SphereClearance(const FVector3f& NodeWorking, const FVector3f& BodyStart,
        const float Radius, const uint32 Flags, bool& OutClear) override
    {
        if (!IsCurrent() || Flags != 0x45u) return false;
        auto* SourceLevel = Level.Get();
        const FTransform Frame = SourceLevel->GetActorTransform();
        const bool bAvailable = SourceLevel->QueryImportedAISphereClearance(
            RedFactionCharacterPanicPrivate::ToWorld(Frame, NodeWorking),
            RedFactionCharacterPanicPrivate::ToWorld(Frame, BodyStart),
            Radius * 100.0f * static_cast<float>(Frame.GetScale3D().X), OutClear);
        return bAvailable && IsCurrent();
    }

    virtual bool ReadAvoidClock(int32& Now) override { return Clock(Now); }
    virtual bool ArmAvoidRetry() override
    {
        int32 Now = 0;
        if (!Clock(Now) || !IsCurrent()) return false;
        AlarmDeadline = FRedFactionNativeDeadline::Arm(Now,1000);
        bAlarmDeadlineKnown = true;
        ++AlarmDeadlineRevision;
        return true;
    }
    virtual bool ReadAvoidTarget(FVector3f& Point, float& Threshold) override
    {
        if (!ResolveTargetFacingPointRF(Point,false) || !IsCurrent()) return false;
        auto* Body = Owner.Get();
        const auto* Registry = URedFactionBurnWorldSubsystem::Find(Body);
        ARedFactionBrowserCharacter* Target = nullptr;
        int32 Type = INDEX_NONE;
        if (!Registry || !Registry->ResolveCommonBodyIdentity(Body->PreviewEnemyOriginalTargetCommonIdentity,
            Target,Type) || !Target || !IsCurrent()) return false;
        Threshold = Type == 0 ? 4.0f : 0.0f;
        return true;
    }

    bool ResolveTargetFacingPointRF(FVector3f& OutPoint, const bool bEntityReference) const
    {
        const auto* Body = Owner.Get();
        if (!IsValid(Body)) return false;
        //Pin the retained identifier and weak/body revision BEFORE any source
        //provider. A fresh identity capture could redirect a retired target.
        const uint64 TargetRevision = Body->PreviewEnemyCombatTargetRevision;
        const uint64 TargetIdentity = Body->PreviewEnemyOriginalTargetCommonIdentity;
        const auto TargetPawn = Body->PreviewEnemyCombatTargetPawn;
        const TWeakObjectPtr<ARedFactionBrowserCharacter> PinnedTarget = Cast<ARedFactionBrowserCharacter>(TargetPawn.Get());
        const uint64 TargetLife = PinnedTarget.IsValid() ? PinnedTarget->NativeSelectedWeaponLifeSerial : 0;
        const FOriginalAICanonicalWriteLease Lease(*Body);
        const TWeakObjectPtr<URedFactionBurnWorldSubsystem> Common = URedFactionBurnWorldSubsystem::Find(Body);
        const auto Current = [&]()
        {
            return Lease.Current(*Body) && IsCurrent() &&
                Body->PreviewEnemyOriginalDirectiveRevision == DirectiveRevision &&
                Body->PreviewEnemyCombatTargetRevision == TargetRevision &&
                Body->PreviewEnemyOriginalTargetCommonIdentity == TargetIdentity &&
                Body->PreviewEnemyCombatTargetPawn == TargetPawn && PinnedTarget.IsValid() &&
                TargetPawn.Get() == PinnedTarget.Get() && !PinnedTarget->IsActorBeingDestroyed() &&
                PinnedTarget->GetWorld() == Lease.World.Get() &&
                PinnedTarget->NativeSelectedWeaponLifeSerial == TargetLife && Common.IsValid() &&
                Common.Get() == URedFactionBurnWorldSubsystem::Find(Body) && Lease.LocalCurrent(*Body);
        };
        ARedFactionBrowserCharacter* Target = nullptr;
        int32 NativeType = INDEX_NONE;
        if (!Current() || !TargetIdentity ||
            !Common->ResolveCommonBodyIdentity(TargetIdentity, Target, NativeType) || !Current() ||
            !IsValid(Target) || TargetPawn.Get() != Target || Target->GetWorld() != Body->GetWorld() ||
            (bEntityReference ? NativeType != 0 : (NativeType != 0 && NativeType != 7))) return false;
        FVector3f Point;
        if (bEntityReference)
        {
            //40ECE0's no-route branch uses entity-only resolution then+7D4.
            FString ReferenceError;
            if (!Target->CaptureDecodedEntitySpeechReferencePointRF(Point, ReferenceError)) return false;
        }
        else
        {
            //Following+strafe reads the same retained COMMON3C used by the
            //native facing predicate, not the rendered model-frame location.
            const auto Captured = Target->CaptureDecodedOriginalAICommonPositionRF(Point);
            if (Captured.Status != RedFactionOriginalFacing::EStatus::Ready) return false;
        }
        ARedFactionBrowserCharacter* StillTarget = nullptr;
        int32 StillType = INDEX_NONE;
        if (!Current() || !Common->ResolveCommonBodyIdentity(TargetIdentity, StillTarget, StillType) ||
            !Current() || StillTarget != Target || StillType != NativeType) return false;
        OutPoint = Point;
        return true;
    }

    struct FRandomLease
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Body;
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevel;
        uint64 BodyLife = 0;
        uint64 SelectedLife = 0;
        uint64 StateLife = 0;
        uint64 BodyDirective = 0;
        uint64 StateDirective = 0;
        uint64 ModeValuesRevision = 0;
        uint64 LevelPublication = 0;
        int64 LevelGeneration = INDEX_NONE;
        int64 Source = 0;
        ERedFactionAIPipeline Pipeline = ERedFactionAIPipeline::Original;
    };

    bool IsRandomLeaseCurrent(const FRandomLease& Lease, const bool bRequireBinding) const
    {
        const auto LocalCurrent = [this, &Lease]()
        {
            const auto* Body = Lease.Body.Get();
            const auto* World = Lease.World.Get();
            const auto* SourceLevel = Lease.SourceLevel.Get();
            return IsValid(Body) && Owner.Get() == Body && IsValid(World) && !World->bIsTearingDown &&
                Body->GetWorld() == World && Body->AIPipeline == Lease.Pipeline && IsValid(SourceLevel) && SourceLevel->GetWorld() == World &&
                Body->OriginalAIPanicState.Get() == this && !bRetired && LifeToken == Lease.StateLife &&
                Body->OriginalAIPanicLifeSerial == Lease.BodyLife &&
                Body->NativeSelectedWeaponLifeSerial == Lease.SelectedLife &&
                Body->PreviewEnemyOriginalDirectiveRevision == Lease.BodyDirective &&
                DirectiveRevision == Lease.StateDirective && Body->PreviewEnemyOriginalModeValuesRevision == Lease.ModeValuesRevision &&
                SourceUid == Lease.Source &&
                Body->PreviewEnemySourceEntityUid == Lease.Source &&
                Body->GetDecodedBurnLevelActor() == SourceLevel &&
                SourceLevel->IsImportedRuntimeGeometryPublished() &&
                SourceLevel->GetImportedLevelGeneration() == Lease.LevelGeneration &&
                SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == Lease.LevelPublication &&
                SourceLevel->ResolveRuntimeCharacterForImportedEntity(Lease.Source) == Body;
        };
        return LocalCurrent() && IsCurrent(bRequireBinding) && LocalCurrent();
    }

    bool CaptureRandomLease(FRandomLease& OutLease, const bool bRequireBinding) const
    {
        const auto* Body = Owner.Get();
        if (!IsValid(Body)) return false;
        FRandomLease Lease;
        Lease.Body = Owner;
        Lease.World = Body->GetWorld();
        Lease.SourceLevel = Body->GetDecodedBurnLevelActor();
        Lease.BodyLife = Body->OriginalAIPanicLifeSerial;
        Lease.SelectedLife = Body->NativeSelectedWeaponLifeSerial;
        Lease.StateLife = LifeToken;
        Lease.BodyDirective = Body->PreviewEnemyOriginalDirectiveRevision;
        Lease.StateDirective = DirectiveRevision;
        Lease.ModeValuesRevision = Body->PreviewEnemyOriginalModeValuesRevision;
        Lease.Source = SourceUid;
        Lease.Pipeline = Body->AIPipeline;
        if (const auto* SourceLevel = Lease.SourceLevel.Get())
        {
            Lease.LevelGeneration = SourceLevel->GetImportedLevelGeneration();
            Lease.LevelPublication = SourceLevel->GetImportedRuntimeGeometryPublicationEpoch();
        }
        if (!IsRandomLeaseCurrent(Lease, bRequireBinding)) return false;
        OutLease = Lease;
        return true;
    }

    bool ReadUnitRandom(float& OutValue)
    {
        FRandomLease Lease;
        if (!CaptureRandomLease(Lease, false)) return false;
        float Value = 0.0f;
        FString Error;
        const bool bAvailable = TryReadRedFactionNativeRandomUnit(Lease.Body.Get(), Value, Error);
        if (!IsRandomLeaseCurrent(Lease, false) || !bAvailable) return false;
        OutValue = Value;
        return true;
    }

    bool ReadRangeRandom(const float Minimum, const float Maximum, float& OutValue,
        const bool bRequireBinding = false)
    {
        FRandomLease Lease;
        if (!CaptureRandomLease(Lease, bRequireBinding)) return false;
        float Value = 0.0f;
        FString Error;
        const bool bAvailable = TryReadRedFactionNativeRandomRange(Lease.Body.Get(), Minimum, Maximum, Value, Error);
        if (!IsRandomLeaseCurrent(Lease, bRequireBinding) || !bAvailable) return false;
        OutValue = Value;
        return true;
    }

    virtual bool RandomFloat(const float Minimum, const float Maximum, float& OutValue) override
    {
        return ReadRangeRandom(Minimum, Maximum, OutValue, true);
    }
    virtual bool RawRandom(uint32& OutValue) override
    {
        FRandomLease Lease;
        if (!CaptureRandomLease(Lease, true)) return false;
        uint32 Value = 0;
        FString Error;
        const bool bAvailable = TryReadRedFactionNativeRandom15(Lease.Body.Get(), Value, Error);
        if (!IsRandomLeaseCurrent(Lease, true) || !bAvailable) return false;
        OutValue = Value;
        return true;
    }
    virtual void ToggleStrafe() override
    {
        FRandomLease Lease;
        if (CaptureRandomLease(Lease, true)) Owner->PreviewEnemyOriginalGotoOwnerFlagMask ^= 8u;
    }
    bool RunArrivalCommon(uint8& Step, bool& bTerminal, const bool bRequireBinding)
    {
        if (bTerminal) return false;
        FRandomLease Lease;
        if (!CaptureRandomLease(Lease, bRequireBinding)) return false;
        auto* Body = Owner.Get();
        const auto PureCurrent = [&]()
        {
            return Owner.Get() == Body && Body->OriginalAIPanicState.Get() == this && !bRetired &&
                Body->OriginalAIPanicLifeSerial == Lease.BodyLife && LifeToken == Lease.StateLife &&
                Body->NativeSelectedWeaponLifeSerial == Lease.SelectedLife &&
                Body->PreviewEnemyOriginalDirectiveRevision == Lease.BodyDirective &&
                Body->PreviewEnemyOriginalModeValuesRevision == Lease.ModeValuesRevision &&
                Body->PreviewEnemySourceEntityUid == Lease.Source;
        };
        if (Step == 0)
        {
            const auto* Instance = Body->GetGameInstance();
            const bool MP = Body->GetNetMode() != NM_Standalone || (Instance && Instance->GetLocalPlayers().Num() > 1);
            if (!IsRandomLeaseCurrent(Lease, bRequireBinding)) return false;
            if (MP && (Body->PreviewEnemyOriginalGotoOwnerFlagMask & 0x02000000u) != 0)
            {
                //The actual raw15 API fails before its pure draw. An
                //unavailable owner can recover; a consumed odd402D70 branch
                //stays terminal because that continuation is unrepresented.
                uint32 Draw = 0; FString Error;
                const bool Ready = TryReadRedFactionNativeRandom15(Body, Draw, Error);
                if (!PureCurrent() || !Ready) return false;
                if (Draw % 2u) { bTerminal = true; return false; }
            }
            Step = 1;
        }
        if (!IsRandomLeaseCurrent(Lease, bRequireBinding)) return false;
        if (Step == 1)
        {
            Body->PreviewEnemyOriginalGotoOwnerFlagMask &= 0xBD7FFFFFu;
            Body->NativeOriginalArrivalScalar8C8 = 1.0f;
            Body->bNativeOriginalArrivalScalarKnown = true;
            Step = 2;
        }
        if (Step == 2)
        {
            if ((Body->PreviewEnemyOriginalGotoOwnerFlagMask & 0x10000000u) != 0)
            {
                APawn* LocalPawn = UGameplayStatics::GetPlayerPawn(Body, 0);
                if (!IsRandomLeaseCurrent(Lease, bRequireBinding)) return false;
                if (LocalPawn) Body->ApplyOriginalAIRouteArrivalTarget(LocalPawn);
                if (!PureCurrent()) return false;
            }
            Step = 3; // target attempt committed even if source is now unavailable
        }
        if (!IsRandomLeaseCurrent(Lease, bRequireBinding)) return false;
        if (Step == 3)
        {
            Body->PreviewEnemyOriginalGotoOwnerFlagMask &= ~0x10000000u;
            Step = 4;
        }
        return IsRandomLeaseCurrent(Lease, bRequireBinding);
    }

    virtual bool OnArrival(bool& OutRenew) override
    {
        uint8 Step = 0; bool Terminal = false;
        if (!RunArrivalCommon(Step, Terminal, true)) return false;
        auto* Body = Owner.Get();
        OutRenew = !Body->IsCombatDead() && Body->PreviewEnemyOriginalDirectiveRevision == DirectiveRevision &&
            Body->PreviewEnemyOriginalNumericAIMode == 17;
        return true;
    }


};

bool ARedFactionBrowserCharacter::CaptureDecodedOriginalAIFacingSpeed(
    float& OutSpeed, FString& OutError) const
{
    const auto State = OriginalAIPanicState;
    const auto Source = LoadedVisualMeshSourceIdentity;
    const FString ClassName = CharacterMetadata.NativeEntityClassName;
    const auto* Instance = GetGameInstance();
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install = Instance
        ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    auto* Registry = URedFactionBurnWorldSubsystem::Find(this);
    const uint64 RegistryIdentity = Registry ? Registry->GetCommonBodyRegistryIdentity() : 0;
    uint64 Identity = 0;
    if (!State || !State->bMovementReady || !State->IsCurrent(false) ||
        !Registry || !Registry->CaptureCommonBodyIdentity(this, Identity) || !Identity ||
        !State->IsCurrent(false))
    { OutError = TEXT("The native4344D0 speed result has no current movement/COMMON owner."); return false; }
    //The final check is pure: a late World/source callback cannot redirect the
    //retained4344D0 result into a new registry incarnation or class source.
    if (OriginalAIPanicState.Get() != State.Get() || State->bRetired || !State->bMovementReady ||
        bRuntimeMemoryReleased || IsActorBeingDestroyed() ||
        !Source || !Install.IsValid() || LoadedVisualMeshSourceIdentity.Get() != Source.Get() ||
        CharacterMetadata.NativeEntityClassName != ClassName || State->MovementClassName != ClassName ||
        Source->SubsystemIdentity != reinterpret_cast<UPTRINT>(Install.Get()) ||
        Source->Generation != Install->GetVirtualFileSourceGeneration() ||
        Registry->GetCommonBodyRegistryIdentity() != RegistryIdentity ||
        !Registry->IsCommonBodyIdentityCurrent(this, Identity))
    { OutError = TEXT("The retained native movement speed owner changed during capture."); return false; }
    //Do not impose a host positive/finite speed policy on this raw native value.
    OutSpeed = State->MovementSpeed.SpeedRF;
    OutError.Reset(); return true;
}

//One backend instance borrows an owned Driver only for the current call. All
//continuations and completed native reads/effects live in that same Driver.
struct ARedFactionBrowserCharacter::FOriginalAIPanicState::FTargetScanBackend final
    : IRedFactionOriginalAITargetScanBackend
{
    using E = ERedFactionOriginalAITargetScanStatus;
    using FKey = FRedFactionOriginalAITargetKey;
    TSharedPtr<FOriginalAIPanicState> State;
    TSharedPtr<FGotoDriver> Driver;
    ARedFactionBrowserCharacter& Body;
    FTargetScanBackend(const TSharedPtr<FOriginalAIPanicState>& InState,
        const TSharedPtr<FGotoDriver>& InDriver, ARedFactionBrowserCharacter& InBody)
        : State(InState), Driver(InDriver), Body(InBody) {}

    E Missing(const TCHAR* Text)
    { Driver->bTargetTemporaryPending = true; Driver->TargetDiagnostic = Text; return E::Unavailable; }
    E Missing(const FString& Text)
    { Driver->bTargetTemporaryPending = true; Driver->TargetDiagnostic = Text; return E::Unavailable; }
    E MissingPermanent(const TCHAR* Text)
    { Driver->bTargetPermanentGap = true; Driver->TargetDiagnostic = Text; return E::Unavailable; }
    FRedFactionOriginalAITargetActionResult PermanentAction(const TCHAR* Text)
    { MissingPermanent(Text); return {E::Unavailable, false, Driver->TargetDiagnostic}; }
    static E Roster(const ERedFactionNativeEntityRosterStatus Status)
    { return Status == ERedFactionNativeEntityRosterStatus::Ready ? E::Ready :
        Status == ERedFactionNativeEntityRosterStatus::OwnerChanged ? E::OwnerChanged :
        Status == ERedFactionNativeEntityRosterStatus::Unsupported ? E::Unsupported : E::Unavailable; }
    bool Pure() const
    {
        const auto& L = Driver->Lease;
        const auto* OwnerLevel = L.Level.Get();
        return Body.OriginalAIPanicState.Get() == State.Get() && State->GotoDriver.Get() == Driver.Get() &&
            !Driver->bRevoked && !State->bRetired && !Body.bRuntimeMemoryReleased && !Body.IsActorBeingDestroyed() &&
            Body.AIPipeline == ERedFactionAIPipeline::Original &&
            Body.OriginalAIPanicLifeSerial == L.Life && Body.NativeSelectedWeaponLifeSerial == L.SelectedLife &&
            Body.PreviewEnemySourceEntityUid == L.SourceUid && Body.PreviewEnemyOriginalDirectiveRevision == L.Directive &&
            Body.PreviewEnemyOriginalModeValuesRevision == L.ValuesRevision &&
            (!Driver->bTargetOwnerCaptured || (Body.PreviewEnemyCombatTargetRevision == Driver->ExpectedTargetRevision &&
                Body.PreviewEnemyCombatObservationRevision == Driver->ExpectedObservationRevision &&
                Body.PreviewEnemyOriginalTargetCommonIdentity == Driver->ExpectedTargetKey &&
                Body.PreviewEnemyOriginalTargetAdmissionOverrides == Driver->ExpectedHistory)) &&
            OwnerLevel && OwnerLevel->GetImportedLevelGeneration() == L.Generation &&
            OwnerLevel->GetImportedRuntimeGeometryPublicationEpoch() == L.Publication &&
            (!Driver->TargetImport || OwnerLevel->CaptureNativeMissionImportLease().Get() == Driver->TargetImport.Get()) &&
            (!Driver->TargetRegistryIdentity || (Driver->TargetRegistry.IsValid() &&
                Driver->TargetRegistry->GetCommonBodyRegistryIdentity() == Driver->TargetRegistryIdentity &&
                (!Driver->TargetOwner || Driver->TargetRegistry->IsCommonBodyIdentityCurrent(&Body, Driver->TargetOwner)))) &&
            (!Driver->TargetInstall.IsValid() || (Driver->TargetImport &&
                reinterpret_cast<UPTRINT>(Driver->TargetInstall.Get()) == Driver->TargetImport->SourceIdentity.SubsystemIdentity &&
                Driver->TargetInstall->GetVirtualFileSourceGeneration() == Driver->TargetImport->SourceIdentity.Generation));
    }
    E Current()
    {
        if (!Pure()) return E::OwnerChanged;
        auto* OwnerLevel = Driver->Lease.Level.Get();
        const auto* ActorWorld = Body.GetWorld();
        const auto* LevelWorld = OwnerLevel->GetWorld();
        const bool Source = Driver->Lease.Current(Body) && State->IsCurrent(false) &&
            OwnerLevel->IsNativeMissionImportSourceCurrent();
        uint64 Identity = 0;
        const bool Common = Driver->TargetRegistry.IsValid() &&
            Driver->TargetRegistry->CaptureCommonBodyIdentity(&Body, Identity);
        //All callback-capable ownership queries precede the final pure epoch,
        //target/history and exact continuation pointer checks.
        if (!Pure() || ActorWorld != Driver->Lease.World.Get() || LevelWorld != ActorWorld)
            return E::OwnerChanged;
        if (!Source || !Common || !Driver->TargetImport || !Driver->TargetInstall.IsValid())
            return Missing(TEXT("The weighted scan's original source/common owner is unavailable."));
        if (Identity != Driver->TargetOwner) return E::OwnerChanged;
        return E::Ready;
    }
    virtual E CaptureOperationOwner(FKey& OutOwner, uint64& OutToken) override
    {
        if (!Pure()) return E::OwnerChanged;
        if (!Driver->bTargetOwnerCaptured)
        {
            //Pin the original target/history and import before provider calls.
            Driver->ExpectedTargetRevision = Body.PreviewEnemyCombatTargetRevision;
            Driver->ExpectedObservationRevision = Body.PreviewEnemyCombatObservationRevision;
            Driver->ExpectedTargetKey = Body.PreviewEnemyOriginalTargetCommonIdentity;
            Driver->ExpectedHistory = Body.PreviewEnemyOriginalTargetAdmissionOverrides;
            Driver->TargetImport = Driver->Lease.Level->CaptureNativeMissionImportLease();
            Driver->bTargetOwnerCaptured = true;
        }
        if (!Driver->TargetRegistry.IsValid())
            Driver->TargetRegistry = URedFactionBurnWorldSubsystem::Find(Driver->Lease.World.Get());
        if (!Driver->TargetRegistryIdentity && Driver->TargetRegistry.IsValid())
            Driver->TargetRegistryIdentity = Driver->TargetRegistry->GetCommonBodyRegistryIdentity();
        if (!Driver->TargetInstall.IsValid())
        {
            auto* Instance = Driver->Lease.World.IsValid() ? Driver->Lease.World->GetGameInstance() : nullptr;
            auto* Install = Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
            if (IsValid(Install) && Driver->TargetImport &&
                reinterpret_cast<UPTRINT>(Install) == Driver->TargetImport->SourceIdentity.SubsystemIdentity)
                Driver->TargetInstall = Install;
        }
        uint64 Identity = 0;
        const bool Captured = Driver->TargetRegistry.IsValid() &&
            Driver->TargetRegistry->CaptureCommonBodyIdentity(&Body, Identity);
        if (!Pure()) return E::OwnerChanged;
        if (!Captured || !Identity) return Missing(TEXT("The scan owner has no captured full COMMON lifetime."));
        if (!Driver->TargetOwner) Driver->TargetOwner = Identity;
        if (Driver->TargetOwner != Identity) return E::OwnerChanged;
        OutOwner = Identity;
        OutToken = reinterpret_cast<UPTRINT>(Driver.Get()); //owned host operation identity, not an RF handle
        return Current();
    }
    virtual E CheckOperationOwner(FKey ExpectedOwner, uint64 Token) override
    {
        if (ExpectedOwner != Driver->TargetOwner || Token != reinterpret_cast<UPTRINT>(Driver.Get())) return E::OwnerChanged;
        return Current();
    }
    E Resolve(FKey Key, TWeakObjectPtr<ARedFactionBrowserCharacter>& Out, bool AllowNull = false)
    {
        Out.Reset();
        const auto Before = Current(); if (Before != E::Ready) return Before;
        if (!Key) return AllowNull ? E::Ready : E::OwnerChanged;
        ARedFactionBrowserCharacter* Found = nullptr; int32 Type = INDEX_NONE;
        const bool Available = Driver->TargetRegistry->ResolveCommonBodyIdentity(Key, Found, Type);
        if (!Pure()) return E::OwnerChanged;
        if (!Available) return Missing(TEXT("The weighted scan COMMON resolver is unavailable."));
        if (!Found) return AllowNull ? E::Ready : E::OwnerChanged;
        if (Type != 0 && Type != 7) return Missing(TEXT("This scan operand has no represented COMMON body."));
        Out = Found;
        return E::Ready;
    }
    E AfterActor(FKey Key, const TWeakObjectPtr<ARedFactionBrowserCharacter>& Actor)
    {
        if (!Pure()) return E::OwnerChanged;
        ARedFactionBrowserCharacter* CurrentActor = nullptr; int32 Type = INDEX_NONE;
        const bool Available = Driver->TargetRegistry->ResolveCommonBodyIdentity(Key, CurrentActor, Type);
        if (!Pure()) return E::OwnerChanged;
        if (!Available) return Missing(TEXT("A scan operand's full COMMON lifetime validation is unavailable."));
        return CurrentActor == Actor.Get() && Actor.IsValid() ? E::Ready : E::OwnerChanged;
    }
    virtual E FirstEntity(FKey& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        FString Error;
        const auto Status = Driver->TargetRegistry->CaptureNativeEntityRoster(
            Driver->Lease.Level.Get(), Driver->TargetRoster, Out, Error);
        if (!Pure()) return E::OwnerChanged;
        if (Driver->TargetRoster.ImportLease.Get() != Driver->TargetImport.Get()) return E::OwnerChanged;
        if (Status != ERedFactionNativeEntityRosterStatus::Ready) Driver->TargetDiagnostic = Error;
        return Roster(Status);
    }
    virtual E NextEntity(FKey Key, FKey& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        FString Error;
        const auto Status = Driver->TargetRegistry->GetNativeEntityNext(Driver->TargetRoster, Key, Out, Error);
        if (!Pure()) return E::OwnerChanged;
        if (Status != ERedFactionNativeEntityRosterStatus::Ready) Driver->TargetDiagnostic = Error;
        return Roster(Status);
    }
    virtual E ReadInt(FKey Key, ERedFactionOriginalAITargetInt Field, int32& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor); if (Ready != E::Ready) return Ready;
        FString Error;
        switch (Field)
        {
        case ERedFactionOriginalAITargetInt::CommonFlags7C:
        {
            bool Pending = false;
            if (!Driver->Lease.Level->TryReadNativeEntityPendingDeletion(Actor.Get(), Pending, Error))
                return Pure() ? Missing(Error) : E::OwnerChanged;
            Out = Pending ? 2 : 0; break; //only the consumed native bit2 is asserted
        }
        case ERedFactionOriginalAITargetInt::NumericMode520:
            if (!Actor->CaptureDecodedOriginalAITargetMode(Out, Error))
                return Pure() ? Missing(Error) : E::OwnerChanged;
            break;
        case ERedFactionOriginalAITargetInt::Friendliness1F8:
            Out = Actor->NativeCommonFriendlinessCode; break;
        case ERedFactionOriginalAITargetInt::Flags7D0:
        {
            uint32 Flags = 0;
            const uint32 Required = Key == Driver->TargetOwner ? 0x60080u : 0x10000u;
            if (!Actor->CaptureDecodedOriginalAITargetFlags(Required, Flags, Error))
                return Pure() ? Missing(Error) : E::OwnerChanged;
            Out = static_cast<int32>(Flags); break;
        }
        case ERedFactionOriginalAITargetInt::CarriedHandle75C:
            if (!Actor->OriginalAIPanicState) return Missing(TEXT("Native Entity+75C has no admitted AI constructor owner."));
            if (Actor->OriginalAIPanicState->CarriedBodyHandle < MIN_int32 || Actor->OriginalAIPanicState->CarriedBodyHandle > MAX_int32)
                return E::Unsupported;
            Out = static_cast<int32>(Actor->OriginalAIPanicState->CarriedBodyHandle); break;
        case ERedFactionOriginalAITargetInt::ScanDeadlineAI2DC:
            if (Key != Driver->TargetOwner) return E::Unsupported;
            Out = State->Mode10ProbeDeadline; break;
        case ERedFactionOriginalAITargetInt::AlarmEventHandleAI4CC:
            return MissingPermanent(TEXT("Native AI+4CC event-handle production is not represented by the authored alarm UID."));
        case ERedFactionOriginalAITargetInt::ClassAcquireFoley168:
            return MissingPermanent(TEXT("The current class+168 acquisition Foley registry operand is unavailable."));
        default: return E::Unsupported;
        }
        return AfterActor(Key, Actor);
    }
    virtual E ReadFloat(FKey Key, ERedFactionOriginalAITargetFloat Field, float& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor); if (Ready != E::Ready) return Ready;
        if (Field == ERedFactionOriginalAITargetFloat::Health34)
        { Out = Actor->CurrentLife; return AfterActor(Key, Actor); }
        return MissingPermanent(TEXT("Native activity7B0/7B4/7B8 runtime writers are not retained; no UE shot-time substitution is permitted."));
    }
    virtual E ReadVector(FKey Key, ERedFactionOriginalAITargetVector Field, FVector3f& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor); if (Ready != E::Ready) return Ready;
        FString Error;
        if (Field == ERedFactionOriginalAITargetVector::Reference7D4)
        {
            if (!Actor->CaptureDecodedEntitySpeechReferencePointRF(Out, Error))
                return Pure() ? Missing(Error) : E::OwnerChanged;
        }
        else
        {
            const auto Captured = Actor->CaptureDecodedOriginalAICommonPositionRF(Out);
            if (!Pure()) return E::OwnerChanged;
            if (Captured.Status == RedFactionOriginalFacing::EStatus::OwnerChanged) return E::OwnerChanged;
            if (Captured.Status == RedFactionOriginalFacing::EStatus::Unsupported)
                return MissingPermanent(*Captured.Diagnostic);
            if (Captured.Status != RedFactionOriginalFacing::EStatus::Ready) return Missing(Captured.Diagnostic);
            //The query already finished all callback-capable providers. Use a
            //pure COMMON fence rather than reenter after its final source check.
            return Driver->TargetRegistry->IsCommonBodyIdentityCurrent(Actor.Get(), Key) ? E::Ready : E::OwnerChanged;
        }
        return AfterActor(Key, Actor);
    }
    virtual E ReadRetainedTarget(FKey Key, FKey& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor); if (Ready != E::Ready) return Ready;
        Out = Actor->PreviewEnemyOriginalTargetCommonIdentity;
        if (!Out && !Actor->PreviewEnemyCombatTargetPawn.IsExplicitlyNull())
            return Missing(TEXT("A compatibility target has no retained full COMMON identity."));
        return AfterActor(Key, Actor);
    }
    virtual E ReadGlobal(ERedFactionOriginalAITargetGlobal Field, int32& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        bool Ready = true;
        switch (Field)
        {
        case ERedFactionOriginalAITargetGlobal::Difficulty6612A4:
            Ready = Driver->Lease.Level->TryReadNativeAIDifficulty(Out); break;
        case ERedFactionOriginalAITargetGlobal::CadenceMilliseconds:
            Ready = Driver->Lease.Level->TryReadNativeAIAcquisitionCadence(Out); break;
        case ERedFactionOriginalAITargetGlobal::IgnorePlayer6663D0:
        { uint8 Byte = 0; Ready = Driver->Lease.Level->TryReadNativeAIIgnorePlayerByte(Byte); Out = Byte; break; }
        case ERedFactionOriginalAITargetGlobal::Multiplayer:
            Out = Body.GetNetMode() != NM_Standalone ? 1 : 0; break;
        case ERedFactionOriginalAITargetGlobal::SplitScreen:
        { const auto* Instance = Driver->Lease.World->GetGameInstance();
          if (!Instance) Ready = false; else Out = Instance->GetLocalPlayers().Num() > 1 ? 1 : 0; break; }
        case ERedFactionOriginalAITargetGlobal::AlarmActive:
        { bool Active = false; Ready = Driver->Lease.Level->TryReadNativeAlarm(Active); Out = Active ? 1 : 0; break; }
        default: return E::Unsupported;
        }
        if (!Pure()) return E::OwnerChanged;
        return Ready ? E::Ready : Missing(TEXT("A native target-scan process/session input is unavailable."));
    }
    virtual E ReadSeconds(float& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        const bool Ready = Driver->Lease.Level->TryReadNativeAISeconds(Out);
        if (!Pure()) return E::OwnerChanged;
        return Ready ? E::Ready : Missing(TEXT("The native shared seconds source is unavailable."));
    }
    virtual E ReadNativeNow(int32& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        const bool Ready = Driver->TargetRegistry->GetNativeSimulationMilliseconds(Out);
        if (!Pure()) return E::OwnerChanged;
        return Ready ? E::Ready : Missing(TEXT("The retained native deadline clock is unavailable."));
    }
    virtual E Predicate(ERedFactionOriginalAITargetPredicate What, FKey First, FKey Second, uint8& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(First, Actor, true); if (Ready != E::Ready) return Ready;
        if (!Actor.IsValid()) { Out = 0; return E::Ready; }
        switch (What)
        {
        case ERedFactionOriginalAITargetPredicate::PlayerAssociated:
            if (Actor->bNativeBurnPlayerFlag) { Out = 1; break; }
        {
            //Explicit SP/single-global-player record adapter. This is not
            //the unrelated bNativeBurnPlayerRecord shortcut, local-controller
            //enumeration, or a claim to the full native MP player list.
            const auto* Instance = Driver->Lease.World->GetGameInstance();
            if (!Pure()) return E::OwnerChanged;
            if (!Instance || Body.GetNetMode() != NM_Standalone || Instance->GetLocalPlayers().Num() > 1)
                return MissingPermanent(TEXT("Native multiplayer player-record association is unavailable."));
            if (Driver->Player.IsExplicitlyNull()) { Out = 0; break; }
            auto* Player = Cast<ARedFactionBrowserCharacter>(Driver->Player.Get());
            if (!Player) return Missing(TEXT("The SP global-player entity association owner is unavailable."));
            int32 PlayerMode = 0; FString Error;
            if (!Player->CaptureDecodedOriginalAITargetMode(PlayerMode, Error))
                return Pure() ? Missing(Error) : E::OwnerChanged;
            uint64 PlayerKey = 0;
            const bool Known = Driver->TargetRegistry->CaptureCommonBodyIdentity(Player, PlayerKey);
            if (!Pure()) return E::OwnerChanged;
            if (!Known || !PlayerKey) return Missing(TEXT("The SP player record has no current full COMMON entity identity."));
            if (!Driver->bTargetPlayerCaptured)
            { Driver->TargetPlayerKey = PlayerKey; Driver->bTargetPlayerCaptured = true; }
            if (Driver->TargetPlayerKey != PlayerKey) return E::OwnerChanged;
            Out = Player->NativeAttachedUseCommonIdentity == First ? 1 : 0;
            break;
        }
        case ERedFactionOriginalAITargetPredicate::Dead:
            Out = Actor->bCombatDead ? 1 : 0; break;
        case ERedFactionOriginalAITargetPredicate::Inactive:
            Out = Actor->bMissionInactive ? 1 : 0; break;
        case ERedFactionOriginalAITargetPredicate::Holstered:
            Out = Actor->bPreviewEnemyOriginalWeaponHolstered ? 1 : 0; break;
        case ERedFactionOriginalAITargetPredicate::NonPlayerSentientOrRuntimeEnabled:
        {
            uint8 Player = 0;
            const auto Association = Predicate(ERedFactionOriginalAITargetPredicate::PlayerAssociated, First, 0, Player);
            if (Association != E::Ready) return Association;
            Out = !Player && (Actor->bPreviewEnemyOriginalRuntimeAIEnabled || Actor->CharacterMetadata.bSentientEntityClass) ? 1 : 0;
            break;
        }
        case ERedFactionOriginalAITargetPredicate::Facing:
        {
            //402160's bypass is consumed before this lazy predicate. Both
            //positions now come from retained COMMON cells, never rendered
            //model origins mixed with the native view matrix.
            TWeakObjectPtr<ARedFactionBrowserCharacter> Candidate;
            const auto Found = Resolve(Second, Candidate); if (Found != E::Ready) return Found;
            FVector3f CandidatePosition; uint64 CandidateAttempt = 0;
            const auto Point = Candidate->CaptureDecodedOriginalAICommonPositionRF(CandidatePosition, &CandidateAttempt);
            if (!Pure()) return E::OwnerChanged;
            if (Point.Status == RedFactionOriginalFacing::EStatus::OwnerChanged) return E::OwnerChanged;
            if (Point.Status == RedFactionOriginalFacing::EStatus::Unsupported) return MissingPermanent(*Point.Diagnostic);
            if (Point.Status != RedFactionOriginalFacing::EStatus::Ready) return Missing(Point.Diagnostic);
            const auto CandidateOwner = Candidate->NativeFacingOwner;
            const auto CandidateSource = Candidate->LoadedVisualMeshSourceIdentity;
            const FString CandidateClass = Candidate->CharacterMetadata.NativeEntityClassName;
            const auto CandidateMesh = Candidate->LoadedVisualMeshAsset;
            TSharedPtr<RedFactionOriginalFacing::FState> Cell; FString FacingError;
            const auto CellStatus = Actor->CaptureDecodedOriginalAIFacingCell(Cell, FacingError);
            if (CellStatus == RedFactionOriginalFacing::EStatus::OwnerChanged || !Pure()) return E::OwnerChanged;
            if (CellStatus == RedFactionOriginalFacing::EStatus::Unsupported) return MissingPermanent(*FacingError);
            if (CellStatus != RedFactionOriginalFacing::EStatus::Ready) return Missing(FacingError);
            const auto FacingOwner = Actor->NativeFacingOwner;
            const auto FacingSource = Actor->LoadedVisualMeshSourceIdentity;
            const FString FacingClass = Actor->CharacterMetadata.NativeEntityClassName;
            const auto FacingMesh = Actor->LoadedVisualMeshAsset;
            RedFactionOriginalFacing::FViewSnapshot View;
            const auto Captured = Actor->CaptureDecodedOriginalAIFacingView(View);
            if (!Pure() || !Candidate.IsValid() ||
                !Driver->TargetRegistry->IsCommonBodyIdentityCurrent(Candidate.Get(), Second) ||
                Candidate->NativeFacingOwner.Get() != CandidateOwner.Get()) return E::OwnerChanged;
            if (Captured.Status == RedFactionOriginalFacing::EStatus::OwnerChanged) return E::OwnerChanged;
            if (Captured.Status == RedFactionOriginalFacing::EStatus::Unsupported) return MissingPermanent(*Captured.Diagnostic);
            if (Captured.Status != RedFactionOriginalFacing::EStatus::Ready) return Missing(Captured.Diagnostic);
            uint64 FinalAttempt = 0; bool ActivePhase = false;
            const bool PhaseKnown = GetNativeFacingPhysicalPhase(Driver->Lease.World.Get(), FinalAttempt, ActivePhase);
            if (!Pure() || !Candidate.IsValid() ||
                !Driver->TargetRegistry->IsCommonBodyIdentityCurrent(Candidate.Get(), Second) ||
                !Driver->TargetRegistry->IsCommonBodyIdentityCurrent(Actor.Get(), First) ||
                Actor->NativeFacingOwner.Get() != FacingOwner.Get() ||
                !FacingSource || !Actor->LoadedVisualMeshSourceIdentity ||
                !FacingSource->Matches(*Actor->LoadedVisualMeshSourceIdentity) ||
                Actor->CharacterMetadata.NativeEntityClassName != FacingClass ||
                !FacingMesh || !Actor->LoadedVisualMeshAsset ||
                Actor->LoadedVisualMeshAsset->LogicalFileName != FacingMesh->LogicalFileName ||
                Candidate->NativeFacingOwner.Get() != CandidateOwner.Get() ||
                !CandidateSource || !Candidate->LoadedVisualMeshSourceIdentity ||
                !CandidateSource->Matches(*Candidate->LoadedVisualMeshSourceIdentity) ||
                Candidate->CharacterMetadata.NativeEntityClassName != CandidateClass ||
                !CandidateMesh || !Candidate->LoadedVisualMeshAsset ||
                Candidate->LoadedVisualMeshAsset->LogicalFileName != CandidateMesh->LogicalFileName ||
                !Cell || Cell->Identity != View.Identity || Cell->Revision != View.Revision) return E::OwnerChanged;
            if (!PhaseKnown || ActivePhase || CandidateAttempt != View.PhysicalAttempt || FinalAttempt != View.PhysicalAttempt)
                return Missing(TEXT("Native facing common points/view belong to different physical phase observations."));
            bool Facing = false;
            const auto Tested = RedFactionOriginalFacing::TestFacing(*Cell, CandidatePosition, Facing);
            if (Tested.Status != RedFactionOriginalFacing::EStatus::Ready) return Missing(Tested.Diagnostic);
            Out = Facing ? 1 : 0;
            return Pure() ? E::Ready : E::OwnerChanged;
        }
        default: return E::Unsupported;
        }
        return AfterActor(First, Actor);
    }
    virtual E HistoryCount(FKey Key, int32& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor); if (Ready != E::Ready) return Ready;
        Out = Actor->PreviewEnemyOriginalTargetAdmissionOverrides.Num();
        return Pure() ? E::Ready : E::OwnerChanged;
    }
    virtual E HistoryEntry(FKey Key, int32 Index, FKey& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor); if (Ready != E::Ready) return Ready;
        if (!Actor->PreviewEnemyOriginalTargetAdmissionOverrides.IsValidIndex(Index)) return E::OwnerChanged;
        Out = Actor->PreviewEnemyOriginalTargetAdmissionOverrides[Index].CommonIdentity;
        if (!Out) return MissingPermanent(TEXT("An admission-history entry lacks a captured full COMMON lifetime."));
        return Pure() ? E::Ready : E::OwnerChanged;
    }
    virtual E ResolveCommon(FKey Key, FKey& Out) override
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
        const auto Ready = Resolve(Key, Actor, true); if (Ready != E::Ready) return Ready;
        Out = Actor.IsValid() ? Key : 0; return E::Ready;
    }
    virtual FRedFactionOriginalAITargetActionResult EraseHistory(FKey Key, int32 Index) override
    {
        const auto Before = Current(); if (Before != E::Ready) return {Before, false, Driver->TargetDiagnostic};
        if (Key != Driver->TargetOwner || !Body.PreviewEnemyOriginalTargetAdmissionOverrides.IsValidIndex(Index))
            return {E::OwnerChanged, false, TEXT("The native history erase frontier was replaced.")};
        Body.PreviewEnemyOriginalTargetAdmissionOverrides.RemoveAt(Index, 1, EAllowShrinking::No);
        Driver->ExpectedHistory = Body.PreviewEnemyOriginalTargetAdmissionOverrides;
        return {E::Ready, true, FString()};
    }
    virtual E SignedElapsed13FC(FKey Key, int32& Out) override
    {
        (void)Key; (void)Out;
        return MissingPermanent(TEXT("Native Entity+13FC signed deadline and its runtime writers are unavailable."));
    }
    virtual E GeometryObstructed(const FVector3f& Start, const FVector3f& End, uint8& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        bool Blocked = false; FString Error;
        const bool Ready = Driver->Lease.Level->QueryImportedNativeAISightObstructionRF(Start, End, Blocked, Error);
        if (!Pure()) return E::OwnerChanged;
        if (!Ready) return Missing(Error);
        Out = Blocked ? 1 : 0; return E::Ready;
    }
    virtual FRedFactionOriginalAITargetActionResult MutateOwnerFlags(uint32 Clear, uint32 Set) override
    {
        const auto Before = Current(); if (Before != E::Ready) return {Before, false, Driver->TargetDiagnostic};
        if ((Clear | Set) & ~0x60000u) return {E::Unsupported, false, TEXT("The scan attempted an unproved native flag mutation.")};
        Body.PreviewEnemyOriginalGotoOwnerFlagMask = (Body.PreviewEnemyOriginalGotoOwnerFlagMask & ~Clear) | Set;
        return {E::Ready, true, FString()};
    }
    virtual E RawRandom15(uint32& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        FString Error; const bool Ready = TryReadRedFactionNativeRandom15(&Body, Out, Error);
        if (!Pure()) return E::OwnerChanged;
        return Ready ? E::Ready : Missing(Error);
    }
    virtual E MaximumAttackRange(float& Out) override
    {
        const auto Before = Current(); if (Before != E::Ready) return Before;
        FString Error;
        if (!Driver->bRangePredicateKnown)
        {
            bool Present = false;
            const bool Ready = State->ReadSelectedWeaponPredicate(Present, Error);
            if (!Pure()) return E::OwnerChanged;
            if (!Ready) return Missing(Error);
            Driver->bRangeSelectedPresent = Present; Driver->bRangePredicateKnown = true;
        }
        if (!Driver->bRangeSelectedPresent && Body.CharacterMetadata.NativeMaximumVelocityRF == 0.0f)
            return MissingPermanent(TEXT("The native child-owner recursive attack-range path is unavailable."));
        if (!Driver->bRangeSecondaryKnown)
        {
            float Value = 0;
            const bool Ready = Body.CaptureDecodedOriginalAISelectedAttackRangeRF(true, Value, Error);
            if (!Pure()) return E::OwnerChanged;
            if (!Ready) return Missing(Error);
            Driver->RangeSecondary = Value; Driver->bRangeSecondaryKnown = true;
        }
        if (!Driver->bRangePrimaryKnown)
        {
            float Value = 0;
            const bool Ready = Body.CaptureDecodedOriginalAISelectedAttackRangeRF(false, Value, Error);
            if (!Pure()) return E::OwnerChanged;
            if (!Ready) return Missing(Error);
            Driver->RangePrimary = Value; Driver->bRangePrimaryKnown = true;
        }
        Out = Driver->RangeSecondary < Driver->RangePrimary ? Driver->RangePrimary : Driver->RangeSecondary;
        return E::Ready;
    }
    virtual E SoundDuration(int32 Event, float& Out) override
    {
        (void)Event; (void)Out;
        return MissingPermanent(TEXT("The native acquisition event-to-sound-duration registry bridge is unavailable."));
    }
    void AcceptTargetStore(FKey Key)
    {
        Body.PreviewEnemyOriginalTargetCommonIdentity = Key;
        Body.bPreviewEnemyHasCombatTarget = Key != 0;
        Body.PreviewEnemyCombatTargetPawn.Reset();
        ++Body.PreviewEnemyCombatTargetRevision;
        ++Body.PreviewEnemyCombatObservationRevision;
        Driver->ExpectedTargetRevision = Body.PreviewEnemyCombatTargetRevision;
        Driver->ExpectedObservationRevision = Body.PreviewEnemyCombatObservationRevision;
        Driver->ExpectedTargetKey = Key;
    }
    FRedFactionOriginalAITargetActionResult SetTarget(FKey Requested)
    {
        auto& W = Driver->TargetWrite;
        if (!W.bStarted) { W.RequestedKey = Requested; W.bStarted = true; }
        if (W.RequestedKey != Requested) return {E::OwnerChanged, false, TEXT("A retained native target-write request was replaced.")};
        const auto Done = [&]() { W.bComplete = true; return FRedFactionOriginalAITargetActionResult{E::Ready, true, FString()}; };
        const auto Failed = [&](E Status) { return FRedFactionOriginalAITargetActionResult{Status, false, Driver->TargetDiagnostic}; };
        const auto Before = Current(); if (Before != E::Ready) return Failed(Before);
        if (W.bComplete) return Done();
        if (W.Step == 0)
        {
            if (Requested == Body.PreviewEnemyOriginalTargetCommonIdentity) return Done();
            if (Requested == Driver->TargetOwner) { AcceptTargetStore(0); return Done(); }
            uint8 Admitted = 0; int32 Mode = 0;
            auto Ready = ReadInt(Driver->TargetOwner, ERedFactionOriginalAITargetInt::NumericMode520, Mode);
            if (Ready != E::Ready) return Failed(Ready);
            if (Mode != 15)
            {
                Ready = Predicate(ERedFactionOriginalAITargetPredicate::NonPlayerSentientOrRuntimeEnabled, Driver->TargetOwner, 0, Admitted);
                if (Ready != E::Ready) return Failed(Ready);
                if (!Admitted) { W.bRejected = true; return Done(); }
            }
            uint32 Flags = 0; FString Error;
            if (!Body.CaptureDecodedOriginalAITargetFlags(0x80u, Flags, Error)) return Failed(Missing(Error));
            if (!Pure()) return Failed(E::OwnerChanged);
            if (Flags & 0x80u)
            {
                Ready = Predicate(ERedFactionOriginalAITargetPredicate::PlayerAssociated, Requested, 0, Admitted);
                if (Ready != E::Ready) return Failed(Ready);
                if (!Admitted) { W.bRejected = true; return Done(); }
            }
            if (Requested && (Mode == 3 || Mode == 7))
            {
                bool Present = false;
                for (const auto& Entry : Body.PreviewEnemyOriginalTargetAdmissionOverrides)
                    if (Entry.CommonIdentity == Requested) { Present = true; break; }
                if (!Present) Body.PreviewEnemyOriginalTargetAdmissionOverrides.Add(
                    FOriginalAITargetAdmissionEntry(TWeakObjectPtr<APawn>(), Requested));
                Driver->ExpectedHistory = Body.PreviewEnemyOriginalTargetAdmissionOverrides;
            }
            W.Step = Requested ? 1 : 2;
        }
        if (W.Step == 1)
        {
            float Seconds = 0; const auto Ready = ReadSeconds(Seconds);
            if (Ready != E::Ready) return Failed(Ready);
            if (!Pure()) return Failed(E::OwnerChanged);
            State->TargetAcquisitionSeconds298 = Seconds; State->bTargetAcquisitionSecondsKnown = true;
            W.Step = 2;
        }
        if (W.Step == 2) { AcceptTargetStore(Requested); W.Step = 3; }
        if (W.Step == 3)
        {
            TWeakObjectPtr<ARedFactionBrowserCharacter> Actor;
            const auto Ready = Resolve(Requested, Actor, true);
            if (Ready != E::Ready) return Failed(Ready);
            W.ResolvedActor = Actor;
            W.ResolvedKey = Actor.IsValid() ? Requested : 0;
            W.Step = W.ResolvedKey ? 4 : 6;
        }
        if (W.Step == 4)
        {
            FVector3f Point; const auto Ready = ReadVector(W.ResolvedKey, ERedFactionOriginalAITargetVector::Common3C, Point);
            if (Ready != E::Ready) return Failed(Ready);
            State->TargetPoint2C4 = Point; State->bTargetPointKnown = true;
            //Compatibility presentation uses the same resolved ID; it cannot
            //convert an unresolved nonnull native target into native NULL.
            Body.PreviewEnemyCombatTargetPawn = W.ResolvedActor.Get();
            Body.PreviewEnemyCombatTargetLocation = RedFactionCharacterPanicPrivate::ToWorld(Driver->Lease.Level->GetActorTransform(), Point);
            W.Step = 5;
        }
        if (W.Step == 5)
        {
            int32 Now = 0; const auto Ready = ReadNativeNow(Now);
            if (Ready != E::Ready) return Failed(Ready);
            State->TargetPointDeadline2D0 = FRedFactionNativeDeadline::Arm(Now, 0);
            State->bTargetPointDeadlineKnown = true; W.Step = 6;
        }
        if (W.Step == 6)
        {
            int32 Now = 0; const auto Ready = ReadNativeNow(Now);
            if (Ready != E::Ready) return Failed(Ready);
            State->TargetAcquisitionDeadline294 = FRedFactionNativeDeadline::Arm(Now, 0);
            State->bTargetAcquisitionDeadlineKnown = true; W.Step = 7;
        }
        return Done();
    }
    virtual FRedFactionOriginalAITargetActionResult Action(const FRedFactionOriginalAITargetActionRequest& Request) override
    {
        const auto Before = Current(); if (Before != E::Ready) return {Before, false, Driver->TargetDiagnostic};
        switch (Request.Action)
        {
        case ERedFactionOriginalAITargetAction::WriteScanDeadlineAI2DC:
            State->Mode10ProbeDeadline = Request.Value; return {E::Ready, true, FString()};
        case ERedFactionOriginalAITargetAction::WriteOverrideSpeechDeadlineAI4A4:
            State->AcquisitionOverrideSpeechDeadline4A4 = Request.Value;
            State->bAcquisitionOverrideSpeechDeadlineKnown = true; return {E::Ready, true, FString()};
        case ERedFactionOriginalAITargetAction::SetTarget40BA80: return SetTarget(Request.Target);
        case ERedFactionOriginalAITargetAction::React40B2D0:
            //A known-dead result dominates the other pure rejection bit.
            if (Body.bCombatDead)
                return {E::Ready, true, FString()};
        {
            uint32 Flags = 0; FString Error;
            if (!Body.CaptureDecodedOriginalAITargetFlags(0x40000000u, Flags, Error))
            {
                if (!Pure()) return {E::OwnerChanged, false, Error};
                return PermanentAction(TEXT("The native40B2D0 runtime40000000 rejection-bit producer is unavailable."));
            }
            if (!Pure()) return {E::OwnerChanged, false, FString()};
            if (Flags & 0x40000000u) return {E::Ready, true, FString()};
            return PermanentAction(TEXT("The native40B2D0 alarm/speed, selected-weapon, action/scheduler and route-transition frontier is unavailable."));
        }
        case ERedFactionOriginalAITargetAction::AcquisitionSpeech404900:
            if (!Body.CharacterMetadata.bHumanoidEntityClass || Body.bCombatDead)
                return {E::Ready, true, FString()};
            return PermanentAction(TEXT("Native404900 shared speech deadline, persona/action/voice/stimulus phases are unavailable."));
        case ERedFactionOriginalAITargetAction::ChooseFoleyAndDiscard:
        case ERedFactionOriginalAITargetAction::ReplaceVoice:
        case ERedFactionOriginalAITargetAction::PropagateStimulus:
            return PermanentAction(TEXT("The acquisition Foley/native voice or40A810 shared stimulus leaf is unavailable."));
        default: return {E::Unsupported, false, TEXT("An unrepresented acquisition effect was requested.")};
        }
    }
};

// Temporary operation lease, not another mode owner. Native clock reads do
// not call back, while host source/clock providers may replace this request.
ARedFactionBrowserCharacter::FOriginalAICanonicalWriteLease::FOriginalAICanonicalWriteLease(
    const ARedFactionBrowserCharacter& Body)
    : World(Body.GetWorld()), Level(Body.GetDecodedBurnLevelActor()), PanicOwner(Body.OriginalAIPanicState),
      Life(Body.OriginalAIPanicLifeSerial), SelectedLife(Body.NativeSelectedWeaponLifeSerial),
      Directive(Body.PreviewEnemyOriginalDirectiveRevision), ValuesRevision(Body.PreviewEnemyOriginalModeValuesRevision),
      SourceUid(Body.PreviewEnemySourceEntityUid)
{
    if (Level.IsValid())
    {
        Generation = Level->GetImportedLevelGeneration();
        Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
    }
}

bool ARedFactionBrowserCharacter::FOriginalAICanonicalWriteLease::LocalCurrent(
    const ARedFactionBrowserCharacter& Body) const
{
    const auto* CapturedWorld = World.Get();
    const auto* CapturedLevel = Level.Get();
    return Body.HasAuthority() && Body.GetNetMode() != NM_Client &&
        Body.AIPipeline == ERedFactionAIPipeline::Original && Body.bPreviewEnemy &&
        Body.bPreviewEnemyHasOriginalSourceEntity && !Body.bRuntimeMemoryReleased && !Body.IsActorBeingDestroyed() &&
        !Body.bMultiplayerCorpsePresentation && Body.PreviewEnemySourceEntityUid == SourceUid &&
        Body.OriginalAIPanicState.Get() == PanicOwner.Get() && Body.OriginalAIPanicLifeSerial == Life &&
        Body.NativeSelectedWeaponLifeSerial == SelectedLife && Body.PreviewEnemyOriginalDirectiveRevision == Directive &&
        Body.PreviewEnemyOriginalModeValuesRevision == ValuesRevision && IsValid(CapturedWorld) &&
        !CapturedWorld->bIsTearingDown && Body.GetWorld() == CapturedWorld && IsValid(CapturedLevel) &&
        CapturedLevel->GetWorld() == CapturedWorld && Body.GetDecodedBurnLevelActor() == CapturedLevel &&
        CapturedLevel->IsImportedRuntimeGeometryPublished() && CapturedLevel->GetImportedLevelGeneration() == Generation &&
        CapturedLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
        CapturedLevel->ResolveRuntimeCharacterForImportedEntity(SourceUid) == &Body;
}

bool ARedFactionBrowserCharacter::FOriginalAICanonicalWriteLease::Current(
    const ARedFactionBrowserCharacter& Body) const
{
    return LocalCurrent(Body) && Body.IsDecodedOriginalDropBodySourceCurrent() && LocalCurrent(Body);
}

void ARedFactionBrowserCharacter::FOriginalAICanonicalWriteLease::AcceptImmediateSelfWrite(
    const ARedFactionBrowserCharacter& Body)
{
    // Only used immediately after a non-callback prefix by the writer itself.
    Directive = Body.PreviewEnemyOriginalDirectiveRevision;
    ValuesRevision = Body.PreviewEnemyOriginalModeValuesRevision;
}

bool ARedFactionBrowserCharacter::FOriginalAICanonicalWriteLease::AcceptModeWrite(
    const ARedFactionBrowserCharacter& Body)
{
    FOriginalAICanonicalWriteLease Expected = *this;
    ++Expected.Directive;
    if (++Expected.ValuesRevision == 0) ++Expected.ValuesRevision;
    if (!Expected.Current(Body)) return false;
    *this = Expected;
    return true;
}

bool ARedFactionBrowserCharacter::FOriginalAICanonicalWriteLease::AcceptSecondaryWrite(
    const ARedFactionBrowserCharacter& Body)
{
    FOriginalAICanonicalWriteLease Expected = *this;
    if (++Expected.ValuesRevision == 0) ++Expected.ValuesRevision;
    if (!Expected.Current(Body)) return false;
    *this = Expected;
    return true;
}

void ARedFactionBrowserCharacter::AdvanceDecodedOriginalAIModeValuesRevision()
{
    ++PreviewEnemyOriginalModeValuesRevision;
    if (PreviewEnemyOriginalModeValuesRevision == 0) ++PreviewEnemyOriginalModeValuesRevision;
}

bool ARedFactionBrowserCharacter::ApplyDecodedOriginalAIModeWrite(
    const int32 Mode, const int32 Argument0, const int32 Argument1, FString& OutError)
{
    FOriginalAICanonicalWriteLease Lease(*this);
    if (!Lease.Current(*this))
    { OutError = TEXT("The native mode-writer body/source owner is unavailable."); return false; }
    const UGameInstance* Instance = GetGameInstance();
    const bool bMultiplayerOrSplit = GetNetMode() != NM_Standalone ||
        (Instance && Instance->GetLocalPlayers().Num() > 1);
    ++PreviewEnemyOriginalDirectiveRevision;
    AdvanceDecodedOriginalAIModeValuesRevision();
    if (bMultiplayerOrSplit) PreviewEnemyOriginalGotoOwnerFlagMask &= 0xF07FFFFFu;
    PreviewEnemyOriginalNumericAIMode = FRedFactionOriginalAIAuthoredMode::ResolveModeWriterValue(Mode, bMultiplayerOrSplit);
    bPreviewEnemyOriginalModeTimeKnown = false;
    bPreviewEnemyOriginalModeArgument0Known = false;
    bPreviewEnemyOriginalModeArgument1Known = false;
    Lease.AcceptImmediateSelfWrite(*this);
    //40A1B0: mask/mode are committed before reading6FC428, then +288,
    //+28C and+290. A failed host clock leaves that exact prefix intact.
    int32 Seconds = 0;
    const bool bAvailable = Lease.Level->TryReadNativeAISecondsTruncated(Seconds);
    if (!Lease.Current(*this))
    { OutError = TEXT("The native mode writer was superseded after its mode prefix."); return false; }
    if (!bAvailable)
    { OutError = TEXT("The native mode prefix committed without an available shared float-seconds clock."); return false; }
    PreviewEnemyOriginalModeTimeSeconds = Seconds;
    bPreviewEnemyOriginalModeTimeKnown = true;
    PreviewEnemyOriginalModeArgument0 = Argument0;
    bPreviewEnemyOriginalModeArgument0Known = true;
    PreviewEnemyOriginalModeArgument1 = Argument1;
    bPreviewEnemyOriginalModeArgument1Known = true;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::ApplyDecodedOriginalAISecondaryState(const int32 State, FString& OutError)
{
    if (AIPipeline != ERedFactionAIPipeline::Original || !bPreviewEnemyHasOriginalSourceEntity)
    {
        PreviewEnemyOriginalSecondaryNumericState = State;
        AdvanceDecodedOriginalAIModeValuesRevision();
        bPreviewEnemyOriginalSecondaryTimeKnown = false;
        OutError.Reset();
        return true; // existing compatibility state policy has no native clock claim
    }
    FOriginalAICanonicalWriteLease Lease(*this);
    if (!Lease.Current(*this))
    { OutError = TEXT("The native secondary-writer body/source owner is unavailable."); return false; }
    PreviewEnemyOriginalSecondaryNumericState = State;
    AdvanceDecodedOriginalAIModeValuesRevision();
    bPreviewEnemyOriginalSecondaryTimeKnown = false;
    Lease.AcceptImmediateSelfWrite(*this);
    //40A230 deliberately refreshes even a duplicate secondary value.
    int32 Seconds = 0;
    const bool bAvailable = Lease.Level->TryReadNativeAISecondsTruncated(Seconds);
    if (!Lease.Current(*this))
    { OutError = TEXT("The native secondary writer was superseded after its value prefix."); return false; }
    if (!bAvailable)
    { OutError = TEXT("The native secondary prefix committed without an available shared float-seconds clock."); return false; }
    PreviewEnemyOriginalSecondaryTimeSeconds = Seconds;
    bPreviewEnemyOriginalSecondaryTimeKnown = true;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::ReadDecodedOriginalAIMode10ProbeDeadline(bool& OutElapsed, FString& OutError) const
{
    const auto State = OriginalAIPanicState;
    if (!State)
    { OutError = TEXT("The native mode10 probe value owner is unavailable."); return false; }
    FOriginalAIPanicState::FRandomLease Lease;
    int32 Now = 0;
    if (!State->CaptureRandomLease(Lease, false) || !State->Clock(Now) || !State->IsRandomLeaseCurrent(Lease, false))
    { OutError = TEXT("The native mode10 probe clock/source owner is unavailable."); return false; }
    OutElapsed = FRedFactionNativeDeadline::Elapsed(Now, State->Mode10ProbeDeadline);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::ArmDecodedOriginalAIMode10ProbeDeadline(const int32 Milliseconds, FString& OutError)
{
    const auto State = OriginalAIPanicState;
    if (!State)
    { OutError = TEXT("The native mode10 probe value owner is unavailable."); return false; }
    FOriginalAIPanicState::FRandomLease Lease;
    int32 Now = 0;
    if (!State->CaptureRandomLease(Lease, false) || !State->Clock(Now) || !State->IsRandomLeaseCurrent(Lease, false))
    { OutError = TEXT("The native mode10 probe clock/source owner is unavailable."); return false; }
    State->Mode10ProbeDeadline = FRedFactionNativeDeadline::Arm(Now, Milliseconds);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::RestoreDecodedOriginalAISavedStateWithoutRoute(
    FOriginalAICanonicalWriteLease& Lease, int32& OutAppliedMode, FString& OutError,
    TFunctionRef<bool()> IsContextCurrent)
{
    const FRedFactionOriginalAISavedState Saved = PreviewEnemyOriginalSavedAIState;
    const auto Current = [this, &Lease, &IsContextCurrent]()
    {
        return Lease.Current(*this) && IsContextCurrent() && Lease.LocalCurrent(*this);
    };
    if (!Current())
    { OutError = TEXT("The native saved-state restoration context is unavailable."); return false; }
    int32 RestoredMode = PreviewEnemyOriginalNumericAIMode;
    int32 RestoredSecondary = PreviewEnemyOriginalSecondaryNumericState;
    const UGameInstance* Instance = GetGameInstance();
    const bool bMultiplayerOrSplit = GetNetMode() != NM_Standalone ||
        (Instance && Instance->GetLocalPlayers().Num() > 1);
    if (!Saved.RestoreWithoutRoute(bMultiplayerOrSplit, RestoredMode, RestoredSecondary))
    { OutError = TEXT("Native saved-state initialization or waypoint-list route admission is unavailable."); return false; }
    if (!Current())
    { OutError = TEXT("The native saved-state restoration was superseded before its mode write."); return false; }
    FString Diagnostic;
    const bool bModeComplete = ApplyDecodedOriginalAIModeWrite(RestoredMode, INDEX_NONE, INDEX_NONE, Diagnostic);
    if (!Lease.AcceptModeWrite(*this) || PreviewEnemyOriginalNumericAIMode != RestoredMode)
    { OutError = TEXT("The native saved-state restoration was superseded after its mode prefix."); return false; }
    OutAppliedMode = RestoredMode;
    if (!Current())
    { OutError = TEXT("The native saved-state context changed after its mode prefix."); return false; }
    bool bComplete = bModeComplete;
    OutError = bModeComplete ? FString() : Diagnostic;
    //40A2A0's missing-list savedmode4 writes mode2 only. It neither rewrites
    //secondary nor takes the ambient random/wait branch.
    if (Saved.NumericMode == 4) return bComplete;
    const bool bSecondaryComplete = ApplyDecodedOriginalAISecondaryState(RestoredSecondary, Diagnostic);
    if (!Lease.AcceptSecondaryWrite(*this) || PreviewEnemyOriginalSecondaryNumericState != RestoredSecondary)
    { OutError = TEXT("The native saved-state restoration was superseded after its secondary prefix."); return false; }
    if (!Current())
    { OutError = TEXT("The native saved-state context changed after its secondary prefix."); return false; }
    if (!bSecondaryComplete)
    {
        if (!OutError.IsEmpty()) OutError += TEXT(" ");
        OutError += Diagnostic;
        bComplete = false;
    }
    if (CharacterMetadata.bAmbientEntityClass && RestoredMode == 2)
    {
        const auto State = OriginalAIPanicState;
        float Choice = 0.0f;
        if (!State || !State->ReadUnitRandom(Choice) || !Current())
        { OutError = TEXT("Native restored-state ambient random/source ownership is unavailable."); return false; }
        if (Choice > 0.5f)
        {
            if (!OutError.IsEmpty()) OutError += TEXT(" ");
            OutError += TEXT("The native ambient route wait owner (inclusive0..2000ms) is unavailable.");
            return false;
        }
    }
    return bComplete;
}

struct ARedFactionBrowserCharacter::FOriginalAIImportedBirthContext
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<UGameInstance> Instance;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TSharedPtr<const FRedFactionNativeMissionImportLease> ImportLease;
    int64 Generation = INDEX_NONE;
    uint64 Publication = 0;
    int64 SourceUid = 0;
    uint64 Life = 0;
    uint64 SelectedLife = 0;
    uint64 ConstructorModeValuesRevision = 0;
    int32 ConstructorSeconds = 0;
    bool bConstructorTimeKnown = false;
    FString ClockDiagnostic;

    bool LocalCurrent(const ARedFactionBrowserCharacter& Body) const
    {
        return Body.ImportedOriginalAIBirth.Get() == this && !Body.OriginalAIPanicState &&
            Body.HasAuthority() && Body.GetNetMode() != NM_Client &&
            !Body.bRuntimeMemoryReleased && !Body.IsActorBeingDestroyed() && !Body.bMultiplayerCorpsePresentation &&
            Body.AIPipeline == ERedFactionAIPipeline::Original && Body.bPreviewEnemyHasOriginalSourceEntity &&
            Body.PreviewEnemySourceEntityUid == SourceUid && Body.OriginalAIPanicLifeSerial == Life &&
            Body.NativeSelectedWeaponLifeSerial == SelectedLife && World.IsValid() && !World->bIsTearingDown &&
            Body.GetWorld() == World.Get() && Instance.IsValid() && Body.GetGameInstance() == Instance.Get() &&
            World->GetGameInstance() == Instance.Get() && Level.IsValid() && !Level->IsActorBeingDestroyed() &&
            Level->GetWorld() == World.Get() && Body.GetDecodedBurnLevelActor() == Level.Get() &&
            Level->GetImportedLevelGeneration() == Generation &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == Publication && Level->IsImportedRuntimeGeometryPublished();
    }

    bool PublishedLocalCurrent(const ARedFactionBrowserCharacter& Body) const
    {
        const auto Published = Body.OriginalAIPanicState;
        return Published && !Published->bRetired && Body.ImportedOriginalAIBirth.Get() == this &&
            Published->Owner.Get() == &Body && Published->SourceUid == SourceUid &&
            Published->LifeToken == Life + 1 && Body.OriginalAIPanicLifeSerial == Published->LifeToken &&
            Body.NativeSelectedWeaponLifeSerial == SelectedLife && Body.PreviewEnemySourceEntityUid == SourceUid &&
            Published->BirthWorld == World && Published->BirthLevel == Level &&
            Published->BirthGeneration == Generation && Published->BirthPublication == Publication &&
            World.IsValid() && !World->bIsTearingDown && Body.GetWorld() == World.Get() &&
            Instance.IsValid() && Body.GetGameInstance() == Instance.Get() && World->GetGameInstance() == Instance.Get() &&
            Level.IsValid() && !Level->IsActorBeingDestroyed() && Body.GetDecodedBurnLevelActor() == Level.Get() &&
            Level->GetWorld() == World.Get() && Level->GetImportedLevelGeneration() == Generation &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == Publication && Level->IsImportedRuntimeGeometryPublished() &&
            Level->ResolveRuntimeCharacterForImportedEntity(SourceUid) == &Body &&
            Body.HasAuthority() && Body.GetNetMode() != NM_Client && Body.AIPipeline == ERedFactionAIPipeline::Original &&
            Body.bPreviewEnemyHasOriginalSourceEntity && !Body.IsActorBeingDestroyed() &&
            !Body.bRuntimeMemoryReleased && !Body.bMultiplayerCorpsePresentation;
    }

    bool PublishedCurrent(const ARedFactionBrowserCharacter& Body) const
    {
        const auto Published = Body.OriginalAIPanicState;
        TSharedPtr<const FRedFactionNativeMissionImportLease> CurrentLease;
        FString Error;
        return PublishedLocalCurrent(Body) && Level->CaptureNativeAIImportedBirthLease(CurrentLease, Error) &&
            CurrentLease.Get() == ImportLease.Get() && Body.OriginalAIPanicState.Get() == Published.Get() &&
            PublishedLocalCurrent(Body) && Published->IsCurrent(false) &&
            Body.OriginalAIPanicState.Get() == Published.Get() &&
            PublishedLocalCurrent(Body);
    }

    bool Current(const ARedFactionBrowserCharacter& Body) const
    {
        TSharedPtr<const FRedFactionNativeMissionImportLease> CurrentLease;
        FString Error;
        return LocalCurrent(Body) && Level->CaptureNativeAIImportedBirthLease(CurrentLease, Error) &&
            CurrentLease.Get() == ImportLease.Get() && LocalCurrent(Body);
    }
};

ERedFactionOriginalAIImportedBirthOutcome ARedFactionBrowserCharacter::PrepareDecodedOriginalAIImportedBirth(
    ARedFactionImportedLevelActor* SourceLevel, const int64 Generation, FString& OutError)
{
    using EOutcome = ERedFactionOriginalAIImportedBirthOutcome;
    const auto Prior = ImportedOriginalAIBirth;
    if (Prior)
    {
        const bool bCurrent = Prior->Level.Get() == SourceLevel && Prior->Generation == Generation && Prior->Current(*this);
        if (!Prior->LocalCurrent(*this))
        { OutError = TEXT("The pending imported AI constructor owner was replaced."); return EOutcome::OwnerChanged; }
        if (bCurrent) { OutError.Reset(); return EOutcome::Prepared; }
        OutError = TEXT("The pending imported AI constructor source is unavailable; its original phase was retained.");
        return EOutcome::OwnerUnavailable;
    }
    if (OriginalAIPanicState)
    { OutError = TEXT("An admitted AI value owner cannot be replaced by an imported-constructor preparation."); return EOutcome::OwnerChanged; }
    const TWeakObjectPtr<UWorld> BirthWorld = GetWorld();
    const TWeakObjectPtr<UGameInstance> BirthInstance = GetGameInstance();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> BirthLevel = SourceLevel;
    const uint64 Life = OriginalAIPanicLifeSerial;
    const uint64 SelectedLife = NativeSelectedWeaponLifeSerial;
    const uint64 ValuesRevision = PreviewEnemyOriginalModeValuesRevision;
    const int64 Uid = PreviewEnemySourceEntityUid;
    const uint64 Publication = BirthLevel.IsValid() ? BirthLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const auto LocalCurrent = [&]()
    {
        return ImportedOriginalAIBirth.Get() == Prior.Get() && !OriginalAIPanicState &&
            HasAuthority() && GetNetMode() != NM_Client && bPreviewEnemy && bPreviewEnemyHasOriginalSourceEntity &&
            AIPipeline == ERedFactionAIPipeline::Original && !bRuntimeMemoryReleased && !IsActorBeingDestroyed() &&
            !bMultiplayerCorpsePresentation && PreviewEnemySourceEntityUid == Uid &&
            OriginalAIPanicLifeSerial == Life && NativeSelectedWeaponLifeSerial == SelectedLife &&
            BirthWorld.IsValid() && !BirthWorld->bIsTearingDown && GetWorld() == BirthWorld.Get() &&
            BirthInstance.IsValid() && GetGameInstance() == BirthInstance.Get() && BirthWorld->GetGameInstance() == BirthInstance.Get() &&
            BirthLevel.IsValid() && !BirthLevel->IsActorBeingDestroyed() && BirthLevel->GetWorld() == BirthWorld.Get() &&
            GetDecodedBurnLevelActor() == BirthLevel.Get() && BirthLevel->IsImportedRuntimeGeometryPublished() &&
            Generation > 0 && BirthLevel->GetImportedLevelGeneration() == Generation &&
            BirthLevel->GetImportedRuntimeGeometryPublicationEpoch() == Publication;
    };
    if (!LocalCurrent())
    { OutError = TEXT("The imported AI constructor requires its live authored source body and committed level."); return EOutcome::OwnerUnavailable; }
    TSharedPtr<const FRedFactionNativeMissionImportLease> ImportLease;
    const bool bCaptured = SourceLevel->CaptureNativeAIImportedBirthLease(ImportLease, OutError);
    if (!LocalCurrent())
    { OutError = TEXT("The imported AI birth owner changed during constructor source capture."); return EOutcome::OwnerChanged; }
    if (!bCaptured) return EOutcome::OwnerUnavailable;
    const auto Pending = MakeShared<FOriginalAIImportedBirthContext>();
    Pending->World = BirthWorld; Pending->Instance = BirthInstance; Pending->Level = BirthLevel; Pending->ImportLease = ImportLease;
    Pending->Generation = Generation; Pending->Publication = Publication; Pending->SourceUid = Uid;
    Pending->Life = Life; Pending->SelectedLife = SelectedLife; Pending->ConstructorModeValuesRevision = ValuesRevision;
    Pending->bConstructorTimeKnown = SourceLevel->TryReadImportedAIConstructorSecondsTruncated(
        ImportLease, Pending->ConstructorSeconds, Pending->ClockDiagnostic);
    TSharedPtr<const FRedFactionNativeMissionImportLease> FinalLease;
    const bool bLeaseCurrent = LocalCurrent() && SourceLevel->CaptureNativeAIImportedBirthLease(FinalLease, OutError);
    if (!LocalCurrent())
    { OutError = TEXT("The imported AI birth owner changed during constructor clock capture."); return EOutcome::OwnerChanged; }
    if (!bLeaseCurrent || FinalLease.Get() != ImportLease.Get()) return EOutcome::OwnerUnavailable;
    ImportedOriginalAIBirth = Pending;
    OutError.Reset(); return EOutcome::Prepared;
}

ERedFactionOriginalAIImportedBirthOutcome ARedFactionBrowserCharacter::FinalizeDecodedOriginalAIImportedBirth(FString& OutError)
{
    using EOutcome = ERedFactionOriginalAIImportedBirthOutcome;
    const auto Pending = ImportedOriginalAIBirth;
    if (!Pending)
    { OutError = TEXT("The authored AI has no prepared imported-constructor context."); return EOutcome::OwnerChanged; }
    if (!Pending->PublishedLocalCurrent(*this))
    {
        if (!Pending->LocalCurrent(*this))
        { OutError = TEXT("The authored AI constructor owner was replaced before finalization."); return EOutcome::OwnerChanged; }
        if (!Pending->Current(*this))
        {
            // Registration/source callbacks may finish this same constructor.
            // Recognize that exact publication instead of treating it as a
            // replacement or replaying its resources and deadlines.
            if (!Pending->PublishedLocalCurrent(*this))
            {
                OutError = TEXT("The authored AI constructor source is unavailable before owner initialization.");
                return Pending->LocalCurrent(*this) ? EOutcome::OwnerUnavailable : EOutcome::OwnerChanged;
            }
        }
        // A single attempt per caller phase. The Controller retains the batch
        // and retries stable pending owners; a canonical callback is never a
        // lifetime change or a reason to roll back its committed tuple.
        if (!Pending->PublishedLocalCurrent(*this)) InitializeOriginalAIPanicOwner();
    }
    if (Pending->PublishedLocalCurrent(*this))
    {
        if (!Pending->PublishedCurrent(*this))
        {
            OutError = TEXT("The published imported AI birth source is unavailable; its committed owner was retained.");
            return Pending->PublishedLocalCurrent(*this) ? EOutcome::OwnerUnavailable : EOutcome::OwnerChanged;
        }
        // Keep immutable provenance until genuine source reconstruction. This
        // makes repeated readiness/finalization calls idempotent without any
        // constructor clock, deadline or resource initialization replay.
        OutError = Pending->ClockDiagnostic;
        return Pending->bConstructorTimeKnown ? EOutcome::Ready : EOutcome::ConstructorTimeUnavailable;
    }
    OutError = TEXT("The authored AI value owner is still pending before startup events; its canonical prefixes were retained.");
    return Pending->LocalCurrent(*this) ? EOutcome::OwnerUnavailable : EOutcome::OwnerChanged;
}

bool ARedFactionBrowserCharacter::IsDecodedOriginalAIImportedBirthReady() const
{
    const auto Pending = ImportedOriginalAIBirth;
    return Pending && Pending->PublishedCurrent(*this);
}

bool ARedFactionBrowserCharacter::IsDecodedOriginalAIImportedBirthLocallyReady(
    const TSharedPtr<const FOriginalAIImportedBirthContext>& Expected) const
{
    const auto Held = Expected;
    return Held && ImportedOriginalAIBirth.Get() == Held.Get() && Held->PublishedLocalCurrent(*this);
}

bool ARedFactionBrowserCharacter::SetDecodedOriginalAIImportedStartupSuppressed(
    const TSharedPtr<const FOriginalAIImportedBirthContext>& Expected, const bool bSuppressed, FString& OutError)
{
    const auto HeldExpected = Expected;
    if (!HeldExpected)
    { OutError = TEXT("Imported AI startup suppression requires its captured constructor context."); return false; }
    const auto PhaseCurrent = [&]()
    {
        return ImportedOriginalAIBirth.Get() == HeldExpected.Get() &&
            (HeldExpected->LocalCurrent(*this) || HeldExpected->PublishedLocalCurrent(*this));
    };
    if (bSuppressed)
    {
        if (!PhaseCurrent())
        { OutError = TEXT("The imported AI startup body changed before suppression."); return false; }
        if (ImportedAIStartupSuppressionOwner.Get() == HeldExpected.Get() && bPreviewWorldPaused)
        { OutError.Reset(); return true; }
        ImportedAIStartupSuppressionOwner = HeldExpected;
        SetPreviewActivitySuppressed(true);
        if (ImportedAIStartupSuppressionOwner.Get() != HeldExpected.Get() || !PhaseCurrent())
        { OutError = TEXT("The imported AI startup suppression was superseded during host tick callbacks."); return false; }
    }
    else
    {
        if (ImportedAIStartupSuppressionOwner.Get() != HeldExpected.Get())
        { OutError = TEXT("An old imported AI startup context cannot release another suppression owner."); return false; }
        const auto ContextBeforeRelease = ImportedOriginalAIBirth;
        // Revoke this channel before callbacks, so a nested new phase can own
        // its own suppression without an old release clearing it afterward.
        ImportedAIStartupSuppressionOwner.Reset();
        SetPreviewActivitySuppressed(bRequestedPreviewWorldPaused || bMissionInactive || ImportedAIStartupSuppressionOwner.IsValid());
        if (ImportedAIStartupSuppressionOwner || ImportedOriginalAIBirth.Get() != ContextBeforeRelease.Get())
        { OutError = TEXT("A newer imported AI startup phase was retained during suppression release."); return false; }
    }
    OutError.Reset(); return true;
}

bool ARedFactionBrowserCharacter::ReleaseDecodedOriginalAIImportedStartupSuppressionForReconstruction()
{
    const auto Suppression = ImportedAIStartupSuppressionOwner;
    if (!Suppression) return true;
    const auto Context = ImportedOriginalAIBirth;
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const uint64 Life = OriginalAIPanicLifeSerial;
    const uint64 SelectedLife = NativeSelectedWeaponLifeSerial;
    const int64 SourceUid = PreviewEnemySourceEntityUid;
    const bool bWasReleased = bRuntimeMemoryReleased;
    const bool bWasDestroying = IsActorBeingDestroyed();
    FString Error;
    SetDecodedOriginalAIImportedStartupSuppressed(Suppression, false, Error);
    return !ImportedAIStartupSuppressionOwner && ImportedOriginalAIBirth.Get() == Context.Get() &&
        GetWorld() == World.Get() &&
        OriginalAIPanicLifeSerial == Life && NativeSelectedWeaponLifeSerial == SelectedLife &&
        PreviewEnemySourceEntityUid == SourceUid && bRuntimeMemoryReleased == bWasReleased && IsActorBeingDestroyed() == bWasDestroying;
}

void ARedFactionBrowserCharacter::InitializeOriginalAIPanicOwner()
{
    const auto PriorState = OriginalAIPanicState;
    const auto PriorConstructor = PendingOriginalAIConstructorOperands;
    const auto ImportedBirth = ImportedOriginalAIBirth;
    const auto EntryPipeline = AIPipeline;
    const uint64 EntryLife = OriginalAIPanicLifeSerial, EntrySelectedLife = NativeSelectedWeaponLifeSerial;
    const int64 EntryUid = PreviewEnemySourceEntityUid;
    const auto EntryCurrent = [&]()
    {
        return OriginalAIPanicState.Get() == PriorState.Get() && PendingOriginalAIConstructorOperands.Get() == PriorConstructor.Get() &&
            ImportedOriginalAIBirth.Get() == ImportedBirth.Get() && AIPipeline == EntryPipeline &&
            OriginalAIPanicLifeSerial == EntryLife && NativeSelectedWeaponLifeSerial == EntrySelectedLife &&
            PreviewEnemySourceEntityUid == EntryUid;
    };
    const auto EntryNetMode = GetNetMode();
    if (!EntryCurrent() || (EntryPipeline == ERedFactionAIPipeline::Original && (!HasAuthority() || EntryNetMode == NM_Client))) return;
    if (PriorConstructor && PriorConstructor->bInitializationInProgress) return;
    TSharedPtr<FOriginalAIConstructorOperands> HeldConstructorOperands;
    TUniquePtr<TGuardValue<bool>> ConstructorBusy;
    if (ImportedBirth && !ImportedBirth->LocalCurrent(*this)) return;
    if (!EntryCurrent()) return;
    ResetOriginalAIPanicOwner(true);
    if (!HasAuthority() || !bPreviewEnemy || !bPreviewEnemyHasOriginalSourceEntity ||
        bMultiplayerCorpsePresentation || bRuntimeMemoryReleased || IsActorBeingDestroyed()) return;
    auto* WorldOwner = URedFactionBurnWorldSubsystem::Find(this);
    if (!WorldOwner) return;
    const auto State = MakeShared<FOriginalAIPanicState>();
    State->Owner = this;
    State->SourceUid = PreviewEnemySourceEntityUid;
    const uint64 InitialLifeSerial = OriginalAIPanicLifeSerial;
    const uint64 InitialDirective = PreviewEnemyOriginalDirectiveRevision;
    const uint64 InitialModeValuesRevision = PreviewEnemyOriginalModeValuesRevision;
    const TWeakObjectPtr<UWorld> InitialWorld = GetWorld();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> InitialLevel = GetDecodedBurnLevelActor();
    if (!InitialWorld.IsValid() || InitialWorld->bIsTearingDown || !InitialLevel.IsValid()) return;
    const int64 InitialGeneration = InitialLevel->GetImportedLevelGeneration();
    const uint64 InitialPublication = InitialLevel->GetImportedRuntimeGeometryPublicationEpoch();
    State->BirthWorld = InitialWorld;
    State->BirthLevel = InitialLevel;
    State->BirthGeneration = InitialGeneration;
    State->BirthPublication = InitialPublication;
    const auto IsBirthCurrent = [this, &State, ImportedBirth, InitialLifeSerial, InitialDirective, InitialModeValuesRevision,
        InitialWorld, InitialLevel, InitialGeneration, InitialPublication]()
    {
        return !OriginalAIPanicState.IsValid() && OriginalAIPanicLifeSerial == InitialLifeSerial &&
            ImportedOriginalAIBirth.Get() == ImportedBirth.Get() && (!ImportedBirth || ImportedBirth->LocalCurrent(*this)) &&
            PreviewEnemyOriginalDirectiveRevision == InitialDirective && PreviewEnemyOriginalModeValuesRevision == InitialModeValuesRevision &&
            PreviewEnemySourceEntityUid == State->SourceUid &&
            !bRuntimeMemoryReleased && !IsActorBeingDestroyed() && !bMultiplayerCorpsePresentation &&
            InitialWorld.IsValid() && !InitialWorld->bIsTearingDown && GetWorld() == InitialWorld.Get() &&
            InitialLevel.IsValid() && InitialLevel->GetWorld() == InitialWorld.Get() &&
            GetDecodedBurnLevelActor() == InitialLevel.Get() && InitialLevel->IsImportedRuntimeGeometryPublished() &&
            InitialLevel->GetImportedLevelGeneration() == InitialGeneration &&
            InitialLevel->GetImportedRuntimeGeometryPublicationEpoch() == InitialPublication &&
            InitialLevel->ResolveRuntimeCharacterForImportedEntity(State->SourceUid) == this;
    };
    if (!IsBirthCurrent() ||
        !GetDecodedOriginalAIInitializationDimensions(State->MovementRadiusRF, State->MovementHeightRF)) return;
    if (AIPipeline == ERedFactionAIPipeline::Original &&
        (!IsDecodedOriginalDropBodySourceCurrent() || !IsBirthCurrent())) return;
    if (!WorldOwner->GetOriginalAILateralOffset(this, State->Lateral) || !IsBirthCurrent()) return;
    FString NativeRouteError;
    if (!State->Route.InitializeNativeValues(InitialLifeSerial + 1, State->Lateral,
        INDEX_NONE, INDEX_NONE, State->MovementRadiusRF, State->MovementHeightRF, NativeRouteError) || !IsBirthCurrent()) return;
    int32 NativeBirthNow = 0;
    if (AIPipeline == ERedFactionAIPipeline::Original)
    {
        auto Operands = PendingOriginalAIConstructorOperands;
        if (Operands && !Operands->LocalCurrent(*this))
        {
            if (PendingOriginalAIConstructorOperands.Get() != Operands.Get() || OriginalAIPanicState) return;
            // A temporarily unavailable World/source query is not a new
            // constructor and cannot discard an already consumed RNG cell.
            if (Operands->PureBodyTagsCurrent(*this)) return;
            PendingOriginalAIConstructorOperands.Reset(); Operands.Reset();
        }
        if (!Operands)
        {
            Operands = MakeShared<FOriginalAIConstructorOperands>();
            Operands->World = InitialWorld; Operands->Level = InitialLevel; Operands->ImportedBirth = ImportedBirth;
            Operands->VisualSource = LoadedVisualMeshSourceIdentity;
            Operands->Life = InitialLifeSerial; Operands->SelectedLife = NativeSelectedWeaponLifeSerial;
            Operands->ConstructorModeValuesRevision = InitialModeValuesRevision;
            Operands->SourceUid = State->SourceUid; Operands->Generation = InitialGeneration; Operands->Publication = InitialPublication;
            PendingOriginalAIConstructorOperands = Operands;
        }
        if (!Operands->LocalCurrent(*this) || !IsBirthCurrent()) return;
        HeldConstructorOperands = Operands;
        ConstructorBusy = MakeUnique<TGuardValue<bool>>(HeldConstructorOperands->bInitializationInProgress, true);
        if (!Operands->bBodyConstructorClaimed)
        {
            uint64 CommonIdentity = 0;
            if (!WorldOwner->CaptureCommonBodyIdentity(this, CommonIdentity) || !CommonIdentity ||
                !Operands->LocalCurrent(*this) || !IsBirthCurrent()) return;
            const bool NewBody = NativeOriginalIdleVariationRegistry.Get() != WorldOwner ||
                NativeOriginalIdleVariationBodyIdentity != CommonIdentity;
            if (NewBody)
            {
                NativeOriginalIdleVariationRegistry = WorldOwner;
                NativeOriginalIdleVariationBodyIdentity = CommonIdentity;
                NativeOriginalIdleVariationDeadline = -1;
                bNativeOriginalIdleVariationDeadlineKnown = false;
            }
            Operands->BodyRegistry = WorldOwner; Operands->CommonIdentity = CommonIdentity;
            //4811C0 RFL options can only OR2/4; constructor option1 is known
            //clear. Unknown runtime constructor flags do not imply this path.
            Operands->bCaptureBodyTimer = NewBody && ImportedBirth.IsValid();
            Operands->bBodyConstructorClaimed = true;
        }
        uint64 StillCommonIdentity = 0;
        if (!WorldOwner->CaptureCommonBodyIdentity(this, StillCommonIdentity) ||
            !Operands->LocalCurrent(*this) || !IsBirthCurrent()) return;
        if (StillCommonIdentity != Operands->CommonIdentity)
        {
            if (PendingOriginalAIConstructorOperands.Get() == Operands.Get()) PendingOriginalAIConstructorOperands.Reset();
            bNativeOriginalIdleVariationDeadlineKnown = false;
            return;
        }
        //4033C0 arms+23C before+4E4. Capture the explicit host constructor
        //clock once before resource/speech callbacks; retries must not rewrite
        //this in-flight AI owner's birth timer with a later sample.
        if (!Operands->bNowKnown)
        {
            int32 Now = 0;
            const bool Ready = WorldOwner->GetNativeSimulationMilliseconds(Now);
            if (Ready && FRedFactionNativeDeadline::IsValidNow(Now) &&
                PendingOriginalAIConstructorOperands.Get() == Operands.Get() &&
                OriginalAIPanicLifeSerial == InitialLifeSerial && !OriginalAIPanicState &&
                NativeSelectedWeaponLifeSerial == Operands->SelectedLife &&
                PreviewEnemySourceEntityUid == Operands->SourceUid && !Operands->bNowKnown)
            { Operands->NativeNow = Now; Operands->bNowKnown = true; }
            if (!Ready || !Operands->bNowKnown || !Operands->LocalCurrent(*this) || !IsBirthCurrent()) return;
        }
        NativeBirthNow = Operands->NativeNow;
        if (!Operands->bRandomKnown)
        {
            uint32 Draw = 0; FString RandomError;
            const bool Ready = TryReadRedFactionNativeRandom15(this, Draw, RandomError);
            // Claim the successful consumed draw before any later provider
            // fence can reenter/retry this exact constructor.
            if (Ready && PendingOriginalAIConstructorOperands.Get() == Operands.Get() &&
                OriginalAIPanicLifeSerial == InitialLifeSerial && !OriginalAIPanicState &&
                NativeSelectedWeaponLifeSerial == Operands->SelectedLife &&
                PreviewEnemySourceEntityUid == Operands->SourceUid && !Operands->bRandomKnown)
            { Operands->Random15 = Draw; Operands->bRandomKnown = true; }
            if (!Ready || !Operands->LocalCurrent(*this) || !IsBirthCurrent()) return;
        }
        if (Operands->bCaptureBodyTimer && !Operands->bBodyDelayKnown)
        {
            int32 Delay = 0; FString RandomError;
            const bool Ready = TryReadRedFactionNativeRandomInclusiveInt32(this, 5000, 30000, Delay, RandomError);
            if (Ready && PendingOriginalAIConstructorOperands.Get() == Operands.Get() &&
                OriginalAIPanicLifeSerial == InitialLifeSerial && !OriginalAIPanicState &&
                NativeSelectedWeaponLifeSerial == Operands->SelectedLife && PreviewEnemySourceEntityUid == Operands->SourceUid &&
                NativeOriginalIdleVariationRegistry.Get() == Operands->BodyRegistry.Get() &&
                NativeOriginalIdleVariationBodyIdentity == Operands->CommonIdentity && !Operands->bBodyDelayKnown)
            { Operands->BodyDelayMilliseconds = Delay; Operands->bBodyDelayKnown = true; }
            if (!Ready || !Operands->LocalCurrent(*this) || !IsBirthCurrent()) return;
        }
        if (Operands->bCaptureBodyTimer)
        {
            if (NativeOriginalIdleVariationRegistry.Get() != Operands->BodyRegistry.Get() ||
                NativeOriginalIdleVariationBodyIdentity != Operands->CommonIdentity) return;
            NativeOriginalIdleVariationDeadline = FRedFactionNativeDeadline::Arm(NativeBirthNow, Operands->BodyDelayMilliseconds);
            bNativeOriginalIdleVariationDeadlineKnown = true;
        }
        State->Mode2HummingDeadline4D8 = FRedFactionNativeDeadline::Arm(NativeBirthNow,
            static_cast<int32>(Operands->Random15 % 30000u) + 60000);
        State->PickupRecoveryDeadline = FRedFactionNativeDeadline::Arm(NativeBirthNow, 0);
        State->AlarmDeadline = FRedFactionNativeDeadline::Arm(NativeBirthNow, 0);
        State->bAlarmDeadlineKnown = true;
        ++State->AlarmDeadlineRevision;
        State->TargetAcquisitionDeadline294 = FRedFactionNativeDeadline::Arm(NativeBirthNow, 0);
        State->bTargetAcquisitionDeadlineKnown = true;
        State->Mode10ProbeDeadline = FRedFactionNativeDeadline::Arm(NativeBirthNow, 0);
        FString ResourceError;
        if (!PrepareDecodedOriginalWeaponResources(ResourceError))
        {
            UE_LOG(LogTemp, Warning, TEXT("Original weapon resources are unavailable for %s: %s"),
                *GetName(), *ResourceError);
        }
        if (!State->InitializeMovement())
            UE_LOG(LogTemp, Warning, TEXT("Original movement is unavailable for %s: %s"),
                *GetName(), *State->MovementError);
        //4033C0 arms AI+4E4 once at AI birth. Ignition, mode changes and
        // graph retries do not rearm it. The shared entity voice has its own
        // lifetime and must not depend on persona/audio resource readiness.
        FString SpeechError;
        if (!InitializeDecodedEntitySpeechCadence(State->SpeechCadence, NativeBirthNow, SpeechError))
        {
            UE_LOG(LogTemp, Verbose, TEXT("Original AI speech birth is unavailable for %s: %s"),
                *GetName(), *SpeechError);
            return;
        }
    }
    int32 NativeModeBirthSeconds = 0;
    bool bNativeModeBirthTimeKnown = false;
    if (AIPipeline == ERedFactionAIPipeline::Original && IsBirthCurrent())
    {
        if (ImportedBirth)
        {
            if (!ImportedBirth->Current(*this) || !IsBirthCurrent()) return;
            // This snapshot was captured before the RFL reset. Resource and
            // speech retries must never replace it with the runtime clock.
            bNativeModeBirthTimeKnown = ImportedBirth->bConstructorTimeKnown;
            if (bNativeModeBirthTimeKnown) NativeModeBirthSeconds = ImportedBirth->ConstructorSeconds;
        }
        else bNativeModeBirthTimeKnown = InitialLevel->TryReadNativeAISecondsTruncated(NativeModeBirthSeconds);
    }
    // CPU resource acquisition can invalidate this source or create a newer
    // owner through host callbacks. Never publish over that replacement.
    if (!IsBirthCurrent() ||
        (AIPipeline == ERedFactionAIPipeline::Original && !IsDecodedOriginalDropBodySourceCurrent()) ||
        !IsBirthCurrent()) return;
    if (HeldConstructorOperands)
    {
        uint64 FinalCommonIdentity = 0;
        const bool Available = WorldOwner->CaptureCommonBodyIdentity(this, FinalCommonIdentity);
        if (!Available || !IsBirthCurrent()) return;
        if (FinalCommonIdentity != HeldConstructorOperands->CommonIdentity)
        {
            if (PendingOriginalAIConstructorOperands.Get() == HeldConstructorOperands.Get()) PendingOriginalAIConstructorOperands.Reset();
            bNativeOriginalIdleVariationDeadlineKnown = false;
            return;
        }
    }
    const uint64 ConstructorModeRevision = ImportedBirth ? ImportedBirth->ConstructorModeValuesRevision :
        (HeldConstructorOperands ? HeldConstructorOperands->ConstructorModeValuesRevision : InitialModeValuesRevision);
    if (PreviewEnemyOriginalModeValuesRevision == ConstructorModeRevision)
    {
        if (bNativeModeBirthTimeKnown)
        {
            PreviewEnemyOriginalModeTimeSeconds = NativeModeBirthSeconds;
            bPreviewEnemyOriginalModeTimeKnown = true;
        }
        else bPreviewEnemyOriginalModeTimeKnown = false;
        //4033C0 does not prove initial args or secondary-time values. A
        //canonical write since Prepare owns the entire tuple instead.
        bPreviewEnemyOriginalModeArgument0Known = false;
        bPreviewEnemyOriginalModeArgument1Known = false;
        bPreviewEnemyOriginalSecondaryTimeKnown = false;
        AdvanceDecodedOriginalAIModeValuesRevision();
    }
    State->LifeToken = ++OriginalAIPanicLifeSerial;
    OriginalAIPanicState = State;
    PendingOriginalAIConstructorOperands.Reset();
    // Finalize acknowledges this exact constructor context after registration.
    // Reentrant publication during Register must remain recognizable there.
}

void ARedFactionBrowserCharacter::ResetOriginalAIPanicOwner(const bool bPreserveConstructorOperands)
{
    if (!bPreserveConstructorOperands || OriginalAIPanicState) PendingOriginalAIConstructorOperands.Reset();
    //A genuine native AI value-owner change clears host interruption metadata;
    //provider recovery alone must not skip a committed mode10 probe phase.
    bOriginalAIAlarmOperationInterrupted = false;
    OriginalAIAlarmInterruptedDirective = 0;
    OriginalAIAlarmLastDiagnostic.Reset();
    if (OriginalAIPanicState) OriginalAIPanicState->RetireBinding();
    OriginalAIPanicState.Reset();
}

bool ARedFactionBrowserCharacter::RefreshDecodedOriginalAIIdleVariantCooldown(FString& OutError)
{
    if (AIPipeline != ERedFactionAIPipeline::Original || !bPreviewEnemyHasOriginalSourceEntity)
    {
        // Existing source-free/Unreal presentation policy has no native AI owner.
        IdleVariantCooldownSeconds = FMath::RandRange(30000, 60000) / 1000.0f;
        OutError.Reset();
        return true;
    }
    const TWeakObjectPtr<UWorld> World = GetWorld();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevel = GetDecodedBurnLevelActor();
    const uint64 Life = OriginalAIPanicLifeSerial;
    const uint64 SelectedLife = NativeSelectedWeaponLifeSerial;
    const uint64 Directive = PreviewEnemyOriginalDirectiveRevision;
    const int64 Uid = PreviewEnemySourceEntityUid;
    const int64 Generation = SourceLevel.IsValid() ? SourceLevel->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 Publication = SourceLevel.IsValid() ? SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const auto LocalCurrent = [this, World, SourceLevel, Life, SelectedLife, Directive, Uid, Generation, Publication]()
    {
        const auto* CapturedWorld = World.Get();
        const auto* LevelActor = SourceLevel.Get();
        return HasAuthority() && !bRuntimeMemoryReleased && !IsActorBeingDestroyed() &&
            !bMultiplayerCorpsePresentation && AIPipeline == ERedFactionAIPipeline::Original &&
            bPreviewEnemyHasOriginalSourceEntity && PreviewEnemySourceEntityUid == Uid &&
            OriginalAIPanicLifeSerial == Life && NativeSelectedWeaponLifeSerial == SelectedLife &&
            PreviewEnemyOriginalDirectiveRevision == Directive && IsValid(CapturedWorld) &&
            !CapturedWorld->bIsTearingDown && GetWorld() == CapturedWorld && IsValid(LevelActor) &&
            LevelActor->GetWorld() == CapturedWorld && GetDecodedBurnLevelActor() == LevelActor &&
            LevelActor->IsImportedRuntimeGeometryPublished() && LevelActor->GetImportedLevelGeneration() == Generation &&
            LevelActor->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            LevelActor->ResolveRuntimeCharacterForImportedEntity(Uid) == this;
    };
    const auto Current = [this, &LocalCurrent]()
    {
        return LocalCurrent() && IsDecodedOriginalDropBodySourceCurrent() && LocalCurrent();
    };
    if (!Current())
    { OutError = TEXT("The native idle-refresh body/source owner is unavailable."); return false; }
    int32 Milliseconds = 0;
    //437370/55EFF0 consumes exactly one shared CRT draw, inclusive endpoints.
    const bool bAvailable = TryReadRedFactionNativeRandomInclusiveInt32(this, 30000, 60000, Milliseconds, OutError);
    if (!Current())
    { OutError = TEXT("The native idle-refresh owner changed after its shared random draw."); return false; }
    if (!bAvailable) return false;
    IdleVariantCooldownSeconds = Milliseconds / 1000.0f;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::ArmDecodedOriginalAIAlarmDeadline(FString& OutError)
{
    return ArmDecodedOriginalAIAlarmRetryDeadline(0, OutError);
}

bool ARedFactionBrowserCharacter::ArmDecodedOriginalAIAlarmRetryDeadline(
    const int32 Milliseconds, FString& OutError)
{
    const auto State = OriginalAIPanicState;
    if (!State)
    { OutError = TEXT("The native alarm AI value owner is unavailable."); return false; }
    FOriginalAICanonicalWriteLease Lease(*this);
    const uint64 Revision = State->AlarmDeadlineRevision;
    const auto Current = [&]()
    {
        return Lease.Current(*this) && OriginalAIPanicState.Get() == State.Get() &&
            State->AlarmDeadlineRevision == Revision;
    };
    if (!Current())
    { OutError = TEXT("The native alarm deadline body/source owner is unavailable."); return false; }
    int32 Now = 0;
    const bool ClockAvailable = State->Clock(Now);
    if (!Current())
    { OutError = TEXT("The native alarm deadline was superseded during its clock read."); return false; }
    if (!ClockAvailable)
    {
        // This attempted native arm cannot leave the older deadline advertised
        // as the new timer. A later successful arm restores known ownership.
        State->bAlarmDeadlineKnown = false;
        if (++State->AlarmDeadlineRevision == 0) ++State->AlarmDeadlineRevision;
        OutError = TEXT("The native alarm deadline clock provider is unavailable.");
        return false;
    }
    State->AlarmDeadline = FRedFactionNativeDeadline::Arm(Now, Milliseconds);
    State->bAlarmDeadlineKnown = true;
    if (++State->AlarmDeadlineRevision == 0) ++State->AlarmDeadlineRevision;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::ReadDecodedOriginalAIAlarmDeadline(
    bool& OutElapsed, FString& OutError) const
{
    OutElapsed = false;
    const auto State = OriginalAIPanicState;
    if (!State || !State->bAlarmDeadlineKnown)
    { OutError = TEXT("The retained native alarm deadline value is unknown."); return false; }
    const FOriginalAICanonicalWriteLease Lease(*this);
    const uint64 Revision = State->AlarmDeadlineRevision;
    const int32 Deadline = State->AlarmDeadline;
    const auto Current = [&]()
    {
        return Lease.Current(*this) && OriginalAIPanicState.Get() == State.Get() &&
            State->bAlarmDeadlineKnown && State->AlarmDeadlineRevision == Revision && State->AlarmDeadline == Deadline;
    };
    int32 Now = 0;
    if (!Current() || !State->Clock(Now) || !Current())
    { OutError = TEXT("The native alarm deadline clock/source owner is unavailable."); return false; }
    OutElapsed = FRedFactionNativeDeadline::Elapsed(Now, Deadline);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::RefreshDecodedOriginalAIAlarmMovement(FString& OutError)
{
    const auto State = OriginalAIPanicState;
    if (!State)
    { OutError = TEXT("The native alarm movement value owner is unavailable."); return false; }
    FOriginalAIPanicState::FRandomLease Lease;
    if (!State->CaptureRandomLease(Lease, false))
    { OutError = TEXT("The native alarm movement body/source owner is unavailable."); return false; }
    const bool bAvailable = State->ApplyPanicMovementReset();
    if (!State->IsRandomLeaseCurrent(Lease, false))
    { OutError = TEXT("The native alarm movement owner changed during its reset."); return false; }
    if (!bAvailable)
    {
        OutError = State->MovementError.IsEmpty()
            ? TEXT("The native alarm movement reset provider is unavailable.") : State->MovementError;
        return false;
    }
    OutError.Reset();
    return true;
}

uint64 ARedFactionBrowserCharacter::CaptureDecodedOriginalTargetCommonIdentity(const APawn* TargetPawn) const
{
    uint64 Identity = 0;
    const auto* Target = Cast<ARedFactionBrowserCharacter>(TargetPawn);
    if (const auto* Common = URedFactionBurnWorldSubsystem::Find(this))
        Common->CaptureCommonBodyIdentity(Target, Identity);
    return Identity;
}

bool ARedFactionBrowserCharacter::ApplyDecodedBurnSpreadArmorReaction(
    AActor* Source, const float NativeDurationSeconds)
{
    (void)Source;
    (void)NativeDurationSeconds;
    if (!HasAuthority() || AIPipeline != ERedFactionAIPipeline::Original ||
        !bPreviewEnemy || !bPreviewEnemyHasOriginalSourceEntity || bRuntimeMemoryReleased ||
        bMultiplayerCorpsePresentation || IsActorBeingDestroyed() ||
        !IsDecodedOriginalDropBodySourceCurrent()) return false;
    const auto* SourceLevel = GetDecodedBurnLevelActor();
    if (!IsValid(SourceLevel) || !SourceLevel->IsImportedRuntimeGeometryPublished() ||
        SourceLevel->ResolveRuntimeCharacterForImportedEntity(PreviewEnemySourceEntityUid) != this) return false;
    const UGameInstance* Instance = GetGameInstance();
    if (GetNetMode() != NM_Standalone || (Instance && Instance->GetLocalPlayers().Num() > 1))
        return false; //402B40 health-goal admission precedes the SP prefix.
    //40AC80 commits this AI+530 write even when the later mode17 test rejects
    // the reaction. It must not be deferred until candidate/route admission.
    PreviewEnemyOriginalGotoOwnerFlagMask &= ~8u;
    if ((NativeBurnEntityFlags2 & 0x10u) != 0 ||
        (PreviewEnemyOriginalGotoOwnerFlagMask & 0x40000000u) != 0 ||
        PreviewEnemyOriginalNumericAIMode == 17) return true;
    // Alarm diversion, live mode7 deadlines/target writes/avoid routing and
    // the fallback owner remain unavailable. Preserve the committed prefix;
    // do not install a fabricated mode7 or run generic Unreal navigation.
    return false;
}

bool ARedFactionBrowserCharacter::ApplyDecodedOriginalAIPickupRecovery(FString& OutError)
{
    //473800 reads mode before class values or the timer/transition providers.
    if (PreviewEnemyOriginalNumericAIMode != 4 && PreviewEnemyOriginalNumericAIMode != 7)
    { OutError.Reset(); return true; }
    if (!CharacterMetadata.bHasNativeClassMaximumLife || !CharacterMetadata.bHasNativeClassMaximumArmor ||
        !FMath::IsFinite(CharacterMetadata.ClassMaximumLife) || !FMath::IsFinite(CharacterMetadata.ClassMaximumArmor))
    { OutError = TEXT("Native pickup recovery requires authored current class life/armor values."); return false; }
    //6310A8 is exactly double(0.95f). The native product has no float store
    //before comparison; compatibility/clamped MaximumLife/Armor are not inputs.
    constexpr double Threshold = static_cast<double>(0.95f);
    if (!(static_cast<double>(CurrentLife) > static_cast<double>(CharacterMetadata.ClassMaximumLife) * Threshold) ||
        !(static_cast<double>(CurrentArmor) > static_cast<double>(CharacterMetadata.ClassMaximumArmor) * Threshold))
    { OutError.Reset(); return true; }
    const auto State = OriginalAIPanicState;
    const uint64 Life = OriginalAIPanicLifeSerial;
    FOriginalAICanonicalWriteLease RequestLease(*this);
    const TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevel = GetDecodedBurnLevelActor();
    const int64 SourceGeneration = SourceLevel.IsValid() ? SourceLevel->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 SourcePublication = SourceLevel.IsValid() ? SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const auto Current = [this, State, Life, SourceLevel, SourceGeneration, SourcePublication, &RequestLease]()
    {
        const auto* Level = SourceLevel.Get();
        return State.IsValid() && OriginalAIPanicState.Get() == State.Get() && OriginalAIPanicLifeSerial == Life &&
            RequestLease.Current(*this) && State->IsCurrent(false) && IsValid(Level) &&
            Level->GetWorld() == GetWorld() && GetDecodedBurnLevelActor() == Level &&
            Level->IsImportedRuntimeGeometryPublished() && Level->GetImportedLevelGeneration() == SourceGeneration &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == SourcePublication &&
            Level->ResolveRuntimeCharacterForImportedEntity(PreviewEnemySourceEntityUid) == this;
    };
    int32 Now = 0;
    if (!Current() || State->PickupRecoveryDeadline == -1 || !State->Clock(Now))
    { OutError = TEXT("The retained native pickup-recovery AI clock owner is unavailable."); return false; }
    State->PickupRecoveryDeadline = FRedFactionNativeDeadline::Arm(Now, 0);
    //The timer is a committed473800 prefix before40B2D0's gates. Missing
    //transition providers below do not roll it or the completed pickup back.
    if (!Current()) { OutError = TEXT("The pickup-recovery body was superseded after its timer write."); return false; }
    if ((PreviewEnemyOriginalGotoOwnerFlagMask & 0x40000000u) != 0 || bCombatDead)
    { OutError.Reset(); return true; }
    ARedFactionBrowserCharacter* Target = nullptr;
    int32 TargetType = INDEX_NONE;
    const uint64 TargetRevision = PreviewEnemyCombatTargetRevision;
    const uint64 TargetIdentity = PreviewEnemyOriginalTargetCommonIdentity;
    const TWeakObjectPtr<APawn> TargetPawn = PreviewEnemyCombatTargetPawn;
    const auto CurrentTarget = [this, &Current, TargetRevision, TargetIdentity, TargetPawn]()
    {
        return Current() && PreviewEnemyCombatTargetRevision == TargetRevision &&
            PreviewEnemyOriginalTargetCommonIdentity == TargetIdentity && PreviewEnemyCombatTargetPawn == TargetPawn;
    };
    if (!TargetPawn.IsExplicitlyNull())
    {
        const auto* Common = URedFactionBurnWorldSubsystem::Find(this);
        if (!Common || !Common->ResolveCommonBodyIdentity(TargetIdentity, Target, TargetType) || !CurrentTarget())
        { OutError = TEXT("The native pickup transition's stored target identity is unavailable."); return false; }
    }
    if (Target && TargetType == 7)
    {
        const auto* Common = URedFactionBurnWorldSubsystem::Find(this);
        const auto CurrentResolvedTarget = [&CurrentTarget, Common, Target, TargetIdentity]()
        {
            uint64 Identity = 0;
            return CurrentTarget() && Common && Common->CaptureCommonBodyIdentity(Target, Identity) &&
                Identity == TargetIdentity && CurrentTarget();
        };
        if (!CurrentResolvedTarget())
        { OutError = TEXT("The pickup recovery corpse identity changed."); return false; }
        int32 AppliedMode = PreviewEnemyOriginalNumericAIMode;
        const bool bComplete = RestoreDecodedOriginalAISavedStateWithoutRoute(
            RequestLease, AppliedMode, OutError, CurrentResolvedTarget);
        if (!RequestLease.Current(*this))
        { OutError = TEXT("The pickup restoration body/source was superseded."); return false; }
        // The helper advances only exact accepted self writes, never an
        // observed replacement directive. Preserve its committed prefix.
        State->DirectiveRevision = RequestLease.Directive;
        if (!CurrentResolvedTarget())
        { OutError = TEXT("The pickup restoration target/source was superseded."); return false; }
        return bComplete;
    }
    //40AEB0 reads the actual4344D0 speed producer before the shared byte.
    if (!State->bMovementReady || !FMath::IsFinite(State->MovementSpeed.SpeedRF))
    { OutError = TEXT("Native pickup recovery requires its current Entity+8C0 speed owner."); return false; }
    if (State->MovementSpeed.SpeedRF > 0.0f)
    {
        bool bAlarmActive = false;
        if (!SourceLevel->TryReadNativeAlarm(bAlarmActive) || !CurrentTarget())
        { OutError = TEXT("Native pickup recovery shared alarm/source ownership is unavailable."); return false; }
        if (!bAlarmActive)
        {
            //The UID is retained from the exact RFL150 tail. Do not turn an
            //unrepresented native event/UID resolver into a known null result.
            OutError = FString::Printf(TEXT("Native pickup recovery requires the alarm UID resolver/route owner (uid=%d)."),
                PreviewEnemyOriginalAlarmEventUid);
            return false;
        }
    }
    bool bWeaponPresent = false;
    if (!State->ReadSelectedWeaponPredicate(bWeaponPresent, OutError) || !CurrentTarget()) return false;
    if (!bWeaponPresent) { OutError.Reset(); return true; }
    bScriptedCustomStateActive = false; //Entity+810 &=~02000000.
    //40BC90 precedes40BCF0 here. An active canonical idle action first clears
    //all records, which can make the later filename owner inactive/retained.
    if (!OriginalAIIdleActionKey.IsEmpty() &&
        HasRemainingBodyAnimationTime(FindActionAnimation(OriginalAIIdleActionKey)))
    {
        ClearActiveActionAnimations();
        if (!CurrentTarget())
        { OutError = TEXT("Native pickup recovery was superseded during canonical action cleanup."); return false; }
        OriginalAIIdleActionKey.Reset();
    }
    ClearOriginalAIScriptedAnimationContext();
    if (!CurrentTarget())
    { OutError = TEXT("Native pickup recovery was superseded during scripted action cleanup."); return false; }
    bCancelScriptedPendingState = true; //Entity+834=-1 after both cleanups.
    bScriptedStateSchedulerSuppressed = false; //Entity+810 &=~8.
    //AI+530 bit100/current unholster deadlines are distinct from the Goto
    //known flag subset and the compatibility initial-unholster countdown.
    OutError = TEXT("Native pickup recovery reached the current holster/timer provider after committed body-action cleanup.");
    return false;
}

bool ARedFactionBrowserCharacter::ApplyDecodedBurnIgnition(
    const bool bRunPanic, const float NativeDurationSeconds)
{
    if (!bRunPanic) return true;
    const ERedFactionAIPipeline RequestPipeline = AIPipeline;
    // A first hit can precede the first admitted AI tick after publication.
    // The stable world-body registry supplies its already assigned birth value.
    if (!OriginalAIPanicState) InitializeOriginalAIPanicOwner();
    const auto State = OriginalAIPanicState;
    const bool bCanonical = RequestPipeline == ERedFactionAIPipeline::Original && bPreviewEnemyHasOriginalSourceEntity;
    FOriginalAICanonicalWriteLease EntryLease(*this);
    const auto IsEntryCurrent = [this, &State, RequestPipeline, bCanonical, &EntryLease]()
    {
        return AIPipeline == RequestPipeline && State.IsValid() && State->IsCurrent(false) &&
            AIPipeline == RequestPipeline && (!bCanonical || EntryLease.Current(*this));
    };
    if (!IsEntryCurrent()) return false;
    int32 Now = 0;
    int32 Duration = 0;
    if (!State->Clock(Now) || !IsEntryCurrent() ||
        !FRedFactionNativeDeadline::TrySecondsToMillisecondsTruncated(NativeDurationSeconds, Duration)) return false;
    // Native40B1A0 extends before its already-mode17 short circuit. An invalid
    // +254 starts at-1 and Remaining returns Period, so normal5..10s requests
    // do not arm it. Never invent an automatic panic timeout/restoration.
    if (FRedFactionNativeDeadline::Remaining(Now, State->Deadline) < Duration)
    {
        State->Deadline = FRedFactionNativeDeadline::Arm(Now, Duration);
    }
    if (PreviewEnemyOriginalNumericAIMode == 17) return true;
    const uint64 Revision = PreviewEnemyOriginalDirectiveRevision;
    ClearOriginalAIScriptedAnimationContext();
    if (!IsEntryCurrent() || PreviewEnemyOriginalDirectiveRevision != Revision) return false;
    FString IdleError;
    const bool bIdleAvailable = RefreshDecodedOriginalAIIdleVariantCooldown(IdleError);
    if (!IsEntryCurrent() || PreviewEnemyOriginalDirectiveRevision != Revision) return false;
    if (!bIdleAvailable)
        UE_LOG(LogTemp, Verbose, TEXT("Original panic idle refresh is unavailable for %s: %s"), *GetName(), *IdleError);
    StopActiveContinuousWeaponFire(true);
    ClearPreviewEnemyWeaponBurst();
    if (!IsEntryCurrent() || PreviewEnemyOriginalDirectiveRevision != Revision) return false;
    // Native439220 owns selected-only admission, committed removal, contact
    // and spawn. A native miss/failure completes that operation; a callback
    // replacement must stop this old panic entry.
    const auto Drop = ApplyDecodedPanicSelectedWeaponDrop(State->MovementHeightRF);
    if (Drop.Outcome == ERedFactionSelectedWeaponDropOutcome::OwnerChanged ||
        !IsEntryCurrent() || PreviewEnemyOriginalDirectiveRevision != Revision) return false;
    //40B1A0 ignores4355A0's result. Preserve committed prefixes and continue
    // entry on an unavailable reset; a replaced owner must stop this entry.
    State->ApplyPanicMovementReset();
    if (!IsEntryCurrent() || PreviewEnemyOriginalDirectiveRevision != Revision) return false;
    // The represented host route is superseded; preserve the native shared
    // owner flag word and persistent Goto destination for their own writers.
    bPreviewEnemyOriginalGotoActive = false;
    bPreviewEnemyHasMoveTarget = false;
    PreviewEnemyPathPoints.Reset();
    PreviewEnemyPathPointIndex = INDEX_NONE;
    const uint64 ExpectedDirective = PreviewEnemyOriginalDirectiveRevision + 1;
    const bool bModeComplete = ApplyOriginalAISetMode(17);
    if (bCanonical)
    {
        //40B1A0 ignores native helper results. Continue independent known
        //prefixes only after exact expected self-write/source acceptance.
        if (!EntryLease.AcceptModeWrite(*this) || PreviewEnemyOriginalNumericAIMode != 17) return false;
    }
    else if (!bModeComplete || PreviewEnemyOriginalDirectiveRevision != ExpectedDirective ||
        PreviewEnemyOriginalNumericAIMode != 17 || !IsEntryCurrent()) return false;
    FString SecondaryError;
    const bool bSecondaryComplete = ApplyDecodedOriginalAISecondaryState(1, SecondaryError);
    if (bCanonical && (!EntryLease.AcceptSecondaryWrite(*this) || PreviewEnemyOriginalSecondaryNumericState != 1)) return false;
    if (!IsEntryCurrent()) return false;
    if (!bModeComplete || !bSecondaryComplete)
        UE_LOG(LogTemp, Verbose, TEXT("Original panic scalar prefix is incomplete for %s: %s"), *GetName(), *SecondaryError);
    State->DirectiveRevision = bCanonical ? EntryLease.Directive : ExpectedDirective;
    if (!State->bBound && !State->Bind()) return false;
    if (!State->IsCurrent() || !IsEntryCurrent()) return false;
    State->LastRouteResult = State->Route.BuildPanicRoute(*State);
    // A completed native "no route" is separate from missing entry owners.
    // Turret detach and4355A0's native region/reference physics ownership are
    // still absent; this consumed movement prefix is not full panic parity.
    return false;
}

bool ARedFactionBrowserCharacter::TickOriginalAIPanic(const float DeltaSeconds)
{
    (void)DeltaSeconds;
    if (AIPipeline != ERedFactionAIPipeline::Original ||
        PreviewEnemyOriginalNumericAIMode != 17 || !bPreviewEnemyHasOriginalSourceEntity) return false;
    const auto State = OriginalAIPanicState;
    const TWeakObjectPtr<AController> OperationController = GetController();
    const auto ControllerCurrent = [&]()
    {
        return GetController() == OperationController.Get() &&
            (OperationController.IsExplicitlyNull() || OperationController.IsValid());
    };
    FOriginalAICanonicalWriteLease RequestLease(*this);
    if (IsCombatDead() || bRuntimeMemoryReleased || bMultiplayerCorpsePresentation)
    {
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        return true;
    }
    if (!State || !RequestLease.Current(*this) || !State->IsCurrent(false))
    {
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        return true;
    }
    uint64 RequestDirectiveRevision = RequestLease.Directive;
    int32 RequestNumericMode = 17;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> RequestLevel = GetDecodedBurnLevelActor();
    const int64 RequestGeneration = RequestLevel.IsValid() ? RequestLevel->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 RequestPublication = RequestLevel.IsValid() ? RequestLevel->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    State->DirectiveRevision = RequestDirectiveRevision;
    //405030 is independent of route/motion provider readiness. Source/owner
    // replacement still retires the whole in-flight native request.
    const auto IsCurrentBodyRequest = [this, &State, &RequestLease, &RequestDirectiveRevision, &RequestNumericMode,
        RequestLevel, RequestGeneration, RequestPublication]()
    {
        const auto* SourceLevel = RequestLevel.Get();
        return RequestLease.Current(*this) && State->IsCurrent(false) && RequestLease.LocalCurrent(*this) && !bCombatDead && !bMissionInactive && !bPreviewWorldPaused &&
            AIPipeline == ERedFactionAIPipeline::Original &&
            PreviewEnemyOriginalNumericAIMode == RequestNumericMode &&
            PreviewEnemyOriginalDirectiveRevision == RequestDirectiveRevision &&
            State->DirectiveRevision == RequestDirectiveRevision && IsValid(SourceLevel) &&
            GetDecodedBurnLevelActor() == SourceLevel && SourceLevel->GetWorld() == GetWorld() &&
            SourceLevel->IsImportedRuntimeGeometryPublished() &&
            SourceLevel->GetImportedLevelGeneration() == RequestGeneration &&
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() == RequestPublication &&
            SourceLevel->ResolveRuntimeCharacterForImportedEntity(State->SourceUid) == this;
    };
    const auto FinishNativePanicTick = [this, &State, &RequestLease, &IsCurrentBodyRequest,
        &RequestDirectiveRevision, &RequestNumericMode]()
    {
        if (!IsCurrentBodyRequest()) return true;
        FRedFactionSpeechCadenceRequest Speech;
        FString SpeechError;
        if (CaptureDecodedEntitySpeechToken(Speech.Token.Entity, SpeechError))
        {
            if (!IsCurrentBodyRequest()) return true;
            Speech.Token.Directive = RequestDirectiveRevision;
            Speech.Token.NativeMode = 17;
            Speech.EntityFlags2 = NativeBurnEntityFlags2;
            Speech.bHumanoid = CharacterMetadata.bHumanoidEntityClass;
            Speech.bDead = bCombatDead;
            Speech.NativePersonaIndex = CharacterMetadata.NativePersonaIndex;
            const auto Result = TickDecodedEntitySpeechCadence(State->SpeechCadence, Speech,
                State.Get(), State->LifeToken);
            if (Result.Outcome == ERedFactionSpeechOutcome::OwnerChanged || !IsCurrentBodyRequest()) return true;
        }
        else if (IsCurrentBodyRequest() && !State->bReportedSpeechUnavailable)
        {
            State->bReportedSpeechUnavailable = true;
            UE_LOG(LogTemp, Warning, TEXT("Original AI speech is unavailable for %s: %s"), *GetName(), *SpeechError);
        }
        //404F90 calls405030 before expiry. A missing speech provider does
        // not invent a new native gate for the later expiry/reaction phase.
        if (!IsCurrentBodyRequest()) return true;
        int32 Now = 0;
        if (!State->Clock(Now) || !FRedFactionNativeDeadline::Elapsed(Now, State->Deadline)) return true;
        FString ReactionError;
        const auto ReportUnavailable = [this, &State, &ReactionError]()
        {
            if (!State->bReportedIncomplete)
            {
                State->bReportedIncomplete = true;
                UE_LOG(LogTemp, Warning, TEXT("Original AI panic reaction is incomplete for %s: %s"),
                    *GetName(), *ReactionError);
            }
            return true;
        };
        bool bSelectedWeapon = false;
        if (!State->ReadSelectedWeaponPredicate(bSelectedWeapon, ReactionError))
            return IsCurrentBodyRequest() ? ReportUnavailable() : true;
        if (!IsCurrentBodyRequest()) return true;
        if (!bSelectedWeapon)
        {
            //404FFE samples before40500C reads the CURRENT stored target.
            float Duration = 0.0f;
            if (!State->ReadRangeRandom(30.0f, 40.0f, Duration))
            {
                ReactionError = TEXT("Native panic expiry random/source ownership is unavailable.");
                return IsCurrentBodyRequest() ? ReportUnavailable() : true;
            }
            if (!IsCurrentBodyRequest()) return true;
            AActor* CurrentTarget = PreviewEnemyCombatTargetPawn.Get();
            const bool bCompleted = ApplyDecodedBurnSpreadArmorReaction(CurrentTarget, Duration);
            if (!IsCurrentBodyRequest() || bCompleted) return true;
            ReactionError = TEXT("Native multiplayer health-goal or live flee reaction admission is unavailable.");
            return ReportUnavailable();
        }
        //40B2D0 checks these before the special current-target type7 resolve.
        if ((PreviewEnemyOriginalGotoOwnerFlagMask & 0x40000000u) != 0 || bCombatDead) return true;
        if (PreviewEnemyCombatTargetPawn.IsExplicitlyNull()) return true;
        const uint64 TargetRevision = PreviewEnemyCombatTargetRevision;
        const uint64 TargetIdentity = PreviewEnemyOriginalTargetCommonIdentity;
        const TWeakObjectPtr<APawn> TargetPawn = PreviewEnemyCombatTargetPawn;
        const auto IsCurrentTargetRequest = [this, &IsCurrentBodyRequest,
            TargetRevision, TargetIdentity, TargetPawn]()
        {
            return IsCurrentBodyRequest() && PreviewEnemyCombatTargetRevision == TargetRevision &&
                PreviewEnemyOriginalTargetCommonIdentity == TargetIdentity &&
                PreviewEnemyCombatTargetPawn == TargetPawn;
        };
        const auto* Common = URedFactionBurnWorldSubsystem::Find(this);
        ARedFactionBrowserCharacter* Target = nullptr;
        int32 TargetType = INDEX_NONE;
        if (!Common || !Common->ResolveCommonBodyIdentity(
                TargetIdentity, Target, TargetType))
        {
            if (!IsCurrentTargetRequest()) return true;
            ReactionError = TEXT("The stored native target common-object lifetime is unavailable.");
            return ReportUnavailable();
        }
        if (!IsCurrentTargetRequest()) return true;
        // Failed resolution and genuine type0 targets reach the native mode17
        // rejection. A source death never redirects its old ID to a new corpse.
        if (!Target || TargetType != 7) return true;
        const auto IsCurrentResolvedTarget = [&IsCurrentTargetRequest, Common, Target, TargetIdentity]()
        {
            uint64 CurrentIdentity = 0;
            return IsCurrentTargetRequest() && Common->CaptureCommonBodyIdentity(Target, CurrentIdentity) &&
                CurrentIdentity == TargetIdentity && IsCurrentTargetRequest();
        };
        if (!IsCurrentResolvedTarget()) return true;
        //Target identity checks stay active while the native helper changes
        //mode/secondary. The old mode17 predicate cannot gate its own writes.
        const auto RestoreContext = [this, &State, &RequestLease, Common, Target,
            TargetRevision, TargetIdentity, TargetPawn]()
        {
            uint64 Identity = 0;
            return RequestLease.Current(*this) && State->IsCurrent(false) && !bCombatDead &&
                !bMissionInactive && !bPreviewWorldPaused &&
                PreviewEnemyCombatTargetRevision == TargetRevision &&
                PreviewEnemyOriginalTargetCommonIdentity == TargetIdentity && PreviewEnemyCombatTargetPawn == TargetPawn &&
                Common && Common->CaptureCommonBodyIdentity(Target, Identity) && Identity == TargetIdentity &&
                RequestLease.LocalCurrent(*this);
        };
        const bool bComplete = RestoreDecodedOriginalAISavedStateWithoutRoute(
            RequestLease, RequestNumericMode, ReactionError, RestoreContext);
        if (!RestoreContext()) return true;
        RequestDirectiveRevision = RequestLease.Directive;
        State->DirectiveRevision = RequestLease.Directive;
        if (!IsCurrentResolvedTarget()) return true;
        if (!bComplete) return ReportUnavailable();
        return true;
    };
    if (!IsCurrentBodyRequest()) return true;
    if (!State->bBound)
    {
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        return FinishNativePanicTick();
    }
    if (!State->IsCurrent())
    {
        const auto* SourceLevel = State->Level.Get();
        if (!IsValid(SourceLevel) ||
            SourceLevel->GetImportedLevelGeneration() != State->Generation ||
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch() != State->PublicationEpoch)
        {
            State->RetireBinding();
        }
        // A host suspension with unchanged UID/generation/publication retains
        // the value owner. Missing admission never runs the old query scene.
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        return true;
    }
    // Native numeric-mode writes do not destroy the value route. A newer
    // directive stops the in-flight callback below; the next admitted tick may
    // consume the retained route if its current numeric mode is still17.
    const auto IsCurrentRequest = [&State, &IsCurrentBodyRequest, &ControllerCurrent]()
    {
        return State->IsCurrent() && IsCurrentBodyRequest() && ControllerCurrent();
    };
    FVector3f RawTarget;
    State->LastRouteResult = State->Route.Update(*State, RawTarget);
    if (!IsCurrentRequest()) return FinishNativePanicTick();
    if (State->LastRouteResult == ERedFactionOriginalAIRouteResult::Following)
    {
        float NativeSpeedCentimeters = 0.0f;
        if (!State->GetHostMovementSpeed(NativeSpeedCentimeters))
        {
            // Explicit host quarantine for an unsupported control frame;
            // this stop is not claimed as an RF physical movement branch.
            if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
            if (!IsCurrentRequest()) return true;
            if (!State->bReportedMovementUnavailable)
            {
                State->bReportedMovementUnavailable = true;
                UE_LOG(LogTemp, Warning, TEXT("Original AI panic movement has no supported native speed/reference adapter for %s."), *GetName());
            }
            return FinishNativePanicTick();
        }
        FTransform ModelFrame;
        if (GetDecodedBurnModelWorldFrame(ModelFrame))
        {
            const bool bCanSteer = CanRequestPreviewEnemyHostSteering();
            if (!IsCurrentRequest()) return FinishNativePanicTick();
            const FVector WorldTarget = RedFactionCharacterPanicPrivate::ToWorld(
                State->Level->GetActorTransform(), RawTarget);
            const FVector Direction = (WorldTarget - ModelFrame.GetLocation()).GetSafeNormal();
            const FVector Forward = ModelFrame.TransformVectorNoScale(FVector(0, -1, 0)).GetSafeNormal();
            const bool bStrafe = (PreviewEnemyOriginalGotoOwnerFlagMask & 8u) != 0;
            const float Input = bStrafe ? 1.0f : FMath::Max(0.0f,
                static_cast<float>(FVector::DotProduct(Direction, Forward)));
            if (auto* Movement = GetCharacterMovement())
            {
                Movement->SetComponentTickEnabled(true);
                if (!IsCurrentRequest()) return FinishNativePanicTick();
                if (Movement->MovementMode == MOVE_None)
                {
                    Movement->SetMovementMode(MOVE_Walking);
                    if (!IsCurrentRequest()) return FinishNativePanicTick();
                }
                Movement->MaxWalkSpeed = NativeSpeedCentimeters;
                Movement->bOrientRotationToMovement = false;
                Movement->bUseControllerDesiredRotation = false;
            }
            FVector3f FacingPoint = RawTarget;
            //410920's ordered nonpositive classMaxRotVel prefix consumes no
            //target operands and issues no new steering. Linear input and
            //the existing native route/value owner remain independent.
            if (bCanSteer && bStrafe && (PreviewEnemyOriginalTargetCommonIdentity != 0 || !PreviewEnemyCombatTargetPawn.IsExplicitlyNull()) &&
                !State->ResolveTargetFacingPointRF(FacingPoint, false))
            {
                if (!IsCurrentRequest()) return FinishNativePanicTick();
                if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
                return FinishNativePanicTick();
            }
            const auto Steering = TurnOriginalAIBodyToward(FacingPoint);
            if (!IsCurrentRequest()) return FinishNativePanicTick();
            if (!Steering.bCompleted && !State->bReportedMovementUnavailable)
            {
                State->bReportedMovementUnavailable = true;
                UE_LOG(LogTemp, Warning, TEXT("Original AI panic native steering incomplete: %s"), *Steering.Diagnostic);
            }
            if (!IsCurrentRequest()) return FinishNativePanicTick();
            AddMovementInput(Direction, FMath::Clamp(Input, 0.0f, 1.0f));
        }
    }
    else
    {
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        const bool bCanSteer = CanRequestPreviewEnemyHostSteering();
        if (!IsCurrentRequest()) return FinishNativePanicTick();
        if (auto* Movement = GetCharacterMovement())
        {
            Movement->bOrientRotationToMovement = false;
            Movement->bUseControllerDesiredRotation = false;
        }
        //40ECE0 retains target-facing even without a route point. Common+2004
        // is supplied by the same explicit body-pose adapter as our owner.
        FVector3f FacingPoint;
        if (bCanSteer && State->LastRouteResult == ERedFactionOriginalAIRouteResult::NoRoute &&
            State->ResolveTargetFacingPointRF(FacingPoint, true))
        {
            if (auto* Movement = GetCharacterMovement())
            {
                Movement->bOrientRotationToMovement = false;
                Movement->bUseControllerDesiredRotation = false;
            }
            const auto Steering = TurnOriginalAIBodyToward(FacingPoint);
            if (!IsCurrentRequest()) return FinishNativePanicTick();
            if (!Steering.bCompleted && !State->bReportedMovementUnavailable)
            {
                State->bReportedMovementUnavailable = true;
                UE_LOG(LogTemp, Warning, TEXT("Original AI panic retained-target steering incomplete: %s"), *Steering.Diagnostic);
            }
        }
    }
    if (!IsCurrentRequest()) return FinishNativePanicTick();
    return FinishNativePanicTick();
}

bool ARedFactionBrowserCharacter::ResetDecodedOriginalAIRoute(
    FOriginalAICanonicalWriteLease& Lease, FString& OutError)
{
    const auto State = OriginalAIPanicState;
    if (!State)
    { OutError = TEXT("The native route value owner is unavailable."); return false; }
    if (!Lease.Current(*this) || Lease.PanicOwner.Get() != State.Get())
    { OutError = TEXT("The native route reset body/source lease changed."); return false; }
    const auto Reset = State->Route.ResetNative([&](int32& Now)
    {
        if (!Lease.Current(*this) || OriginalAIPanicState.Get() != State.Get())
            return ERedFactionOriginalAIRouteResult::OwnerChanged;
        const bool Ready = State->Clock(Now);
        if (!Lease.Current(*this) || OriginalAIPanicState.Get() != State.Get())
            return ERedFactionOriginalAIRouteResult::OwnerChanged;
        return Ready ? ERedFactionOriginalAIRouteResult::Following : ERedFactionOriginalAIRouteResult::Unavailable;
    });
    if (!Lease.Current(*this) || OriginalAIPanicState.Get() != State.Get())
    { OutError = TEXT("The native route reset was superseded."); return false; }
    OutError = Reset.Diagnostic;
    return Reset.Receipt.bEffectsComplete;
}

ERedFactionOriginalAIRouteResult ARedFactionBrowserCharacter::RunDecodedOriginalAIDirectedRoute(
    const bool bUpdate, const FVector3f& Destination,
    TFunctionRef<bool(FVector3f&)> ReadCurrentDestination,
    FOriginalAICanonicalWriteLease& Lease, FVector3f& OutRawTarget, FString& OutError)
{
    OutRawTarget = FVector3f::ZeroVector;
    OutError.Reset();
    //Controller replacement changes host motion ownership even when the
    //native entity/route remains current. Preserve the nullable-controller path.
    const TWeakObjectPtr<AController> OperationController = GetController();
    const auto ControllerCurrent = [&]()
    {
        return GetController() == OperationController.Get() &&
            (OperationController.IsExplicitlyNull() || OperationController.IsValid());
    };
    const auto State = OriginalAIPanicState;
    if (!Lease.Current(*this))
    { OutError = TEXT("The directed native request was superseded."); return ERedFactionOriginalAIRouteResult::OwnerChanged; }
    if (!State)
    { OutError = TEXT("The directed native AI value owner is unavailable."); return ERedFactionOriginalAIRouteResult::Unavailable; }
    if (Lease.PanicOwner.Get() != State.Get())
    { OutError = TEXT("The directed native route value owner changed."); return ERedFactionOriginalAIRouteResult::OwnerChanged; }
    State->DirectiveRevision = Lease.Directive;
    State->bLastDirectedHostMotionRequested = false;

    //A transient view of the sole AI State/Route, not another persistent owner.
    struct FDirectedBackend final : IRedFactionNativeDirectedRouteBackend
    {
        ARedFactionBrowserCharacter& Body;
        TSharedPtr<FOriginalAIPanicState> Held;
        FOriginalAICanonicalWriteLease& Outer;
        TFunctionRef<bool(FVector3f&)> DestinationReader;
        FString& Error;
        FDirectedBackend(ARedFactionBrowserCharacter& InBody,
            TSharedPtr<FOriginalAIPanicState> InState, FOriginalAICanonicalWriteLease& InLease,
            TFunctionRef<bool(FVector3f&)> InReader, FString& InError)
            : Body(InBody), Held(MoveTemp(InState)), Outer(InLease), DestinationReader(InReader), Error(InError) {}
        void Fail(const FString& Message)
        { if (Error.IsEmpty()) Error = Message.IsEmpty() ? TEXT("A directed native route provider is unavailable.") : Message; }
        bool PureOwnerCurrent() const
        {
            return Held && Body.OriginalAIPanicState.Get() == Held.Get() && Outer.PanicOwner.Get() == Held.Get() &&
                Body.OriginalAIPanicLifeSerial == Outer.Life && Body.NativeSelectedWeaponLifeSerial == Outer.SelectedLife &&
                Body.PreviewEnemySourceEntityUid == Outer.SourceUid && Body.PreviewEnemyOriginalDirectiveRevision == Outer.Directive &&
                Body.PreviewEnemyOriginalModeValuesRevision == Outer.ValuesRevision && Held->DirectiveRevision == Outer.Directive &&
                !Body.bRuntimeMemoryReleased && !Body.IsActorBeingDestroyed() && !Held->bRetired;
        }
        bool LocalOwnerCurrent() const { return Outer.LocalCurrent(Body) && PureOwnerCurrent(); }
        bool OwnerCurrent() const { return Outer.Current(Body) && PureOwnerCurrent(); }
        bool Current() const { return OwnerCurrent() && Held->IsCurrent(false) && OwnerCurrent(); }
        ERedFactionOriginalAIRouteResult InterruptionStatus() const
        {
            return LocalOwnerCurrent() ? ERedFactionOriginalAIRouteResult::Unavailable :
                ERedFactionOriginalAIRouteResult::OwnerChanged;
        }
        virtual bool GetCurrentBody(FRedFactionOriginalAIRouteBody& Out) override
        {
            if (!Current()) return false;
            const bool Available = Held->GetCurrentBody(Out);
            //Out.bPanicMode remains FALSE for10. The directed core has its own
            //explicit numeric-mode admission and shares only body/motion data.
            return Available && Current();
        }
        virtual bool SphereClearance(const FVector3f& Working, const FVector3f& Start,
            const float Radius, const uint32 Flags, bool& OutClear) override
        {
            if (!Current() || Flags != 0x45u || !Held->bBound) return false;
            const auto* SourceLevel = Outer.Level.Get();
            const FTransform Frame = SourceLevel->GetActorTransform();
            const bool Ready = SourceLevel->QueryImportedAISphereClearance(
                RedFactionCharacterPanicPrivate::ToWorld(Frame, Working), RedFactionCharacterPanicPrivate::ToWorld(Frame, Start),
                Radius * 100.0f * static_cast<float>(Frame.GetScale3D().X), OutClear);
            if (!Ready) Fail(TEXT("The native directed nearest-node sphere provider is unavailable."));
            return Ready && PureOwnerCurrent();
        }
        virtual bool RandomFloat(const float Minimum, const float Maximum, float& OutValue) override
        {
            if (!Current()) return false;
            const bool Available = Held->RandomFloat(Minimum, Maximum, OutValue);
            if (!Available) Fail(TEXT("The shared native directed range RNG is unavailable."));
            return Available && Current();
        }
        virtual bool RawRandom(uint32& OutValue) override
        {
            if (!Current()) return false;
            FString Diagnostic; uint32 Value = 0;
            const bool Ready = TryReadRedFactionNativeRandom15(&Body, Value, Diagnostic);
            if (!Ready) Fail(Diagnostic);
            if (!Ready || !PureOwnerCurrent()) return false;
            OutValue = Value; return true; // core caches before its source fence
        }
        virtual void ToggleStrafe() override
        {
            //This native store has no provider. The core checks availability
            //before/after; no fallible inner query may silently skip the XOR.
            if (PureOwnerCurrent()) Body.PreviewEnemyOriginalGotoOwnerFlagMask ^= 8u;
        }
        virtual bool OnArrival(bool& OutRenew) override
        { FRedFactionOriginalAIRouteResetReceipt Reset; OutRenew = false; return CommitDirectedArrival(Reset); }
        virtual ERedFactionOriginalAIRouteResult CaptureDirectedOwner(uint64& OutOwner) override
        { if (!Current()) return InterruptionStatus(); OutOwner = Held->LifeToken; return ERedFactionOriginalAIRouteResult::Following; }
        virtual ERedFactionOriginalAIRouteResult CheckDirectedOwner(const uint64 Expected) override
        {
            if (!Held || Expected != Held->LifeToken) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            return Current() ? ERedFactionOriginalAIRouteResult::Following : InterruptionStatus();
        }
        virtual bool ReadDirectedInputs(FRedFactionNativeDirectedRouteInputs& Out) override
        {
            if (!Current()) return false;
            Out.NativeMode = Body.PreviewEnemyOriginalNumericAIMode;
            Out.NativeSecondary = Body.PreviewEnemyOriginalSecondaryNumericState;
            Out.bUseStableHostNodeOrder = true; // explicit RF allocation-order adapter
            return Current();
        }
        virtual bool ReadDirectedOwnerPosition(FVector3f& Out) override
        {
            if (!Current()) return false;
            FTransform Frame;
            if (!Body.GetDecodedBurnModelWorldFrame(Frame) || !PureOwnerCurrent()) return false;
            Out = RedFactionCharacterPanicPrivate::ToRaw(Outer.Level->GetActorTransform(), Frame.GetLocation());
            return !Out.ContainsNaN() && PureOwnerCurrent();
        }
        virtual bool ReadDirectedReferencePosition(FVector3f& Out) override
        {
            if (!Current()) return false;
            FVector Point; FString Diagnostic;
            if (!Body.CaptureDecodedEntitySpeechReferencePoint(Point, Diagnostic) || !PureOwnerCurrent())
            { Fail(Diagnostic); return false; }
            Out = RedFactionCharacterPanicPrivate::ToRaw(Outer.Level->GetActorTransform(), Point);
            return !Out.ContainsNaN() && PureOwnerCurrent();
        }
        virtual bool ReadDirectedBuildBody(FRedFactionOriginalAIRouteBody& Out) override
        {
            if (!Current()) return false;
            // Native event admission reads values even while host startup
            // suppression prevents motion. No dead/inactive/pause gate here.
            if (!ReadDirectedOwnerPosition(Out.RawPosition)) return false;
            Out.OwnerToken = Held->LifeToken;
            Out.Radius = Held->MovementRadiusRF; Out.Height = Held->MovementHeightRF;
            if (!Held->bMovementReady || Held->CurrentMovementMode < 0 ||
                Held->CurrentMovementMode >= FRedFactionOriginalMovementModes::Count) return false;
            const auto Mode = Held->MovementSnapshot.Modes.Entries[Held->CurrentMovementMode];
            if (!Mode.bDefined) return false;
            Out.bOrdinaryGrounded = RedFactionCharacterPanicPrivate::IsOrdinaryMovementMode(Mode.NativeIndex);
            Out.bPanicMode = false;
            const auto* Instance = Body.GetGameInstance();
            Out.bMultiplayerOrSplit = Body.GetNetMode() != NM_Standalone ||
                (Instance && Instance->GetLocalPlayers().Num() > 1);
            return PureOwnerCurrent();
        }
        virtual bool EnsureDirectedSourceScene() override
        {
            if (!Current()) return false;
            if (!Held->bBound)
            {
                const uint64 Epoch = Held->Route.GetMutationEpoch();
                FString Diagnostic;
                const auto Scene = Outer.Level->GetOriginalAINavigationScene(Diagnostic);
                if (!Current()) return false;
                if (!Scene || !Held->Route.BindSourceScene(Scene, Held->Lateral,
                    INDEX_NONE, INDEX_NONE, Epoch, Held->LifeToken, Diagnostic))
                { Fail(Diagnostic); return false; }
                Held->Level = Outer.Level; Held->Generation = Outer.Generation;
                Held->PublicationEpoch = Outer.Publication; Held->bBound = true;
            }
            return Current();
        }
        virtual bool ReadDirectedAttackRange(float& OutRange) override
        {
            if (!Current()) return false;
            bool SelectedPresent = false; FString Diagnostic;
            if (!Held->ReadSelectedWeaponPredicate(SelectedPresent, Diagnostic) || !Current())
            { Fail(Diagnostic); return false; }
            if (!SelectedPresent && Body.CharacterMetadata.NativeMaximumVelocityRF == 0.0f)
            { Fail(TEXT("The native recursive child attack-range owner is unavailable.")); return false; }
            float Secondary = 0.0f, Primary = 0.0f;
            if (!Body.CaptureDecodedOriginalAISelectedAttackRangeRF(true, Secondary, Diagnostic) || !Current() ||
                !Body.CaptureDecodedOriginalAISelectedAttackRangeRF(false, Primary, Diagnostic) || !Current())
            { Fail(Diagnostic); return false; }
            OutRange = Secondary < Primary ? Primary : Secondary;
            return Current();
        }
        virtual bool ReadDirectedTargetDimensions(float& Radius, float& Height) override
        {
            if (!Current()) return false;
            const uint64 Identity = Body.PreviewEnemyOriginalTargetCommonIdentity;
            const uint64 Revision = Body.PreviewEnemyCombatTargetRevision;
            const auto WeakTarget = Body.PreviewEnemyCombatTargetPawn;
            if (Identity == 0 && WeakTarget.IsExplicitlyNull())
            { Radius = Height = 0.0f; return true; }
            auto* Common = URedFactionBurnWorldSubsystem::Find(&Body);
            ARedFactionBrowserCharacter* Target = nullptr; int32 NativeType = INDEX_NONE;
            if (!Common || !Identity || !Common->ResolveCommonBodyIdentity(Identity, Target, NativeType) || !Current() ||
                Body.PreviewEnemyOriginalTargetCommonIdentity != Identity || Body.PreviewEnemyCombatTargetRevision != Revision ||
                Body.PreviewEnemyCombatTargetPawn != WeakTarget) return false;
            if (!Target) { Radius = Height = 0.0f; return true; } //known retired COMMON handle
            const auto TargetState = Target->OriginalAIPanicState;
            const uint64 TargetLife = Target->NativeSelectedWeaponLifeSerial;
            if (NativeType != 0 || !TargetState || !TargetState->IsCurrent(false) || !Current() ||
                Target->GetWorld() != Outer.World.Get() || Target->NativeSelectedWeaponLifeSerial != TargetLife ||
                Target->OriginalAIPanicState.Get() != TargetState.Get() ||
                Body.PreviewEnemyOriginalTargetCommonIdentity != Identity || Body.PreviewEnemyCombatTargetRevision != Revision ||
                Body.PreviewEnemyCombatTargetPawn != WeakTarget)
            { Fail(TEXT("Native mode3 target born dimension ownership is unavailable.")); return false; }
            Radius = TargetState->MovementRadiusRF; Height = TargetState->MovementHeightRF;
            return Current();
        }
        virtual bool ReadDirectedNativeNow(int32& Out) override
        { return Current() && Held->Clock(Out) && Current(); }
        virtual bool ClearDirectedScriptedAnimationContext() override
        {
            if (!Current()) return false;
            Body.ClearOriginalAIScriptedAnimationContext(); //40BCF0 precedes all route results.
            return PureOwnerCurrent(); // completed void prefix, then core availability fence
        }
        virtual bool ReadDirectedDestination(FVector3f& Out) override
        {
            if (!Current()) return false;
            const bool Available = DestinationReader(Out);
            if (!Available) Fail(TEXT("The captured native global-player destination owner is unavailable."));
            return Available && Current();
        }
        virtual bool DirectedPointObstruction(const FVector3f& Start, const FVector3f& End,
            const float FilterRadiusRF, const uint32 PublicMask, bool& OutBlocked) override
        {
            FString Diagnostic;
            if (Current() && Body.QueryOriginalFilteredSegment(Start,End,FilterRadiusRF,PublicMask,
                nullptr,OutBlocked,Diagnostic) && Current()) return true;
            Fail(Diagnostic);
            return false;
        }
        virtual bool CommitDirectedRetry() override
        {
            if (!Current()) return false;
            auto Retry = Held->DirectedRetry;
            const uint64 Epoch = Held->Route.GetMutationEpoch();
            if (!Retry || (Epoch != Retry->RouteEpoch && Epoch != Retry->RouteEpoch + 1) ||
                !Retry->Lease.LocalCurrent(Body))
            {
                Retry = MakeShared<FOriginalAIPanicState::FDirectedRetry>(Body);
                Retry->Lease = Outer; Retry->RouteEpoch = Epoch; Held->DirectedRetry = Retry;
            }
            const auto Local = [&]()
            { return Held->DirectedRetry.Get() == Retry.Get() && Retry->Lease.LocalCurrent(Body) &&
                Body.OriginalAIPanicState.Get() == Held.Get(); };
            const auto RetryCurrent = [&]()
            { return Local() && Retry->Lease.Current(Body) && Held->IsCurrent(false) && Local(); };
            if (!RetryCurrent() || Retry->bBusy) return false;
            TGuardValue<bool> Busy(Retry->bBusy, true);
            FString Diagnostic;
            if (!Retry->bSecondaryStarted)
            {
                const bool Ready = Body.ApplyDecodedOriginalAISecondaryState(12, Diagnostic);
                if (!FOriginalAIPanicState::AcceptSecondaryPrefix(Body, Retry->Lease)) return false;
                Retry->bSecondaryStarted = true; Retry->bSecondaryComplete = Ready;
                Outer = Retry->Lease; Held->DirectiveRevision = Outer.Directive;
                if (!Ready) Fail(Diagnostic);
            }
            if (!RetryCurrent()) { Outer = Retry->Lease; return false; }
            if (!Retry->bSecondaryComplete)
            {
                int32 Seconds = 0;
                const bool Ready = Retry->Lease.Level->TryReadNativeAISecondsTruncated(Seconds);
                if (!RetryCurrent()) { Outer = Retry->Lease; return false; }
                if (Ready)
                {
                    Body.PreviewEnemyOriginalSecondaryTimeSeconds = Seconds;
                    Body.bPreviewEnemyOriginalSecondaryTimeKnown = true; Retry->bSecondaryComplete = true;
                }
                else Fail(TEXT("The native retry secondary timestamp remains unavailable."));
            }
            if (!Retry->bDeadlineComplete)
            {
                const bool Ready = Body.ArmDecodedOriginalAIAlarmRetryDeadline(1000, Diagnostic);
                if (!RetryCurrent()) { Outer = Retry->Lease; return false; }
                if (!Ready) { Fail(Diagnostic); Outer = Retry->Lease; return false; }
                Retry->bDeadlineComplete = true;
            }
            Outer = Retry->Lease;
            return Retry->bSecondaryComplete && Retry->bDeadlineComplete && RetryCurrent();
        }
        virtual bool CommitDirectedArrival(FRedFactionOriginalAIRouteResetReceipt& OutReset) override
        {
            if (!Current()) return false;
            const auto RetainedArrival = Held->GotoArrival;
            const bool OwnMode2Arrival = RetainedArrival && RetainedArrival->Reset.bReset &&
                RetainedArrival->Reset.Route == &Held->Route && RetainedArrival->Reset.OwnerToken == Held->LifeToken &&
                RetainedArrival->Reset.AfterEpoch == Held->Route.GetMutationEpoch() &&
                RetainedArrival->Lease.LocalCurrent(Body);
            //Saved restoration may already have committed mode3/secondary1.
            //That is still this exact mode2 arrival until the core acknowledges
            //its reset receipt; do not dispatch it as a fresh generic arrival.
            if (Body.PreviewEnemyOriginalNumericAIMode == 2 || OwnMode2Arrival)
            {
                const auto Result = Body.CompleteDecodedOriginalAIGotoArrival(Outer);
                OutReset = Held->LastArrivalReset;
                if (!Result.Diagnostic.IsEmpty()) Fail(Result.Diagnostic);
                return Result.Outcome == ERedFactionOriginalAIGotoOutcome::Completed && Current();
            }
            bool IgnoredPanicRenewal = false;
            const bool CommonComplete = Held->OnArrival(IgnoredPanicRenewal);
            if (!Current()) return false;
            if (!CommonComplete)
            {
                //The MP402D70 branch is unknown after its consumed odd draw;
                //do not invent its case10 continuation or draw another value.
                Fail(TEXT("The native common route-arrival diversion/effect provider is unavailable."));
                return false;
            }
            FString Diagnostic;
            const bool Complete = Body.ApplyDecodedOriginalAISecondaryState(0, Diagnostic);
            if (!FOriginalAIPanicState::AcceptSecondaryPrefix(Body, Outer)) return false;
            Held->DirectiveRevision = Outer.Directive;
            if (!Current()) return false;
            if (!Complete) Fail(Diagnostic);
            return Complete;
        }
    } Backend(*this, State, Lease, ReadCurrentDestination, OutError);
    if (!Backend.Current()) return Backend.InterruptionStatus();

    ERedFactionOriginalAIRouteResult Status;
    if (bUpdate)
    {
        const bool ContinuingUpdate = State->Route.HasPendingDirectedUpdate();
        if (ContinuingUpdate)
        {
            const auto Prior = State->DirectedUpdateLease;
            if (!Prior || Prior->World != Lease.World || Prior->Level != Lease.Level || Prior->PanicOwner.Get() != Lease.PanicOwner.Get() ||
                Prior->Life != Lease.Life || Prior->SelectedLife != Lease.SelectedLife || Prior->SourceUid != Lease.SourceUid ||
                Prior->Generation != Lease.Generation || Prior->Publication != Lease.Publication ||
                Prior->Directive != Lease.Directive || Prior->ValuesRevision != Lease.ValuesRevision)
            { Backend.Fail(TEXT("The pending native directed update belongs to a superseded canonical request.")); return ERedFactionOriginalAIRouteResult::OwnerChanged; }
        }
        else
        {
            const auto Controls = State->Route.GetNativeControls();
            int32 Now = 0;
            if (!Controls.bWaitDeadlineKnown || !State->Clock(Now) || !Backend.Current())
            { Backend.Fail(TEXT("The directed route wait deadline/clock is unavailable.")); return Backend.InterruptionStatus(); }
            if (!FRedFactionNativeDeadline::Elapsed(Now, Controls.WaitDeadline134))
            { Backend.Fail(TEXT("Native route wait is active; wait-facing motion remains an explicit host adapter boundary.")); return ERedFactionOriginalAIRouteResult::Unavailable; }
            if (Controls.MoverWaitHandle144 != -1)
            { Backend.Fail(TEXT("Native route mover-wait ownership is unavailable.")); return ERedFactionOriginalAIRouteResult::Unavailable; }
            State->DirectedUpdateLease = MakeShared<FOriginalAICanonicalWriteLease>(Lease);
        }
        const auto UpdateLease = State->DirectedUpdateLease;
        FString CoreError;
        Status = FRedFactionNativeDirectedRoute::Update(State->Route, Backend, OutRawTarget, CoreError);
        if (State->DirectedUpdateLease.Get() == UpdateLease.Get())
        {
            if (State->Route.HasPendingDirectedUpdate()) *UpdateLease = Lease;
            else State->DirectedUpdateLease.Reset();
        }
        if (!CoreError.IsEmpty()) Backend.Fail(CoreError);
    }
    else
    {
        State->LastDirectedBuild = FRedFactionNativeDirectedRouteResult();
        const bool ContinuingEntry = State->bBuildingGotoEntry && State->GotoRequest && State->GotoRequest->BuildTicket.IsSet();
        //434150 compares FLOAT Entity8C0 with DOUBLE literal0.001. In
        //particular,0.001f is slightly greater and passes this native gate.
        if (!State->bBuildingMode2Retry && !ContinuingEntry && (!State->bMovementReady || !FMath::IsFinite(State->MovementSpeed.SpeedRF)))
        { Backend.Fail(TEXT("The native directed current speed value is unavailable.")); return ERedFactionOriginalAIRouteResult::Unavailable; }
        if (!State->bBuildingMode2Retry && !ContinuingEntry && static_cast<double>(State->MovementSpeed.SpeedRF) <= 0.001)
        {
            State->LastRouteResult = ERedFactionOriginalAIRouteResult::NoRoute;
            State->LastDirectedBuild = FRedFactionNativeDirectedRouteResult();
            State->LastDirectedBuild.Status = ERedFactionOriginalAIRouteResult::NoRoute;
            State->LastDirectedBuild.bNativeResultKnown = true;
            State->LastDirectedBuild.bEffectsComplete = true;
            return ERedFactionOriginalAIRouteResult::NoRoute;
        }
        FRedFactionNativeDirectedRouteResult Built;
        if (State->bBuildingGotoEntry && State->GotoRequest)
        {
            auto& Ticket = State->GotoRequest->BuildTicket;
            Built = Ticket.IsSet() ? FRedFactionNativeDirectedRoute::ContinueBuild(State->Route, Backend, Ticket) :
                FRedFactionNativeDirectedRoute::BeginBuild(State->Route, Backend, Destination, Ticket);
        }
        else if (State->bBuildingMode2Retry && State->GotoDriver)
        {
            auto& Ticket = State->GotoDriver->BuildTicket;
            Built = Ticket.IsSet() ? FRedFactionNativeDirectedRoute::ContinueBuild(State->Route, Backend, Ticket) :
                FRedFactionNativeDirectedRoute::BeginBuild(State->Route, Backend, Destination, Ticket);
        }
        else Built = FRedFactionNativeDirectedRoute::Build(State->Route, Backend, Destination);
        State->LastDirectedBuild = Built;
        Status = Built.Status;
        if (!Built.Diagnostic.IsEmpty()) Backend.Fail(Built.Diagnostic);
        if (!Backend.Current()) return Backend.InterruptionStatus();
        if (Status == ERedFactionOriginalAIRouteResult::Following && !State->bBuildingGotoEntry && !State->bBuildingMode2Retry)
        {
            FString Diagnostic;
            const bool Complete = ApplyDecodedOriginalAISecondaryState(1, Diagnostic);
            if (!FOriginalAIPanicState::AcceptSecondaryPrefix(*this, Lease)) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            State->DirectiveRevision = Lease.Directive;
            if (!Backend.Current()) return Backend.InterruptionStatus();
            //Known native success stays success for406130's second write1;
            //a missing timestamp is a separately consumed partial diagnostic.
            if (!Complete) Backend.Fail(Diagnostic);
        }
    }
    if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged) return Status;
    if (!Backend.Current()) return Backend.InterruptionStatus();
    State->LastRouteResult = Status;
    if (!bUpdate) return Status;

    if (Status != ERedFactionOriginalAIRouteResult::Following)
    {
        if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged) return Status;
        //Explicit host quarantine, not an RF route/admission result.
        if (!ControllerCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
        if (auto* Movement = GetCharacterMovement()) Movement->StopMovementImmediately();
        if (!Backend.Current()) return Backend.InterruptionStatus();
        if (!ControllerCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
        if (Status == ERedFactionOriginalAIRouteResult::NoRoute)
        {
            const bool bCanSteer = CanRequestPreviewEnemyHostSteering();
            if (!Backend.Current()) return Backend.InterruptionStatus();
            if (!ControllerCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
            if (auto* Movement = GetCharacterMovement())
            {
                Movement->bOrientRotationToMovement = false;
                Movement->bUseControllerDesiredRotation = false;
            }
            FVector3f Facing;
            if (bCanSteer && State->ResolveTargetFacingPointRF(Facing, true))
            {
                if (!Backend.Current()) return Backend.InterruptionStatus();
                if (!ControllerCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
                if (auto* Movement = GetCharacterMovement())
                {
                    Movement->bOrientRotationToMovement = false;
                    Movement->bUseControllerDesiredRotation = false;
                }
                const auto Steering = TurnOriginalAIBodyToward(Facing);
                if (!Backend.Current()) return Backend.InterruptionStatus();
                if (!ControllerCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
                if (!Steering.bCompleted) Backend.Fail(Steering.Diagnostic);
            }
        }
        if (!Backend.Current()) return Backend.InterruptionStatus();
        if (!ControllerCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
        return Status;
    }

    float SpeedCM = 0.0f;
    FTransform ModelFrame;
    const TWeakObjectPtr<UCharacterMovementComponent> Movement = GetCharacterMovement();
    if (!State->GetHostMovementSpeed(SpeedCM) || !Movement.IsValid() ||
        !GetDecodedBurnModelWorldFrame(ModelFrame) || ModelFrame.ContainsNaN())
    {
        if (!Backend.Current()) return Backend.InterruptionStatus();
        if (Movement.IsValid()) Movement->StopMovementImmediately();
        Backend.Fail(TEXT("The directed native speed/current-descriptor/body-pose movement adapter is unavailable."));
        return Backend.Current() ? ERedFactionOriginalAIRouteResult::Unavailable : Backend.InterruptionStatus();
    }
    if (!Backend.Current()) return Backend.InterruptionStatus();
    const auto* SourceLevel = Lease.Level.Get();
    const FTransform LevelFrame = SourceLevel->GetActorTransform();
    const auto MotionCurrent = [&]()
    {
        return Backend.Current() && ControllerCurrent() && Movement.IsValid() && GetCharacterMovement() == Movement.Get() &&
            SourceLevel->GetActorTransform().Equals(LevelFrame);
    };
    const bool bCanSteer = CanRequestPreviewEnemyHostSteering();
    if (!MotionCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
    const FVector WorldTarget = RedFactionCharacterPanicPrivate::ToWorld(LevelFrame, OutRawTarget);
    if (!RedFactionCharacterPanicPrivate::IsFinite(WorldTarget))
    { Backend.Fail(TEXT("The directed native motion target is outside the finite host pose domain.")); return ERedFactionOriginalAIRouteResult::Unavailable; }
    const FVector Direction = (WorldTarget - ModelFrame.GetLocation()).GetSafeNormal();
    const FVector Forward = ModelFrame.TransformVectorNoScale(FVector(0, -1, 0)).GetSafeNormal();
    const bool Strafe = (PreviewEnemyOriginalGotoOwnerFlagMask & 8u) != 0;
    const float Input = Strafe ? 1.0f : FMath::Max(0.0f, static_cast<float>(FVector::DotProduct(Direction, Forward)));
    if (!MotionCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
    Movement->SetComponentTickEnabled(true);
    if (!MotionCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
    if (Movement->MovementMode == MOVE_None)
    {
        Movement->SetMovementMode(MOVE_Walking);
        if (!MotionCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
    }
    Movement->MaxWalkSpeed = SpeedCM;
    Movement->bOrientRotationToMovement = false;
    Movement->bUseControllerDesiredRotation = false;
    FVector3f Facing = OutRawTarget;
    if (bCanSteer && Strafe && (PreviewEnemyOriginalTargetCommonIdentity != 0 || !PreviewEnemyCombatTargetPawn.IsExplicitlyNull()))
    {
        const uint64 TargetRevision = PreviewEnemyCombatTargetRevision;
        if (!State->ResolveTargetFacingPointRF(Facing, false))
        {
            Backend.Fail(TEXT("The native directed retained target-facing provider is unavailable."));
            return MotionCurrent() ? ERedFactionOriginalAIRouteResult::Unavailable : ERedFactionOriginalAIRouteResult::OwnerChanged;
        }
        if (!MotionCurrent() || PreviewEnemyCombatTargetRevision != TargetRevision)
            return ERedFactionOriginalAIRouteResult::OwnerChanged;
    }
    const auto Steering = TurnOriginalAIBodyToward(Facing);
    if (!MotionCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
    if (!Steering.bCompleted) Backend.Fail(Steering.Diagnostic);
    if (!MotionCurrent()) return ERedFactionOriginalAIRouteResult::OwnerChanged;
    State->bLastDirectedHostMotionRequested = true;
    AddMovementInput(Direction, FMath::Clamp(Input, 0.0f, 1.0f));
    return MotionCurrent() ? Status : ERedFactionOriginalAIRouteResult::OwnerChanged;
}


FRedFactionOriginalAIGotoResult ARedFactionBrowserCharacter::RunDecodedOriginalAIGotoEntry(
    const FVector3f& RawDestination, const uint8 Boolean0, const uint8 Boolean1,
    const uint8 Integer0, const uint8 Integer1, FOriginalAICanonicalWriteLease& CallerLease)
{
    using EOutcome = ERedFactionOriginalAIGotoOutcome;
    const auto State = OriginalAIPanicState;
    FRedFactionOriginalAIGotoResult Missing; Missing.bHandled = true;
    if (!State || CallerLease.PanicOwner.Get() != State.Get())
    { Missing.Diagnostic = TEXT("The native Goto AI value owner is unavailable."); return Missing; }
    auto Request = State->GotoRequest;
    // Only the private retained lease is a continuation. A public command with
    // identical operands is still a new native call and a new strong ticket.
    if (!Request || &CallerLease != &Request->Lease)
    {
        if (!CallerLease.Current(*this))
        { Missing.Outcome = EOutcome::OwnerChanged; Missing.Diagnostic = TEXT("The native Goto entry owner changed."); return Missing; }
        Request = MakeShared<FOriginalAIPanicState::FGotoRequest>(*this, RawDestination,
            Boolean0, Boolean1, Integer0, Integer1);
        Request->Lease = CallerLease;
        State->GotoRequest = Request;
        State->GotoArrival.Reset(); State->GotoDriver.Reset(); State->DirectedRetry.Reset();
    }
    auto& Lease = Request->Lease;
    const auto Local = [&]()
    {
        return OriginalAIPanicState.Get() == State.Get() && State->GotoRequest.Get() == Request.Get() &&
            Lease.PanicOwner.Get() == State.Get() && Lease.LocalCurrent(*this) &&
            OriginalAIPanicState.Get() == State.Get() && State->GotoRequest.Get() == Request.Get() &&
            OriginalAIPanicLifeSerial == Lease.Life && NativeSelectedWeaponLifeSerial == Lease.SelectedLife &&
            PreviewEnemyOriginalDirectiveRevision == Lease.Directive && PreviewEnemyOriginalModeValuesRevision == Lease.ValuesRevision;
    };
    const auto Current = [&]() { return Local() && Lease.Current(*this) && State->IsCurrent(false) && Local(); };
    const auto Suspend = [&](const FString& Error)
    {
        Request->Result.Outcome = Local() && !Request->bRevoked ? EOutcome::EffectsUnavailable : EOutcome::OwnerChanged;
        Request->Result.bRequestRetained = Local() && !Request->bRevoked;
        Request->Result.Diagnostic = Error;
        CallerLease = Lease;
        return Request->Result;
    };
    if (Request->bRevoked) return Suspend(Request->Result.Diagnostic);
    if (!Current()) return Suspend(TEXT("The retained native Goto body/source is unavailable."));
    if (Request->bBusy) return Suspend(TEXT("The same native Goto continuation is already executing."));
    TGuardValue<bool> Busy(Request->bBusy, true);
    State->DirectiveRevision = Lease.Directive;
    const auto ModeWrite = [&](const int32 Mode, bool& Started, bool& Complete, FString& Error)
    {
        if (!Started)
        {
            const bool Ready = ApplyDecodedOriginalAIModeWrite(Mode, -1, -1, Error);
            if (!FOriginalAIPanicState::AcceptModePrefix(*this, Lease)) return false;
            State->DirectiveRevision = Lease.Directive; Started = true; Complete = Ready;
        }
        if (!Current()) return false;
        if (!Complete)
        {
            int32 Seconds = 0;
            const bool Ready = Lease.Level->TryReadNativeAISecondsTruncated(Seconds);
            if (!Current() || !Ready) return false;
            // Completion of this already committed40A1B0 write, not a second
            // mode/directive write and not permission to adopt another tuple.
            PreviewEnemyOriginalModeTimeSeconds = Seconds; bPreviewEnemyOriginalModeTimeKnown = true;
            PreviewEnemyOriginalModeArgument0 = -1; bPreviewEnemyOriginalModeArgument0Known = true;
            PreviewEnemyOriginalModeArgument1 = -1; bPreviewEnemyOriginalModeArgument1Known = true;
            Complete = true;
        }
        return true;
    };
    const auto SecondaryWrite = [&](const int32 Value, bool& Started, bool& Complete, FString& Error)
    {
        if (!Started)
        {
            const bool Ready = ApplyDecodedOriginalAISecondaryState(Value, Error);
            if (!FOriginalAIPanicState::AcceptSecondaryPrefix(*this, Lease)) return false;
            State->DirectiveRevision = Lease.Directive; Started = true; Complete = Ready;
        }
        if (!Current()) return false;
        if (!Complete)
        {
            int32 Seconds = 0;
            const bool Ready = Lease.Level->TryReadNativeAISecondsTruncated(Seconds);
            if (!Current() || !Ready) return false;
            PreviewEnemyOriginalSecondaryTimeSeconds = Seconds; bPreviewEnemyOriginalSecondaryTimeKnown = true;
            Complete = true;
        }
        return true;
    };
    FString Error;
    while (Current())
    {
        switch (Request->Step)
        {
        case 0:
            CancelDecodedOriginalAITrackedBodyAction();
            if (!Local()) return Suspend(TEXT("The native Goto action cancellation was superseded."));
            Request->Result.CommittedEffects |= RedFactionGotoEntryActionCancelled;
            ++Request->Step; break;
        case 1:
            ClearOriginalAIScriptedAnimationContext();
            if (!Local()) return Suspend(TEXT("The native Goto scripted-context cleanup was superseded."));
            Request->Result.CommittedEffects |= RedFactionGotoEntryContextCleared;
            ++Request->Step; break;
        case 2:
            State->GotoDestination = Request->Destination; State->bGotoDestinationKnown = true;
            bPreviewEnemyOriginalGotoBoolean0 = Request->Boolean0 == 1;
            bPreviewEnemyOriginalGotoBoolean1 = Request->Boolean1 == 1;
            bPreviewEnemyOriginalGotoInteger0EqualsOne = Request->Integer0 == 1;
            bPreviewEnemyOriginalGotoInteger1EqualsOne = Request->Integer1 == 1;
            // World-space presentation cache only; raw6EC above is authority.
            PreviewEnemyOriginalGotoDestination = RedFactionCharacterPanicPrivate::ToWorld(
                Lease.Level->GetActorTransform(), Request->Destination);
            Request->Result.CommittedEffects |= RedFactionGotoDestinationWritten;
            ++Request->Step; break;
        case 3:
        {
            TGuardValue<bool> Building(State->bBuildingGotoEntry, true);
            FVector3f Ignored;
            const auto Status = RunDecodedOriginalAIDirectedRoute(false, Request->Destination,
                [&](FVector3f& Out) { Out = Request->Destination; return Current(); }, Lease, Ignored, Error);
            if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged && Local())
            { Request->bRevoked = true; Request->BuildTicket.Request.Reset(); return Suspend(Error.IsEmpty() ? TEXT("The native Goto route request/scratch lease was revoked.") : Error); }
            if (!Current()) return Suspend(Error.IsEmpty() ? TEXT("The native Goto route admission was interrupted.") : Error);
            const auto Built = State->LastDirectedBuild;
            if (!Built.bNativeResultKnown) return Suspend(Error.IsEmpty() ? Built.Diagnostic : Error);
            //Retain the known native bool, but this ordered helper call has
            //not returned until its wait/reference suffix is complete.
            Request->Result.bNativeReturnKnown = true;
            Request->Result.NativeReturnCode = Built.bNativeAccepted ? 0 : -1;
            Request->Result.CommittedEffects |= RedFactionGotoRouteAdmissionKnown;
            Request->bBuildTailComplete = Built.bEffectsComplete;
            if (!Built.bEffectsComplete) return Suspend(Built.Diagnostic);
            ++Request->Step; break;
        }
        case 4:
            if (Request->Result.NativeReturnCode == 0)
            {
                if (!Request->bAdmissionWriterStarted)
                    Request->bAdmissionUsesSecondary = PreviewEnemyOriginalNumericAIMode == 3 || PreviewEnemyOriginalNumericAIMode == 10;
                const bool Ready = Request->bAdmissionUsesSecondary ?
                    SecondaryWrite(1, Request->bAdmissionWriterStarted, Request->bAdmissionWriterComplete, Error) :
                    ModeWrite(4, Request->bAdmissionWriterStarted, Request->bAdmissionWriterComplete, Error);
                if (!Ready) return Suspend(Error.IsEmpty() ? TEXT("Native Goto admission-state timestamp is unavailable.") : Error);
                Request->Result.CommittedEffects |= RedFactionGotoAdmissionStateWritten;
            }
            ++Request->Step; break;
        case 5:
            if (Request->Result.NativeReturnCode == 0)
            {
                const auto Set = [&](uint32 Bit, uint8 Byte)
                { if (Byte == 1) PreviewEnemyOriginalGotoOwnerFlagMask |= Bit; else PreviewEnemyOriginalGotoOwnerFlagMask &= ~Bit; };
                Set(8u, Request->Boolean0); Set(0x10000000u, Request->Integer0); Set(0x40000000u, Request->Integer1);
                State->GotoDestination = Request->Destination;
                Request->Result.CommittedEffects |= RedFactionGotoSuccessFlagsWritten;
            }
            ++Request->Step; break;
        case 6:
            if (Request->Result.NativeReturnCode != 0)
            {
                if (!ArmDecodedOriginalAIAlarmRetryDeadline(1000, Error)) return Suspend(Error);
                Request->Result.CommittedEffects |= RedFactionGotoRetryDeadlineWritten;
            }
            ++Request->Step; break;
        case 7:
            if (Request->Result.NativeReturnCode != 0)
            {
                const auto ReadNow = [&](int32& Now)
                {
                    if (!Current()) return Local() ? ERedFactionOriginalAIRouteResult::Unavailable : ERedFactionOriginalAIRouteResult::OwnerChanged;
                    return State->Clock(Now) && Current() ? ERedFactionOriginalAIRouteResult::Following :
                        (Local() ? ERedFactionOriginalAIRouteResult::Unavailable : ERedFactionOriginalAIRouteResult::OwnerChanged);
                };
                const auto Reset = Request->bResetStarted ? State->Route.ResumeNativeReset(Request->ResetReceipt, ReadNow) : State->Route.ResetNative(ReadNow);
                if (!Local()) return Suspend(TEXT("The native Goto route reset was superseded."));
                if (Reset.Status == ERedFactionOriginalAIRouteResult::OwnerChanged)
                { Request->bRevoked = true; Request->BuildTicket.Request.Reset(); return Suspend(Reset.Diagnostic); }
                Request->bResetStarted = true; Request->ResetReceipt = Reset.Receipt;
                Request->Result.CommittedEffects |= RedFactionGotoRouteResetPrefix;
                if (!Reset.Receipt.bEffectsComplete) return Suspend(Reset.Diagnostic);
                Request->bResetComplete = true;
            }
            ++Request->Step; break;
        case 8:
            if (!ModeWrite(2, Request->bFinalModeStarted, Request->bFinalModeComplete, Error)) return Suspend(Error);
            Request->Result.CommittedEffects |= RedFactionGotoFinalModeWritten;
            ++Request->Step; break;
        case 9:
            if (!SecondaryWrite(1, Request->bFinalSecondaryStarted, Request->bFinalSecondaryComplete, Error)) return Suspend(Error);
            Request->Result.CommittedEffects |= RedFactionGotoFinalSecondaryWritten;
            bPreviewEnemyOriginalGotoActive = Request->Result.NativeReturnCode == 0;
            bPreviewEnemyOriginalGotoReached = false;
            Request->bEntryComplete = true;
            Request->Result.bNativeEntryComplete = true;
            ++Request->Step; break;
        case 10:
            if (!Request->bBuildTailComplete && Request->Result.NativeReturnCode == 0)
            {
                TGuardValue<bool> Building(State->bBuildingGotoEntry, true);
                FVector3f Ignored;
                const auto Status = RunDecodedOriginalAIDirectedRoute(false, Request->Destination,
                    [&](FVector3f& Out) { Out = Request->Destination; return Current(); }, Lease, Ignored, Error);
                if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged && Local())
                { Request->bRevoked = true; Request->BuildTicket.Request.Reset(); return Suspend(Error.IsEmpty() ? TEXT("The native Goto route tail lease was revoked.") : Error); }
                if (!Current()) return Suspend(Error);
                Request->bBuildTailComplete = State->LastDirectedBuild.bEffectsComplete;
                if (!Request->bBuildTailComplete) return Suspend(State->LastDirectedBuild.Diagnostic);
            }
            ++Request->Step; break;
        case 11:
            if (Request->Result.NativeReturnCode == 0)
            {
                if (!Request->bMovementAttempted)
                {
                    if (!CharacterMetadata.bNativeWalkClass)
                    {
                        FRedFactionOriginalMovementSpeedInputs Inputs;
                        if (!State->ReadSpeedInputs(Inputs) || !Current()) return Suspend(State->MovementError);
                        Inputs.RequestedMode = Request->Boolean1 == 1 ? 1 : 0;
                        State->MovementSpeed = FRedFactionOriginalMovementRuntime::ComputeSpeed(Inputs);
                        Request->bMovementAttempted = true; Request->bMovementComplete = true;
                        Request->Result.CommittedEffects |= RedFactionGotoMovementPrefix | RedFactionGotoMovementComplete;
                    }
                    else
                    {
                        Request->bMovementAttempted = true;
                        if (Request->Boolean1 == 1 && State->ApplyPanicMovementReset())
                            Request->Result.CommittedEffects |= RedFactionGotoMovementPrefix;
                    }
                    if (!Current()) return Suspend(TEXT("The native Goto movement postlude was interrupted."));
                }
                //4355A0's13EC/85C and435500's descriptor0 path are not a
                //generic animation. Never claim their absent native writes.
                if (Request->bMovementComplete)
                {
                    Request->Result.bNativeEventEffectsComplete = true;
                    Request->Result.Outcome = EOutcome::Completed;
                    Request->Result.bRequestRetained = false; Request->Result.Diagnostic.Reset();
                    CallerLease = Lease; return Request->Result;
                }
                Request->Result.Outcome = EOutcome::EffectsUnavailable;
                Request->Result.bRequestRetained = false; // permanent effect gap, not runnable pending work
                Request->Result.Diagnostic = Request->Boolean1 == 1 ?
                    TEXT("Goto installed; native4355A0 region/reference completion is unavailable.") :
                    TEXT("Goto installed; native435500 speed0/reference postlude is unavailable.");
                CallerLease = Lease;
                return Request->Result;
            }
            Request->Result.bNativeEventEffectsComplete = true; //native return-1 skips4FDD40 movement postlude
            Request->Result.Outcome = EOutcome::Completed;
            Request->Result.bRequestRetained = false; Request->Result.Diagnostic.Reset();
            CallerLease = Lease;
            return Request->Result;
        default:
            return Suspend(TEXT("The native Goto continuation frontier is unavailable."));
        }
    }
    return Suspend(TEXT("The native Goto continuation source is unavailable."));
}


FRedFactionOriginalAIGotoResult ARedFactionBrowserCharacter::CompleteDecodedOriginalAIGotoArrival(
    FOriginalAICanonicalWriteLease& CallerLease)
{
    using EOutcome = ERedFactionOriginalAIGotoOutcome;
    FRedFactionOriginalAIGotoResult Result; Result.bHandled = true;
    const auto State = OriginalAIPanicState;
    if (!State || CallerLease.PanicOwner.Get() != State.Get())
    { Result.Diagnostic = TEXT("The native Goto arrival owner is unavailable."); return Result; }
    auto Arrival = State->GotoArrival;
    if (!Arrival)
    {
        if (PreviewEnemyOriginalNumericAIMode != 2 || !CallerLease.Current(*this))
        { Result.Outcome = EOutcome::OwnerChanged; Result.Diagnostic = TEXT("The native Goto arrival was superseded."); return Result; }
        if (OriginalAIPanicState.Get() != State.Get())
        { Result.Outcome = EOutcome::OwnerChanged; return Result; }
        if (State->GotoArrival) return CompleteDecodedOriginalAIGotoArrival(CallerLease);
        Arrival = MakeShared<FOriginalAIPanicState::FGotoArrival>(*this);
        Arrival->Lease = CallerLease; State->GotoArrival = Arrival;
        State->LastArrivalReset = FRedFactionOriginalAIRouteResetReceipt();
    }
    auto& Lease = Arrival->Lease;
    const auto Local = [&]() { return OriginalAIPanicState.Get() == State.Get() &&
        State->GotoArrival.Get() == Arrival.Get() && Lease.LocalCurrent(*this); };
    const auto Current = [&]() { return Local() && Lease.Current(*this) && State->IsCurrent(false) && Local(); };
    const auto Finish = [&](const FString& Diagnostic, const bool Complete = false)
    {
        if (Arrival->bRevoked)
        {
            Result.Outcome = EOutcome::OwnerChanged; Result.bRequestRetained = false;
            Result.Diagnostic = Diagnostic; Result.CommittedEffects |= Arrival->CommittedEffects;
            Arrival->TerminalResult = Result; CallerLease = Lease; return Result;
        }
        Result.Outcome = Complete ? EOutcome::Completed : (Local() ? EOutcome::EffectsUnavailable : EOutcome::OwnerChanged);
        Result.bRequestRetained = !Complete && Local(); Result.Diagnostic = Diagnostic;
        Result.CommittedEffects |= Arrival->CommittedEffects;
        CallerLease = Lease; return Result;
    };
    if (Arrival->bRevoked) return Arrival->TerminalResult;
    if (!Current()) return Finish(TEXT("The retained native Goto arrival source is unavailable."));
    if (Arrival->bBusy) return Finish(TEXT("The native Goto arrival is already executing."));
    TGuardValue<bool> Busy(Arrival->bBusy, true);
    const auto CompleteMode = [&](FString& Error)
    {
        if (!Arrival->bModeStarted)
        {
            const bool Ready = ApplyDecodedOriginalAIModeWrite(Arrival->RestoredMode, -1, -1, Error);
            if (!FOriginalAIPanicState::AcceptModePrefix(*this, Lease)) return false;
            State->DirectiveRevision = Lease.Directive; Arrival->bModeStarted = true; Arrival->bModeComplete = Ready;
        }
        if (!Current()) return false;
        if (!Arrival->bModeComplete)
        {
            int32 Seconds = 0;
            if (!Lease.Level->TryReadNativeAISecondsTruncated(Seconds) || !Current()) return false;
            PreviewEnemyOriginalModeTimeSeconds = Seconds; bPreviewEnemyOriginalModeTimeKnown = true;
            PreviewEnemyOriginalModeArgument0 = -1; bPreviewEnemyOriginalModeArgument0Known = true;
            PreviewEnemyOriginalModeArgument1 = -1; bPreviewEnemyOriginalModeArgument1Known = true;
            Arrival->bModeComplete = true;
        }
        return true;
    };
    const auto CompleteSecondary = [&](int32 Value, bool& Started, bool& Complete, FString& Error)
    {
        if (!Started)
        {
            const bool Ready = ApplyDecodedOriginalAISecondaryState(Value, Error);
            if (!FOriginalAIPanicState::AcceptSecondaryPrefix(*this, Lease)) return false;
            State->DirectiveRevision = Lease.Directive; Started = true; Complete = Ready;
        }
        if (!Current()) return false;
        if (!Complete)
        {
            int32 Seconds = 0;
            if (!Lease.Level->TryReadNativeAISecondsTruncated(Seconds) || !Current()) return false;
            PreviewEnemyOriginalSecondaryTimeSeconds = Seconds; bPreviewEnemyOriginalSecondaryTimeKnown = true;
            Complete = true;
        }
        return true;
    };
    FString Error;
    while (Current())
    {
        switch (Arrival->Step)
        {
        case 0:
            if (!State->RunArrivalCommon(Arrival->CommonStep, Arrival->bTerminalCommon, false))
                return Finish(TEXT("Native common route-arrival diversion/source effects are unavailable; the completed prefix was retained."));
            ++Arrival->Step; break;
        case 1:
        {
            const auto ReadNow = [&](int32& Now)
            { return Current() && State->Clock(Now) && Current() ? ERedFactionOriginalAIRouteResult::Following :
                (Local() ? ERedFactionOriginalAIRouteResult::Unavailable : ERedFactionOriginalAIRouteResult::OwnerChanged); };
            const auto Reset = Arrival->bResetStarted ? State->Route.ResumeNativeReset(Arrival->Reset, ReadNow) : State->Route.ResetNative(ReadNow);
            if (Reset.Status == ERedFactionOriginalAIRouteResult::OwnerChanged)
            { Arrival->bRevoked = true; return Finish(Reset.Diagnostic); }
            if (!Local()) return Finish(TEXT("The native Goto arrival reset was superseded."));
            Arrival->bResetStarted = true; Arrival->Reset = Reset.Receipt;
            State->LastArrivalReset = Reset.Receipt;
            Arrival->CommittedEffects |= RedFactionGotoRouteResetPrefix;
            if (!Reset.Receipt.bEffectsComplete) return Finish(Reset.Diagnostic);
            ++Arrival->Step; break;
        }
        case 2:
            if (!CompleteSecondary(0, Arrival->bSecondaryStarted, Arrival->bSecondaryComplete, Error)) return Finish(Error);
            ++Arrival->Step; break;
        case 3:
            if (!Arrival->bSavedCaptured)
            {
                Arrival->Saved = PreviewEnemyOriginalSavedAIState;
                const auto* Instance = GetGameInstance();
                const bool MP = GetNetMode() != NM_Standalone || (Instance && Instance->GetLocalPlayers().Num() > 1);
                if (!Current()) return Finish(TEXT("The native saved-state provider changed during arrival."));
                Arrival->RestoredMode = PreviewEnemyOriginalNumericAIMode;
                Arrival->RestoredSecondary = PreviewEnemyOriginalSecondaryNumericState;
                if (!Arrival->Saved.RestoreWithoutRoute(MP, Arrival->RestoredMode, Arrival->RestoredSecondary))
                    return Finish(TEXT("Native saved waypoint-list restoration is unavailable."));
                Arrival->bSavedCaptured = true;
            }
            if (!CompleteMode(Error)) return Finish(Error);
            ++Arrival->Step; break;
        case 4:
            if (Arrival->Saved.NumericMode != 4 &&
                !CompleteSecondary(Arrival->RestoredSecondary, Arrival->bSavedSecondaryStarted, Arrival->bSavedSecondaryComplete, Error)) return Finish(Error);
            ++Arrival->Step; break;
        case 5:
            if (Arrival->Saved.NumericMode != 4 && CharacterMetadata.bAmbientEntityClass && Arrival->RestoredMode == 2)
            {
                if (!Arrival->bAmbientChoiceAttempted)
                {
                    Arrival->bAmbientChoiceAttempted = true;
                    float Choice = 0.0f;
                    const bool Ready = State->ReadUnitRandom(Choice);
                    if (Ready && Local()) { Arrival->AmbientChoice = Choice; Arrival->bAmbientChoiceKnown = true; }
                }
                if (!Arrival->bAmbientChoiceKnown || !Current()) return Finish(TEXT("Native arrival ambient RNG frontier is unavailable; it will not be redrawn."));
                if (Arrival->AmbientChoice > 0.5f)
                    return Finish(TEXT("Native saved-state ambient wait/random-route continuation is unavailable (inclusive0..2000ms)."));
            }
            bPreviewEnemyOriginalGotoActive = false; bPreviewEnemyOriginalGotoReached = true;
            ++Arrival->Step; break;
        default:
            return Finish(FString(), true);
        }
    }
    return Finish(TEXT("The native Goto arrival source is unavailable."));
}


FRedFactionOriginalAIGotoResult ARedFactionBrowserCharacter::TickDecodedOriginalAIGoto(const float DeltaSeconds)
{
    using EOutcome = ERedFactionOriginalAIGotoOutcome;
    (void)DeltaSeconds;
    FRedFactionOriginalAIGotoResult Result;
    if (AIPipeline != ERedFactionAIPipeline::Original || !bPreviewEnemyHasOriginalSourceEntity) return Result;
    //A terminal reset receipt is retired work. Return its diagnostic without
    //polling providers; an explicit newer canonical owner replaces it.
    const auto RetiredState = OriginalAIPanicState;
    const auto RetiredArrival = RetiredState ? RetiredState->GotoArrival : nullptr;
    if (RetiredArrival && RetiredArrival->bRevoked)
    {
        const auto& Prior = RetiredArrival->Lease;
        if (Prior.PanicOwner.Get() == RetiredState.Get() && OriginalAIPanicLifeSerial == Prior.Life &&
            NativeSelectedWeaponLifeSerial == Prior.SelectedLife && PreviewEnemySourceEntityUid == Prior.SourceUid &&
            PreviewEnemyOriginalDirectiveRevision == Prior.Directive && PreviewEnemyOriginalModeValuesRevision == Prior.ValuesRevision)
            return RetiredArrival->TerminalResult;
    }
    if (!HasAuthority() || GetNetMode() == NM_Client)
    {
        Result.bHandled = PreviewEnemyOriginalNumericAIMode == 2 ||
            (OriginalAIPanicState && (OriginalAIPanicState->GotoRequest || OriginalAIPanicState->GotoDriver));
        if (Result.bHandled) Result.Diagnostic = TEXT("Native Goto gameplay requires the authoritative server role.");
        return Result;
    }
    const auto State = OriginalAIPanicState;
    if (!State)
    {
        // An unavailable constructor/resource owner is not an explicit Goto.
        // Ordinary authored mode2 must still reach the existing combat adapter,
        // just as it does when an idle value owner has been published below.
        // Retain a current mode2 route's exclusion while its owner is missing.
        // A stale route flag in another mode must not suppress that mode.
        Result.bHandled = PreviewEnemyOriginalNumericAIMode == 2 && bPreviewEnemyOriginalGotoActive;
        if (Result.bHandled) Result.Diagnostic = TEXT("Native Goto has no admitted AI value owner.");
        return Result;
    }
    auto Entry = State->GotoRequest;
    if (Entry && !Entry->Lease.LocalCurrent(*this))
    {
        if (State->GotoRequest.Get() == Entry.Get()) State->GotoRequest.Reset();
        Entry.Reset();
    }
    if (Entry && Entry->bRevoked) return Entry->Result; // retired request; explicit newer directive replaces it
    if (Entry && (!Entry->bEntryComplete || !Entry->bBuildTailComplete || Entry->Result.bRequestRetained))
        return RunDecodedOriginalAIGotoEntry(Entry->Destination, Entry->Boolean0, Entry->Boolean1,
            Entry->Integer0, Entry->Integer1, Entry->Lease);
    const auto Arrival = State->GotoArrival;
    if (Arrival && Arrival->Step < 6)
    {
        if (!Arrival->Lease.LocalCurrent(*this))
        {
            if (State->GotoArrival.Get() == Arrival.Get()) State->GotoArrival.Reset();
        }
        else
        {
            auto ResumeLease = Arrival->Lease;
            const auto Resumed = CompleteDecodedOriginalAIGotoArrival(ResumeLease);
            if (State->GotoDriver && State->GotoArrival.Get() == Arrival.Get())
                State->GotoDriver->Lease = ResumeLease;
            if (Resumed.Outcome != EOutcome::Completed) return Resumed;
        }
    }
    const auto PriorDriver = State->GotoDriver;
    if (PriorDriver && !PriorDriver->Lease.LocalCurrent(*this) && State->GotoDriver.Get() == PriorDriver.Get())
        State->GotoDriver.Reset();
    if (PreviewEnemyOriginalNumericAIMode != 2 && !State->GotoDriver) return Result;
    // Mode2 is also the ordinary authored idle mode. It does not, by itself,
    // own a host Goto request. Claiming every idle frame here suppresses the
    // existing Original-profile combat acquisition in UpdatePreviewEnemyMovement
    // behind an unavailable COMMON room assignment or renderer pass. Keep explicit/retained
    // routes exclusive without fabricating renderer visibility or completing
    // an unsupported native mode2 frame. Ordinary combat remains the existing
    // host adapter, not a claim of full native dispatcher parity.
    if (!bPreviewEnemyOriginalGotoActive && !State->GotoDriver &&
        (!Entry || (Entry->bEntryComplete && Entry->bBuildTailComplete && !Entry->Result.bRequestRetained)))
        return Result;
    Result.bHandled = true;
    if (Entry)
    {
        Result.bNativeReturnKnown = Entry->Result.bNativeReturnKnown;
        Result.bNativeEntryComplete = Entry->Result.bNativeEntryComplete;
        Result.bNativeEventEffectsComplete = Entry->Result.bNativeEventEffectsComplete;
        Result.NativeReturnCode = Entry->Result.NativeReturnCode;
        Result.CommittedEffects = Entry->Result.CommittedEffects;
    }
    auto Driver = State->GotoDriver;
    if (!Driver)
    { Driver = MakeShared<FOriginalAIPanicState::FGotoDriver>(*this); State->GotoDriver = Driver; }
    auto& Lease = Driver->Lease;
    const auto Local = [&]() { return OriginalAIPanicState.Get() == State.Get() &&
        State->GotoDriver.Get() == Driver.Get() && Lease.LocalCurrent(*this); };
    const auto Current = [&]() { return Local() && Lease.Current(*this) && State->IsCurrent(false) && Local(); };
    const auto Diagnose = [&](const FString& Error)
    {
        if (!Error.IsEmpty() && !Driver->DiagnosticEntries.Contains(Error))
        {
            Driver->DiagnosticEntries.Add(Error);
            if (!Driver->Diagnostic.IsEmpty()) Driver->Diagnostic += TEXT(" ");
            Driver->Diagnostic += Error;
        }
    };
    const auto Finish = [&](const FString& Error, const bool FrameComplete = false)
    {
        Diagnose(Error);
        Result.Outcome = !Local() || Driver->bRevoked ? EOutcome::OwnerChanged :
            (FrameComplete && Driver->Diagnostic.IsEmpty() ? EOutcome::Completed : EOutcome::EffectsUnavailable);
        Result.bRequestRetained = !FrameComplete && !Driver->bRevoked &&
            (Driver->Step > 4 || !Driver->bTargetPermanentGap || Driver->bTargetTemporaryPending) && Local();
        Result.Diagnostic = Driver->Diagnostic;
        Result.CommittedEffects |= Driver->CommittedEffects;
        if (Local() && !Result.Diagnostic.IsEmpty() && State->GotoLastDiagnostic != Result.Diagnostic)
        {
            State->GotoLastDiagnostic = Result.Diagnostic;
            UE_LOG(LogTemp, Warning, TEXT("Original AI mode2 incomplete source_uid=%lld: %s"), PreviewEnemySourceEntityUid, *Result.Diagnostic);
        }
        if (FrameComplete && State->GotoDriver.Get() == Driver.Get()) State->GotoDriver.Reset();
        return Result;
    };
    if (Driver->bRevoked) return Finish(FString());
    if (!HasAuthority() || GetNetMode() == NM_Client || !Current()) return Finish(TEXT("The native mode2 body/source lease is unavailable."));
    if (bCombatDead || bMissionInactive || bPreviewWorldPaused)
        return Finish(TEXT("Native Goto motion is suppressed by the existing host body/activity adapter."));
    if (Driver->bBusy) return Finish(TEXT("The same native mode2 driver is already executing."));
    TGuardValue<bool> Busy(Driver->bBusy, true);
    State->DirectiveRevision = Lease.Directive;
    const auto CompleteMode = [&](const int32 Value, FString& Error)
    {
        if (!Driver->bModeStarted)
        {
            const bool Ready = ApplyDecodedOriginalAIModeWrite(Value, -1, -1, Error);
            if (!FOriginalAIPanicState::AcceptModePrefix(*this, Lease)) return false;
            State->DirectiveRevision = Lease.Directive; Driver->bModeStarted = true; Driver->bModeComplete = Ready;
        }
        if (!Current()) return false;
        if (!Driver->bModeComplete)
        {
            int32 Seconds = 0;
            if (!Lease.Level->TryReadNativeAISecondsTruncated(Seconds) || !Current()) return false;
            PreviewEnemyOriginalModeTimeSeconds = Seconds; bPreviewEnemyOriginalModeTimeKnown = true;
            PreviewEnemyOriginalModeArgument0 = -1; bPreviewEnemyOriginalModeArgument0Known = true;
            PreviewEnemyOriginalModeArgument1 = -1; bPreviewEnemyOriginalModeArgument1Known = true;
            Driver->bModeComplete = true;
        }
        return true;
    };
    FString Error;
    while (Current())
    {
        switch (Driver->Step)
        {
        case 0:
        {
            const auto* Instance = GetGameInstance();
            if (!Current() || !Instance) return Finish(TEXT("Native mode2 local-player ownership is unavailable."));
            Driver->Player = UGameplayStatics::GetPlayerPawn(this, 0);
            if (!Current()) return Finish(TEXT("Native mode2 player capture was interrupted."));
            //402840's SP no-global-player branch is a no-op, not saved restore.
            //Local player0 is the existing explicit native-global host mapping.
            if (Driver->Player.IsExplicitlyNull()) return Finish(FString(), true);
            const bool MP = GetNetMode() != NM_Standalone || Instance->GetLocalPlayers().Num() > 1;
            if (!Current()) return Finish(TEXT("Native mode2 session ownership changed."));
            Driver->Step = MP ? 1 : 2; break;
        }
        case 1:
            if (!CompleteMode(3, Error)) return Finish(Error);
            return Finish(FString(), true);
        case 2:
            //486DE0 is a pure getter. Secondary1 dominates the room boolean,
            //so no fictitious known-null room or visibility flag is needed.
            if (PreviewEnemyOriginalSecondaryNumericState != 1)
            {
                int32 Room = INDEX_NONE;
                if (!ReadDecodedOriginalAICachedRoom(Room) || !Current())
                    return Finish(TEXT("Mode2 requires a current COMMON room assignment."));
                if (Room != INDEX_NONE)
                {
                    const auto* Renderer = GetWorld()->GetSubsystem<URedFactionRoomVisibilitySubsystem>();
                    uint8 Visible = 0;
                    if (!Renderer || !Renderer->Read352(Lease.Level.Get(), Room, Visible) || !Current())
                        return Finish(TEXT("Mode2 requires a completed renderer room group."));
                    if (!Visible)
                    {
                        const bool Ready = RefreshDecodedOriginalAIIdleVariantCooldown(Error);
                        return Finish(Error, Ready && Current());
                    }
                }
            }
            ++Driver->Step; break;
        case 3:
        {
            int32 Now = 0;
            if (!State->Clock(Now) || !Current()) return Finish(TEXT("Native mode2 AI+2DC clock is unavailable."));
            State->Mode10ProbeDeadline = FRedFactionNativeDeadline::Arm(Now, 0);
            ++Driver->Step; break;
        }
        case 4:
        {
            //A missing native producer is parked metadata, not runnable
            //pending work. Preserve consumed prefixes without polling/replay.
            //The scan only looks for somebody to attack. The route in step 10
            //does not depend on it, so the walk goes on without a new target.
            const auto SkipScan = [&]()
            {
                Diagnose(Driver->TargetDiagnostic);
                Driver->TargetScan.Retire();
                ++Driver->Step;
            };
            if (Driver->bTargetPermanentGap && !Driver->bTargetTemporaryPending) { SkipScan(); break; }
            Driver->bTargetTemporaryPending = false;
            Driver->TargetDiagnostic.Reset();
            FOriginalAIPanicState::FTargetScanBackend Backend(State, Driver, *this);
            const auto RevokeScan = [&](const FString& Diagnostic)
            {
                Driver->TargetScan.Retire();
                Driver->bRevoked = true;
                auto Retired = Finish(Diagnostic);
                //The old scan frame cannot overwrite callback-owned targets.
                //A later mode2 frame may begin a new operation; this does not
                //restart/replay the revoked tape within this frame.
                if (State->GotoDriver.Get() == Driver.Get()) State->GotoDriver.Reset();
                return Retired;
            };
            if (!Driver->bSeekKnown)
            {
                //The pure404AC0 result is false for friendliness1 with an
                //empty history, irrespective of its other pure predicates.
                if (NativeCommonFriendlinessCode == 1 && PreviewEnemyOriginalTargetAdmissionOverrides.IsEmpty())
                    Driver->bShouldSeek = false;
                else
                {
                    const auto Status = FRedFactionOriginalAITargetScan::ShouldSeekReplacement(
                        Backend, Driver->bShouldSeek, Error);
                    if (Status == ERedFactionOriginalAITargetScanStatus::OwnerChanged)
                        return RevokeScan(TEXT("The native replacement-target operation was revoked."));
                    if (Status != ERedFactionOriginalAITargetScanStatus::Ready)
                    {
                        if (Status == ERedFactionOriginalAITargetScanStatus::Unsupported) Driver->bTargetPermanentGap = true;
                        if (Driver->TargetDiagnostic.IsEmpty()) Driver->TargetDiagnostic = Error;
                        if (Driver->bTargetPermanentGap && !Driver->bTargetTemporaryPending) { SkipScan(); break; }
                        return Finish(Driver->TargetDiagnostic.IsEmpty() ? Error : Driver->TargetDiagnostic);
                    }
                }
                Driver->bSeekKnown = true;
            }
            if (Driver->bShouldSeek)
            {
                const auto Scan = Driver->bTargetScanStarted ? Driver->TargetScan.Continue(Backend) :
                    Driver->TargetScan.Begin(Backend);
                Driver->bTargetScanStarted = true;
                if (Scan.Status == ERedFactionOriginalAITargetScanStatus::OwnerChanged)
                    return RevokeScan(TEXT("The native weighted-target scan's owner, source or target/history operation was replaced."));
                if (!Scan.bEffectsComplete)
                {
                    if (Scan.Status == ERedFactionOriginalAITargetScanStatus::Unsupported) Driver->bTargetPermanentGap = true;
                    if (Driver->TargetDiagnostic.IsEmpty()) Driver->TargetDiagnostic = Scan.Diagnostic;
                    if (Driver->bTargetPermanentGap && !Driver->bTargetTemporaryPending) { SkipScan(); break; }
                    return Finish(Driver->TargetDiagnostic.IsEmpty() ? Scan.Diagnostic : Driver->TargetDiagnostic);
                }
            }
            ++Driver->Step; break;
        }
        case 5:
            //438B80's ignored return cannot erase independent known routing.
            //Its exact timer/action provider is tracked as incomplete, rather
            //than substituted with the generic animation updater or FMath RNG.
            if (bNativeOriginalIdleVariationDeadlineKnown)
            {
                auto* Registry = NativeOriginalIdleVariationRegistry.Get();
                uint64 Identity = 0; int32 Now = 0;
                const bool SameBody = Registry && Registry->CaptureCommonBodyIdentity(this, Identity) &&
                    Identity == NativeOriginalIdleVariationBodyIdentity;
                if (!Current()) return Finish(TEXT("Native idle body identity changed during its phase."));
                const bool ClockReady = SameBody && State->Clock(Now);
                if (!Current()) return Finish(TEXT("The idle deadline source changed during clock capture."));
                if (ClockReady && !FRedFactionNativeDeadline::Elapsed(Now, NativeOriginalIdleVariationDeadline))
                    Diagnose(TEXT("Native idle action cannot launch before its retained deadline; optional438B80 refresh effects are unavailable."));
                else Diagnose(TEXT("Native438B80 idle-variation effects are unavailable."));
                //An unrepresented ignored helper may refresh1370 even when
                //its action deadline is not elapsed. Never keep stale-known.
                bNativeOriginalIdleVariationDeadlineKnown = false;
            }
            else Diagnose(TEXT("Native438B80 idle-variation effects are unavailable."));
            ++Driver->Step; break;
        case 6:
            if (PreviewEnemyOriginalTargetCommonIdentity != 0 || !PreviewEnemyCombatTargetPawn.IsExplicitlyNull())
                Diagnose(TEXT("Native40BC00/action22-gated target facing is unavailable."));
            //Known NULL target makes the pure action predicates irrelevant to
            //the absence of a facing side effect. Continue independent route.
            ++Driver->Step; break;
        case 7:
            if (PreviewEnemyOriginalSecondaryNumericState == 12)
            {
                bool Elapsed = false;
                if (!ReadDecodedOriginalAIAlarmDeadline(Elapsed, Error) || !Current()) return Finish(Error);
                if (Elapsed)
                {
                    if (!State->bGotoDestinationKnown) return Finish(TEXT("Native mode2 persisted raw6EC destination is unknown."));
                    TGuardValue<bool> Retrying(State->bBuildingMode2Retry, true);
                    FVector3f Ignored;
                    const auto Status = RunDecodedOriginalAIDirectedRoute(false, State->GotoDestination,
                        [&](FVector3f& Out) { Out = State->GotoDestination; return Current(); }, Lease, Ignored, Error);
                    if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged && Local())
                    { Driver->bRevoked = true; Driver->BuildTicket.Request.Reset(); return Finish(TEXT("The mode2 retry request/scratch lease was revoked.")); }
                    if (!Current()) return Finish(Error);
                    const auto Built = State->LastDirectedBuild;
                    if (!Built.bNativeResultKnown || !Built.bEffectsComplete) return Finish(Built.Diagnostic);
                    Driver->bRouteBuildKnown = true; Driver->bRouteBuildAccepted = Built.bNativeAccepted;
                    Driver->Step = 8; break;
                }
            }
            Driver->Step = 10; break;
        case 8:
            if (Driver->bRouteBuildAccepted)
            {
                if (!Driver->bRetrySecondaryStarted)
                {
                    const bool Ready = ApplyDecodedOriginalAISecondaryState(1, Error);
                    if (!FOriginalAIPanicState::AcceptSecondaryPrefix(*this, Lease)) return Finish(Error);
                    State->DirectiveRevision = Lease.Directive;
                    Driver->bRetrySecondaryStarted = true; Driver->bRetrySecondaryComplete = Ready;
                }
                if (!Current()) return Finish(Error);
                if (!Driver->bRetrySecondaryComplete)
                {
                    int32 Seconds = 0;
                    if (!Lease.Level->TryReadNativeAISecondsTruncated(Seconds) || !Current()) return Finish(TEXT("Native mode2 retry secondary timestamp is unavailable."));
                    PreviewEnemyOriginalSecondaryTimeSeconds = Seconds; bPreviewEnemyOriginalSecondaryTimeKnown = true;
                    Driver->bRetrySecondaryComplete = true;
                }
                Driver->Step = 10; break;
            }
            if (!Driver->bRetryDeadlineArmed)
            {
                if (!ArmDecodedOriginalAIAlarmRetryDeadline(1000, Error) || !Current()) return Finish(Error);
                Driver->bRetryDeadlineArmed = true;
            }
            ++Driver->Step; break;
        case 9:
        {
            const auto ReadNow = [&](int32& Now)
            { return Current() && State->Clock(Now) && Current() ? ERedFactionOriginalAIRouteResult::Following :
                (Local() ? ERedFactionOriginalAIRouteResult::Unavailable : ERedFactionOriginalAIRouteResult::OwnerChanged); };
            const auto Reset = Driver->bRetryResetStarted ? State->Route.ResumeNativeReset(Driver->RetryReset, ReadNow) : State->Route.ResetNative(ReadNow);
            if (!Local()) return Finish(TEXT("Native mode2 retry reset was superseded."));
            if (Reset.Status == ERedFactionOriginalAIRouteResult::OwnerChanged)
            { Driver->bRevoked = true; return Finish(Reset.Diagnostic); }
            Driver->bRetryResetStarted = true; Driver->RetryReset = Reset.Receipt;
            if (!Reset.Receipt.bEffectsComplete) return Finish(Reset.Diagnostic);
            ++Driver->Step; break;
        }
        case 10:
            if (PreviewEnemyOriginalSecondaryNumericState == 1 || State->Route.HasPendingDirectedUpdate())
            {
                if (!State->bGotoDestinationKnown) return Finish(TEXT("Native mode2 has no captured raw6EC destination; no UE navigation fallback is permitted."));
                FVector3f Target;
                const auto Status = RunDecodedOriginalAIDirectedRoute(true, State->GotoDestination,
                    [&](FVector3f& Out) { Out = State->GotoDestination; return Current(); }, Lease, Target, Error);
                if (!Current()) return Finish(Error);
                if (Status == ERedFactionOriginalAIRouteResult::OwnerChanged)
                { Driver->bRevoked = true; Driver->BuildTicket.Request.Reset(); return Finish(TEXT("Native mode2 route operation/scratch lease was revoked.")); }
                if (Status == ERedFactionOriginalAIRouteResult::Following || Status == ERedFactionOriginalAIRouteResult::NoRoute)
                {
                    Driver->CommittedEffects |= RedFactionGotoNativeRouteAdvanced;
                    if (State->bLastDirectedHostMotionRequested) Driver->CommittedEffects |= RedFactionGotoHostMotionRequested;
                }
                else
                {
                    if (State->Route.HasPendingDirectedUpdate())
                        return Finish(Error.IsEmpty() ? TEXT("Native mode2 route update retains an incomplete effect frontier.") : Error);
                    Diagnose(Error.IsEmpty() ? TEXT("Native mode2 route/motion provider is unavailable.") : Error);
                }
            }
            else if (CharacterMetadata.bAmbientEntityClass)
                Diagnose(TEXT("Native ambient mode2 wait/random-route continuation is unavailable."));
            ++Driver->Step; break;
        case 11:
            //The independent speech leaves are not supplied by panic cadence
            //AI+4E4. Preserve their distinct born timers and do not invent flags,
            //voice handles, duration, holster or persona-slot providers.
            if (CharacterMetadata.bHumanoidEntityClass)
            {
                Diagnose(TEXT("Native404CF0 nearby-player flag/holster/voice provider is unavailable."));
                int32 Now = 0;
                if (!State->Clock(Now) || !Current()) return Finish(TEXT("Native mode2 speech deadline clock is unavailable."));
                if (FRedFactionNativeDeadline::Elapsed(Now, State->Mode2HummingDeadline4D8))
                    Diagnose(TEXT("Native404BB0 idle voice/persona8/duration continuation is unavailable."));
            }
            ++Driver->Step; break;
        case 12:
        {
            int32 Now = 0;
            if (!State->Clock(Now) || !Current()) return Finish(TEXT("Native AI+4DC restoration deadline clock is unavailable."));
            if (FRedFactionNativeDeadline::Elapsed(Now, State->Mode2RestoreDeadline4DC))
            {
                if (!CompleteMode(4, Error)) return Finish(Error);
                State->Mode2RestoreDeadline4DC = -1;
            }
            return Finish(FString(), true);
        }
        default:
            return Finish(TEXT("Native mode2 driver frontier is unavailable."));
        }
    }
    return Finish(TEXT("The retained native mode2 source is unavailable."));
}

bool ARedFactionBrowserCharacter::TickDecodedOriginalAIEvasion()
{
    using namespace RedFactionNativeEvasion;
    const int32 Mode = PreviewEnemyOriginalNumericAIMode;
    if ((Mode != 7 && Mode != 12) || AIPipeline != ERedFactionAIPipeline::Original ||
        !bPreviewEnemyHasOriginalSourceEntity || bCombatDead || bMissionInactive || bPreviewWorldPaused ||
        !HasAuthority() || GetNetMode() == NM_Client) return false;
    const auto State = OriginalAIPanicState;
    if (!State) return false;
    if (State->bEvasionBusy) return true;
    TGuardValue<bool> Busy(State->bEvasionBusy, true);
    FOriginalAICanonicalWriteLease Lease(*this);
    const uint64 Identity = PreviewEnemyOriginalTargetCommonIdentity;
    const uint64 Revision = PreviewEnemyCombatTargetRevision;
    const auto Pawn = PreviewEnemyCombatTargetPawn;
    const auto Current = [&]()
    {
        return Lease.Current(*this) && State->IsCurrent(false) && Lease.LocalCurrent(*this) &&
            PreviewEnemyOriginalTargetCommonIdentity == Identity && PreviewEnemyCombatTargetRevision == Revision &&
            PreviewEnemyCombatTargetPawn == Pawn;
    };
    bool Committed = false;
    const auto Stop = [&](const FString& Reason)
    {
        if (Lease.LocalCurrent(*this) && State->EvasionDiagnostic != Reason)
        {
            State->EvasionDiagnostic = Reason;
            UE_LOG(LogTemp, Warning, TEXT("Original AI mode%d uid=%lld incomplete: %s"),
                Mode, PreviewEnemySourceEntityUid, *Reason);
        }
        // Preserve the existing Original host combat adapter only when
        // no native transition was committed and ownership is unchanged.
        return Committed || !Current();
    };
    if (!Current()) return Stop(TEXT("Evasion body or source unavailable."));
    // 435D30. The presentation adapter tracks the resolved action, not
    // the general damage cooldown or an unrelated active animation.
    if (Mode == 7 && !OriginalDamageFlinchAction.IsEmpty())
    {
        if (IsActionAnimationActive(OriginalDamageFlinchAction) || !Current()) return true;
        OriginalDamageFlinchAction.Reset();
    }
    ARedFactionBrowserCharacter* Target = nullptr;
    int32 Type = INDEX_NONE;
    const auto* Registry = URedFactionBurnWorldSubsystem::Find(this);
    if (Identity)
    {
        if (!Registry || !Registry->ResolveCommonBodyIdentity(Identity, Target, Type) || !Current())
            return Stop(TEXT("Retained COMMON target resolution unavailable."));
    }
    else if (!Pawn.IsExplicitlyNull() || bPreviewEnemyHasCombatTarget)
        return Stop(TEXT("Host combat target has no native identifier."));
    FString Error;
    const auto Entry = Enter(Mode, PreviewEnemyOriginalSecondaryNumericState, 0, Target != nullptr, Type);
    if (Entry == EEntry::Return) return true;
    if (Entry == EEntry::Restore)
    {
        Committed = true;
        int32 Applied = Mode;
        const bool Restored = RestoreDecodedOriginalAISavedStateWithoutRoute(Lease, Applied, Error, Current);
        if (Lease.LocalCurrent(*this)) State->DirectiveRevision = Lease.Directive;
        return Restored ? true : Stop(Error);
    }
    State->DirectiveRevision = Lease.Directive;
    const auto StillTarget = [&]()
    {
        return Current() && IsValid(Target) && Registry && Registry == URedFactionBurnWorldSubsystem::Find(this) &&
            Registry->IsCommonBodyIdentityCurrent(Target, Identity) && Current();
    };
    const auto RefreshProbes = [&]()
    {
        int32 Now = 0;
        if (!State->bTargetAcquisitionDeadlineKnown || !State->Clock(Now) || !StillTarget()) return false;
        if (!FRedFactionNativeDeadline::Elapsed(Now, State->TargetAcquisitionDeadline294))
            return State->bProbesReady;
        bool NoFireThrough = false;
        uint32 Draw = 0;
        if (!CaptureOriginalProbeWeapon(NoFireThrough,Error) || !StillTarget() ||
            !TryReadRedFactionNativeRandom15(this,Draw,Error) || !StillTarget() || !State->Clock(Now) || !StillTarget())
            return false;
        const int32 Delay = 200 + int32(Draw % 200);
        State->TargetAcquisitionDeadline294 = FRedFactionNativeDeadline::Arm(Now, NoFireThrough ? Delay/2 : Delay);
        State->bProbesReady = false;
        const uint32 Mask = NoFireThrough ? 0x21u : 0x27u;
        FVector3f Eye, Common, Alternate;
        float OwnRadius = 0, OtherRadius = 0;
        if (!CaptureDecodedEntitySpeechReferencePointRF(Eye,Error) || !StillTarget() ||
            Target->CaptureDecodedOriginalAICommonPositionRF(Common).Status != RedFactionOriginalFacing::EStatus::Ready ||
            !StillTarget() || !GetDecodedOriginalAICommonModelRadius(OwnRadius) ||
            !StillTarget() || !Target->GetDecodedOriginalAICommonModelRadius(OtherRadius) || !StillTarget()) return false;
        const float Radius = FMath::Max(OwnRadius, OtherRadius) + 0.1f;
        bool Hit = false;
        if (!QueryOriginalFilteredSegment(Eye,Common,Radius,Mask,Target,Hit,Error) || !StillTarget()) return false;
        State->Probe668 = Hit ? 0 : 1;
        Alternate = Common;
        if (Type == 0 && (!Target->CaptureDecodedEntitySpeechReferencePointRF(Alternate,Error) || !StillTarget())) return false;
        if (!QueryOriginalFilteredSegment(Eye,Alternate,Radius,Mask,Target,Hit,Error) || !StillTarget()) return false;
        State->Probe669 = Hit ? 0 : 1;
        State->bProbesReady = true;
        return true;
    };
    const auto StepRoute = [&](int32& Result)
    {
        Result = -1;
        const int32 Cursor = State->Route.GetCurrentIndex();
        if (Cursor < 0 || Cursor > State->Route.GetPathCount()) return true;
        const auto Controls = State->Route.GetNativeControls();
        int32 Now = 0;
        if (!Controls.bWaitDeadlineKnown || !State->Clock(Now) || !StillTarget()) return false;
        Result = 0;
        if (!FRedFactionNativeDeadline::Elapsed(Now, Controls.WaitDeadline134))
            return Controls.WaitingFacing138.IsZero();
        if (Controls.MoverWaitHandle144 != INDEX_NONE || !State->bBound) return false;
        FVector3f Point;
        const auto Status = State->Route.Update(*State,Point);
        if (!StillTarget()) return false;
        if (Status == ERedFactionOriginalAIRouteResult::NoRoute) return true;
        if (Status != ERedFactionOriginalAIRouteResult::Following) return false;
        const FVector Goal = RedFactionCharacterPanicPrivate::ToWorld(Lease.Level->GetActorTransform(),Point);
        FVector3f Look = Point;
        if ((PreviewEnemyOriginalGotoOwnerFlagMask & 8u) && !State->ResolveTargetFacingPointRF(Look,false)) return false;
        if (!StillTarget() || !TurnOriginalAIBodyToward(Look).bCompleted || !StillTarget()) return false;
        AddMovementInput((Goal-GetActorLocation()).GetSafeNormal2D(),1.0f);
        Committed = true;
        return StillTarget();
    };
    if (Entry == EEntry::Follow)
    {
        if (CharacterMetadata.bNativeWalkClass)
        {
            // 437F00 tests descriptor3/8, then Use=vehicle and no ground material.
            TSharedPtr<RedFactionOriginalFacing::FState> Cell;
            if (CaptureDecodedOriginalAIFacingCell(Cell, Error) != RedFactionOriginalFacing::EStatus::Ready ||
                !Current() || !Cell || Cell->bRetired || Cell->bBatchPending || !Cell->bPhysicalContinuityKnown ||
                !Cell->Values.Descriptor.bKnown)
                return Stop(TEXT("Mode7 requires a current movement descriptor."));
            const auto& Values = Cell->Values;
            const int32 Descriptor = Values.Descriptor.Index;
            if (Descriptor != 3 && Descriptor != 8)
            {
                if (Values.Material4992 == INDEX_NONE && !Values.Class.Use436.bKnown)
                    return Stop(TEXT("Mode7 vehicle classification unavailable."));
                if (Values.Material4992 != INDEX_NONE || Values.Class.Use436.Value != 1)
                {
                    if (!State->ApplyPanicMovementReset() || !Current())
                        return Stop(TEXT("Mode7 movement reset incomplete."));
                }
            }
        }
        int32 Result = -1;
        if (!StepRoute(Result)) return Stop(TEXT("Mode7 route motion provider unavailable."));
        if (AfterRoute(Mode,Result) == ERoute::ReactionProbes)
        {
            if (!RefreshProbes()) return Stop(Error.IsEmpty() ? TEXT("Mode7 probe owner unavailable.") : Error);
            if (State->Probe668 || State->Probe669)
            {
                if (!State->bBound)
                {
                    const uint64 Epoch = State->Route.GetMutationEpoch();
                    auto Scene = Lease.Level->GetOriginalAINavigationScene(Error);
                    if (!StillTarget() || !Scene || !State->Route.BindSourceScene(Scene,State->Lateral,
                        INDEX_NONE,INDEX_NONE,Epoch,State->LifeToken,Error)) return Stop(Error);
                    State->Level = Lease.Level;
                    State->Generation = Lease.Generation;
                    State->PublicationEpoch = Lease.Publication;
                    State->bBound = true;
                }
                const auto Built = State->Route.BuildAvoidRoute(*State);
                if (!StillTarget()) return true;
                if (Built == ERedFactionOriginalAIRouteResult::Following) return true;
                if (Built != ERedFactionOriginalAIRouteResult::NoRoute) return Stop(TEXT("Avoidance route unavailable."));
            }
            return Stop(TEXT("Mode7 reaction requires 40B2D0/40BA80."));
        }
        return Stop(TEXT("Mode7 AI+250 deadline owner unavailable."));
    }
    if (Entry == EEntry::CheckCover)
    {
        FVector3f OwnerPoint, TargetPoint;
        bool Blocked = false;
        if (!StillTarget() || !CaptureDecodedEntitySpeechReferencePointRF(OwnerPoint, Error) ||
            !StillTarget() || !Target->CaptureDecodedEntitySpeechReferencePointRF(TargetPoint, Error) ||
            !StillTarget() || !Lease.Level->QueryImportedNativeMode12CoverRF(OwnerPoint, TargetPoint, Blocked, Error) ||
            !StillTarget()) return Stop(Error.IsEmpty() ? TEXT("Mode12 reference or cover provider unavailable.") : Error);
        bool HasRecords = false, Crouched = false;
        float LowerBy = 0;
        if (!Blocked)
        {
            if (!ResolveOriginalCoverStance(false,HasRecords,LowerBy,Crouched,Error) || !StillTarget())
                return Stop(Error.IsEmpty() ? TEXT("Crouch pose unavailable.") : Error);
            if (HasRecords)
            {
                OwnerPoint.Y -= LowerBy;
                if (!Lease.Level->QueryImportedNativeMode12CoverRF(OwnerPoint,TargetPoint,Blocked,Error) ||
                    !StillTarget()) return Stop(Error);
                if (Blocked)
                {
                    State->CoverState24C = 1;
                    Committed = true;
                    if (!ResolveOriginalCoverStance(true,HasRecords,LowerBy,Crouched,Error) ||
                        !Crouched || !StillTarget()) return Stop(Error);
                }
            }
        }
        else State->CoverState24C = 2;
        if (Blocked)
        {
            Committed = true;
            if (!ResetDecodedOriginalAIRoute(Lease, Error) || !StillTarget()) return Stop(Error);
            PreviewEnemyOriginalGotoOwnerFlagMask |= 0x4000u;
        }
        else
        {
            int32 Result = -1;
            if (!StepRoute(Result)) return Stop(TEXT("Mode12 route motion unavailable."));
            if (AfterRoute(Mode,Result) == ERoute::Return) return true;
        }
        Committed = true;
        const bool Written = ApplyDecodedOriginalAISecondaryState(0, Error);
        if (!Lease.AcceptSecondaryWrite(*this) || !Written || !StillTarget()) return Stop(Error);
        int32 Duration = 0, Now = 0;
        State->PickupRecoveryDeadline = -1;
        if (!TryReadRedFactionNativeRandomInclusiveInt32(this, 2000, 5000, Duration, Error) ||
            !StillTarget() || !State->Clock(Now) || !StillTarget())
            return Stop(TEXT("Mode12 secondary release committed, AI+23C deadline unavailable."));
        State->PickupRecoveryDeadline = FRedFactionNativeDeadline::Arm(Now, Duration);
    }
    if (!RefreshProbes()) return Stop(Error.IsEmpty() ? TEXT("Mode12 filtered probes unavailable.") : Error);
    FVector3f Look;
    if (!State->ResolveTargetFacingPointRF(Look,true) || !StillTarget() ||
        !TurnOriginalAIBodyToward(Look).bCompleted || !StillTarget()) return Stop(TEXT("Mode12 facing unavailable."));
    bool Records = false, Crouched = false;
    float Lower = 0;
    if (!State->CoverState24C.IsSet() || !ResolveOriginalCoverStance(false,Records,Lower,Crouched,Error) ||
        !StillTarget()) return Stop(TEXT("Mode12 cover state unavailable."));
    const int32 Cover = State->CoverState24C.GetValue();
    const auto Arm = [&](int32 Low,int32 High)
    {
        int32 Delay = 0, Now = 0;
        if (!TryReadRedFactionNativeRandomInclusiveInt32(this,Low,High,Delay,Error) ||
            !StillTarget() || !State->Clock(Now) || !StillTarget()) return false;
        State->PickupRecoveryDeadline = FRedFactionNativeDeadline::Arm(Now,Delay);
        return true;
    };
    if (RefreshCover(Crouched,Cover,State->Probe668,State->Probe669) && !Arm(1500,2500)) return Stop(Error);
    int32 Now = 0;
    if (!State->Clock(Now) || !StillTarget()) return true;
    if (!ToggleCover(Cover,FRedFactionNativeDeadline::Elapsed(Now,State->PickupRecoveryDeadline),
        PreviewEnemyOriginalGotoOwnerFlagMask,Arm,[&]() { TryStartEquippedWeaponReload(); }) || !StillTarget())
        return Stop(TEXT("Mode12 reload transition interrupted."));
    return Stop(TEXT("Mode12 corridor and weapon dispatch still use the host combat adapter."));
}

bool ARedFactionBrowserCharacter::QueryOriginalFilteredSegment(const FVector3f& Start,
    const FVector3f& End, float Radius, uint32 Mask, const ARedFactionBrowserCharacter* Excluded,
    bool& Blocked, FString& Error) const
{
    using E = ERedFactionNativeEntityRosterStatus;
    auto* Level = GetDecodedBurnLevelActor();
    const auto* Registry = URedFactionBurnWorldSubsystem::Find(this);
    if (!IsValid(Level) || !Registry || !FMath::IsFinite(Radius) || Start.ContainsNaN() ||
        End.ContainsNaN() || (Mask != 1 && Mask != 3 && Mask != 0x21 && Mask != 0x27)) return false;
    const auto Frame = Level->GetActorTransform();
    const auto Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
    const auto Generation = Level->GetImportedLevelGeneration();
    const auto Current = [&]()
    {
        return IsValid(Level) && Level == GetDecodedBurnLevelActor() && Level->IsImportedRuntimeGeometryPublished() &&
            Level->GetImportedLevelGeneration() == Generation && Level->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
            Level->GetActorTransform().Equals(Frame,0) && Registry == URedFactionBurnWorldSubsystem::Find(this);
    };
    // For bit1 with null hit output the OR result is already known on a solid hit.
    bool Solid = false;
    if (!(Mask == 1 ? Level->QueryImportedNativePickupObstruction(
        RedFactionCharacterPanicPrivate::ToWorld(Frame,Start), RedFactionCharacterPanicPrivate::ToWorld(Frame,End),Solid,Error)
        : Mask == 3 ? Level->QueryImportedNativeAISightObstructionRF(Start,End,Solid,Error)
        : Level->QueryImportedProbeGeometryRF(Start,End,Mask,Solid,Error)) || !Current()) return false;
    if (Solid) { Blocked = true; return true; }
    FRedFactionNativeEntityRosterLease Roster;
    uint64 Key = 0;
    if (Registry->CaptureNativeEntityRoster(Level,Roster,Key,Error) != E::Ready || !Current()) return false;
    TSet<uint64> Seen;
    while (Key)
    {
        if (Seen.Contains(Key)) return false;
        Seen.Add(Key);
        TWeakObjectPtr<ARedFactionBrowserCharacter> Candidate;
        if (Registry->ResolveNativeEntity(Roster,Key,Candidate,Error) != E::Ready || !Candidate.IsValid()) return false;
        if (!Excluded || (Candidate.Get() != this && Candidate.Get() != Excluded))
        {
            TSharedPtr<RedFactionOriginalFacing::FState> Cell;
            if (Candidate->CaptureDecodedOriginalAIFacingCell(Cell,Error) != RedFactionOriginalFacing::EStatus::Ready ||
                !Current() || !Candidate.IsValid() || !Cell || Cell->bBatchPending || !Cell->bPhysicalContinuityKnown ||
                !Cell->Values.Physics.bKnown) return false;
            const auto& V = Cell->Values;
            if (RedFactionNativeEvasion::AdmitsModel(Radius,V.Physics.Radius384,Candidate->IsMissionInactive(),
                false,V.CommonFlags124 & V.CommonFlags124KnownMask,false) &&
                DoesRedFactionNativeGeometrySegmentTouchBounds(V.BoundsMinimum400,V.BoundsMaximum412,Start,End))
            {
                Error = TEXT("Filtered segment reached an entity requiring animated model collision.");
                return false;
            }
        }
        uint64 Next = 0;
        if (Registry->GetNativeEntityNext(Roster,Key,Next,Error) != E::Ready || !Current()) return false;
        Key = Next;
    }
    // Unrepresented lists must not silently turn an unresolved model hit into a miss.
    if (!Level->ImportedLevel.Clutters.IsEmpty())
    { Error = TEXT("Filtered segment requires the clutter model list."); return false; }
    for (TActorIterator<ARedFactionCorpseActor> It(GetWorld()); It; ++It)
        if (*It != Excluded) { Error = TEXT("Filtered segment requires corpse model collision."); return false; }
    if (!Current()) return false;
    Blocked = false;
    return true;
}
