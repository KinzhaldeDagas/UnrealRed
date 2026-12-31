#include "RedFactionAIController.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISenseConfig_Damage.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Perception/AISense_Damage.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "RedFactionAIRouteObstacle.h"
#include "RedFactionAutonomy.h"
#include "RedFactionBrowserCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    bool IsUsableThreatLocation(const FVector& Location)
    {
        return !Location.ContainsNaN() && FAISystem::IsValidLocation(Location);
    }
}

void URedFactionAIPerceptionComponent::ResetRuntimePerception(const bool bRenewListener)
{
    // ForgetAll clears processed data and this array holds component delivery.
    // UE also queues delayed hearing in the perception system, addressed to a
    // listener ID. Retire that ID so old-body events cannot reach a new life.
    StimuliToProcess.Reset();
    ForgetAll();
    if (UAIPerceptionSystem* System = UAIPerceptionSystem::GetCurrent(GetWorld()))
    {
        System->UnregisterListener(*this);
        if (bRenewListener && IsRegistered())
        {
            // Keep a valid listener for ConfigureSense/OnListenerConfigUpdated.
            // Direct listener rotation preserves component/source registration;
            // CleanUp would also unregister the body as a stimuli source.
            System->UpdateListener(*this);
        }
    }
}

void URedFactionAIPerceptionComponent::OnUnregister()
{
    ResetRuntimePerception(false);
    Super::OnUnregister();
}

ARedFactionAIController::ARedFactionAIController(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<URedFactionPathFollowingComponent>(TEXT("PathFollowingComponent")))
{
    AIPerceptionComponent = CreateDefaultSubobject<URedFactionAIPerceptionComponent>(TEXT("AIPerception"));
    SightConfig = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("SightConfig"));
    HearingConfig = CreateDefaultSubobject<UAISenseConfig_Hearing>(TEXT("HearingConfig"));
    DamageConfig = CreateDefaultSubobject<UAISenseConfig_Damage>(TEXT("DamageConfig"));

    const FRedFactionAIPipelineProfile UnrealProfile =
        FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal);
    SightConfig->SightRadius = UnrealProfile.SightRadiusCentimeters;
    SightConfig->LoseSightRadius = UnrealProfile.LoseSightRadiusCentimeters;
    SightConfig->PeripheralVisionAngleDegrees = UnrealProfile.PeripheralVisionHalfAngleDegrees;
    SightConfig->DetectionByAffiliation.bDetectEnemies = true;
    SightConfig->DetectionByAffiliation.bDetectFriendlies = true;
    SightConfig->DetectionByAffiliation.bDetectNeutrals = true;
    SightConfig->SetMaxAge(UnrealProfile.ThreatMemorySeconds);

    HearingConfig->HearingRange = UnrealProfile.HearingRangeCentimeters;
    HearingConfig->DetectionByAffiliation.bDetectEnemies = true;
    HearingConfig->DetectionByAffiliation.bDetectFriendlies = true;
    HearingConfig->DetectionByAffiliation.bDetectNeutrals = true;
    HearingConfig->SetMaxAge(UnrealProfile.ThreatMemorySeconds);
    DamageConfig->SetMaxAge(UnrealProfile.ThreatMemorySeconds);
    SightConfig->SetStartsEnabled(false);
    HearingConfig->SetStartsEnabled(false);
    DamageConfig->SetStartsEnabled(false);

    AIPerceptionComponent->ConfigureSense(*SightConfig);
    AIPerceptionComponent->ConfigureSense(*HearingConfig);
    AIPerceptionComponent->ConfigureSense(*DamageConfig);
    AIPerceptionComponent->SetDominantSense(UAISense_Sight::StaticClass());
    SetPerceptionComponent(*AIPerceptionComponent);
    bSetControlRotationFromPawnOrientation = false;
}

void ARedFactionAIController::BeginPlay()
{
    Super::BeginPlay();
    bUnrealMovementRuntimeEndedPlay = false;
    if (AIPerceptionComponent)
    {
        AIPerceptionComponent->OnTargetPerceptionUpdated.AddUniqueDynamic(
            this,
            &ARedFactionAIController::HandleTargetPerceptionUpdated);
    }
    // Reentry renews the listener and applies any backend selected while this
    // retained controller was retired. The reset's temporary guard owns itself.
    SetAIPipeline(AIPipeline);
}

void ARedFactionAIController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    bUnrealMovementRuntimeEndedPlay = true;
    ClearUnrealCoverMove();
    ClearUnrealWeaponScavenging();
    ClearUnrealInvestigation();
    ClearUnrealSearch();
    ClearUnrealEvasion();
    ClearUnrealFlank();
    if (AIPerceptionComponent)
    {
        AIPerceptionComponent->OnTargetPerceptionUpdated.RemoveDynamic(
            this, &ARedFactionAIController::HandleTargetPerceptionUpdated);
        AIPerceptionComponent->ResetRuntimePerception(false);
    }
    ThreatMemoryByPawn.Empty();
    StopMovement();
    ClearFocus(EAIFocusPriority::Gameplay);
    Super::EndPlay(EndPlayReason);
}

void ARedFactionAIController::OnPossess(APawn* InPawn)
{
    Super::OnPossess(InPawn);

    const ARedFactionBrowserCharacter* BrowserCharacter =
        Cast<ARedFactionBrowserCharacter>(InPawn);
    SetAIPipeline(
        BrowserCharacter
            ? BrowserCharacter->GetAIPipeline()
            : ERedFactionAIPipeline::Original);
}

void ARedFactionAIController::OnUnPossess()
{
    Super::OnUnPossess();
    SetAIPipeline(AIPipeline);
}

void ARedFactionAIController::OnMoveCompleted(
    const FAIRequestID RequestID, const FPathFollowingResult& Result)
{
    if (CoverMoveId.IsValid() && RequestID == CoverMoveId)
    {
        ++CoverMoveRevision;
        CoverMoveId = FAIRequestID::InvalidRequest;
        bCoverMoveArrived = Result.IsSuccess();
        if (!bCoverMoveArrived) { ClearUnrealCoverMove(); }
    }
    if (ScavengingMoveId.IsValid() && RequestID == ScavengingMoveId)
    {
        ScavengingMoveId = FAIRequestID::InvalidRequest;
        bScavengingArrived = Result.IsSuccess();
        if (!bScavengingArrived)
        {
            ClearUnrealWeaponScavenging();
        }
    }
    if (Evasion.MoveId.IsValid() && RequestID == Evasion.MoveId)
    {
        // The next update waits here if this is safe, or else plans again.
        Evasion.MoveId = FAIRequestID::InvalidRequest;
    }
    if (Flank.MoveId.IsValid() && RequestID == Flank.MoveId)
    {
        // The next update goes on from here, or ends the flank if it is blocked.
        Flank.MoveId = FAIRequestID::InvalidRequest;
        if (Result.Code == EPathFollowingResult::Aborted) { EndUnrealFlank(); }
    }
    if (Search.MoveId.IsValid() && RequestID == Search.MoveId)
    {
        Search.MoveId = FAIRequestID::InvalidRequest;
        // Someone else stopping the route takes over. A blocked route only
        // costs this one search point.
        if (Result.Code == EPathFollowingResult::Aborted) { EndUnrealSearch(); }
        else if (GetWorld())
        {
            Search.NextStepTime = GetWorld()->GetTimeSeconds() + (Result.IsSuccess() ? UnrealSearchLookSeconds : 0.0);
        }
    }
    // UE resets its current request before broadcasting completion. Match the
    // captured owner id so stale completions cannot retire a replacement route.
    if (InvestigationMoveId.IsValid() && RequestID == InvestigationMoveId)
    {
        ++InvestigationStateRevision;
        InvestigationMoveId = FAIRequestID::InvalidRequest;
        bInvestigationArrived = Result.IsSuccess() && IsUnrealInvestigationPawnAvailable(InvestigationPawn.Get());
        if (!bInvestigationArrived && GetWorld())
        {
            NextInvestigationQueryTime = GetWorld()->GetTimeSeconds() + FMath::Max(
                FRedFactionAIPipelineProfile::ForPipeline(AIPipeline).TacticalQueryIntervalSeconds, 0.1f);
        }
    }
    Super::OnMoveCompleted(RequestID, Result);
}

void ARedFactionAIController::SetAIPipeline(
    const ERedFactionAIPipeline NewPipeline)
{
    TGuardValue<bool> BlockMovementRequests(bUnrealMovementRequestsBlocked, true);
    ClearUnrealCoverMove();
    ClearUnrealWeaponScavenging();
    NextScavengingObservationTime = 0.0;
    ClearUnrealInvestigation();
    ClearUnrealSearch();
    ClearUnrealEvasion();
    ClearUnrealFlank();
    KnownExplosives.Reset();
    NextExplosiveScanTime = 0.0;
    PatrolVisits.Reset();
    PatrolLength = 0.0f;
    PatrolTime = -1000.0;
    NextFlankTime = 0.0;
    const ARedFactionBrowserCharacter* ControlledCharacter = Cast<ARedFactionBrowserCharacter>(GetPawn());
    AIPipeline = ControlledCharacter && ControlledCharacter->IsLocalMultiplayerBot()
        ? ERedFactionAIPipeline::Unreal : ResolveRedFactionAIPipeline(NewPipeline);
    // Alt AI plans around whatever it recently ran into. Other backends keep
    // the engine's own filter and block detection.
    DefaultNavigationFilterClass = AIPipeline == ERedFactionAIPipeline::Unreal
        ? URedFactionAltAINavigationFilter::StaticClass() : nullptr;
    if (auto* Following = Cast<URedFactionPathFollowingComponent>(GetPathFollowingComponent()))
    {
        Following->SetAltAIBlockDetection(AIPipeline == ERedFactionAIPipeline::Unreal);
    }
    // An owned-route abort may have synchronously ended this controller's
    // play lifetime. Preserve the selected backend for reentry, but do not
    // renew a perception listener that EndPlay just retired.
    if (bUnrealMovementRuntimeEndedPlay) { return; }
    const FRedFactionAIPipelineProfile Profile =
        FRedFactionAIPipelineProfile::ForPipeline(AIPipeline);
    const bool bHasControlledPawn = IsValid(GetPawn());

    if (AIPerceptionComponent)
    {
        // Possession, respawn, streaming reconfiguration and runtime backend
        // switches all pass through this setter. Flush engine-owned stimuli as
        // well as our utility memory so a replacement body cannot inherit a
        // target from the previous lifecycle.
        AIPerceptionComponent->ResetRuntimePerception();
        SightConfig->SetMaxAge(Profile.ThreatMemorySeconds);
        HearingConfig->SetMaxAge(Profile.ThreatMemorySeconds);
        DamageConfig->SetMaxAge(Profile.ThreatMemorySeconds);
        // OnRegister rebuilds the filter from these configs. Keep a component
        // re-registration consistent with the currently selected backend.
        SightConfig->SetStartsEnabled(bHasControlledPawn && Profile.bUseUnrealPerception);
        HearingConfig->SetStartsEnabled(bHasControlledPawn && Profile.bUseUnrealHearing);
        DamageConfig->SetStartsEnabled(bHasControlledPawn && Profile.bUseUnrealDamageSense);
        AIPerceptionComponent->ConfigureSense(*SightConfig);
        AIPerceptionComponent->ConfigureSense(*HearingConfig);
        AIPerceptionComponent->ConfigureSense(*DamageConfig);
        AIPerceptionComponent->SetSenseEnabled(
            UAISense_Sight::StaticClass(),
            bHasControlledPawn && Profile.bUseUnrealPerception);
        AIPerceptionComponent->SetSenseEnabled(
            UAISense_Hearing::StaticClass(),
            bHasControlledPawn && Profile.bUseUnrealHearing);
        AIPerceptionComponent->SetSenseEnabled(
            UAISense_Damage::StaticClass(),
            bHasControlledPawn && Profile.bUseUnrealDamageSense);
        if (bHasControlledPawn && Profile.bUseUnrealPerception)
        {
            AIPerceptionComponent->RequestStimuliListenerUpdate();
        }
    }

    StopMovement();
    ClearFocus(EAIFocusPriority::Gameplay);
    // This setter is also the respawn/stream reconfiguration boundary. A
    // same-pipeline call must not carry a dead body's target or cover intent
    // into the replacement character.
    ThreatMemoryByPawn.Reset();
}

APawn* ARedFactionAIController::ResolveUnrealCombatTarget(
    const float MaximumDistanceCentimeters,
    const APawn* CurrentTarget)
{
    UWorld* World = GetWorld();
    APawn* ControlledPawn = GetPawn();
    if (AIPipeline != ERedFactionAIPipeline::Unreal ||
        !World ||
        !ControlledPawn ||
        !FMath::IsFinite(MaximumDistanceCentimeters) ||
        MaximumDistanceCentimeters <= 0.0f)
    {
        return nullptr;
    }

    const FRedFactionAIPipelineProfile Profile =
        FRedFactionAIPipelineProfile::ForPipeline(AIPipeline);
    const double NowSeconds = World->GetTimeSeconds();
    PruneThreatMemory(NowSeconds, Profile.ThreatMemorySeconds);

    const float MaximumDistanceSquared = FMath::Square(
        FMath::Max(MaximumDistanceCentimeters, 0.0f));
    TArray<APawn*, TInlineAllocator<8>> CandidatePawns;
    const auto AddCandidate =
        [this, &CandidatePawns](APawn* Candidate)
    {
        if (!IsEligibleUnrealCombatTarget(Candidate))
        {
            return;
        }
        CandidatePawns.AddUnique(Candidate);
    };

    TArray<AActor*> PerceivedActors;
    if (AIPerceptionComponent)
    {
        AIPerceptionComponent->GetCurrentlyPerceivedActors(
            nullptr,
            PerceivedActors);
        for (AActor* PerceivedActor : PerceivedActors)
        {
            AddCandidate(Cast<APawn>(PerceivedActor));
        }
    }

    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator();
         Iterator;
         ++Iterator)
    {
        const APlayerController* PlayerController = Iterator->Get();
        AddCandidate(PlayerController ? PlayerController->GetPawn() : nullptr);
    }
    const ARedFactionBrowserCharacter* LocalBot = Cast<ARedFactionBrowserCharacter>(ControlledPawn);
    if (LocalBot && LocalBot->IsLocalMultiplayerBot())
    {
        // Enumerating identities does not reveal live coordinates: selection
        // below still requires a current sensory observation or bounded memory.
        for (TActorIterator<APawn> Iterator(World); Iterator; ++Iterator)
        {
            AddCandidate(*Iterator);
        }
    }

    TArray<FRedFactionAltAITargetCandidate, TInlineAllocator<8>> Candidates;
    TMap<int32, APawn*> PawnByStableIdentifier;
    for (APawn* CandidatePawn : CandidatePawns)
    {
        FVector SightLocation, SightVelocity;
        float SightAgeSeconds = 0.0f;
        const bool bVisible = GetUnrealSightObservation(
            CandidatePawn, SightLocation, SightVelocity, SightAgeSeconds);

        const FThreatMemory* Memory = ThreatMemoryByPawn.Find(CandidatePawn);
        const float SecondsSinceSensed = Memory &&
            Memory->LastSensedTimeSeconds >= 0.0
            ? static_cast<float>(FMath::Max(
                NowSeconds - Memory->LastSensedTimeSeconds,
                0.0))
            : TNumericLimits<float>::Max();
        const bool bWithinMemory = Memory && SecondsSinceSensed <= Profile.ThreatMemorySeconds;
        // Queries never manufacture an observation or renew its timestamp.
        // A stored one-shot hearing stimulus can remain "current" in UE;
        // our own observation deadline still bounds its utility and lifetime.
        const bool bCurrentlySensed = bWithinMemory && AIPerceptionComponent &&
            AIPerceptionComponent->HasAnyCurrentStimulus(*CandidatePawn);
        const bool bObservable = bVisible || bWithinMemory;
        if (!bObservable)
        {
            continue;
        }
        if (!HasLocalMultiplayerReactionElapsed(CandidatePawn))
        {
            continue;
        }

        // Hearing, damage and remembered targets are evaluated at the last
        // sensed position. Reading the pawn's live transform here would let an
        // AI track an unseen player through walls and switch weapons as that
        // player moved silently.
        const FVector CandidateLocation = bVisible ? SightLocation : Memory->LastKnownLocation;
        if (!IsUsableThreatLocation(CandidateLocation))
        {
            continue;
        }
        const double DistanceSquared = FVector::DistSquared(
            ControlledPawn->GetActorLocation(),
            CandidateLocation);
        if (DistanceSquared > MaximumDistanceSquared)
        {
            continue;
        }

        float ThreatStrength = 0.0f;
        if (Memory && Memory->LastDamageTimeSeconds >= 0.0)
        {
            const double DamageAgeSeconds = FMath::Max(
                NowSeconds - Memory->LastDamageTimeSeconds,
                0.0);
            const float DecaySeconds = FMath::Max(
                Profile.ThreatMemorySeconds * 0.65f,
                0.1f);
            ThreatStrength = FMath::Clamp(
                Memory->AccumulatedDamage / 100.0f,
                0.0f,
                1.0f) * FMath::Exp(
                    -static_cast<float>(DamageAgeSeconds) / DecaySeconds);
        }

        FRedFactionAltAITargetCandidate& Candidate =
            Candidates.AddDefaulted_GetRef();
        Candidate.StableIdentifier = static_cast<int32>(CandidatePawn->GetUniqueID());
        Candidate.DistanceCentimeters = FMath::Sqrt(
            static_cast<float>(DistanceSquared));
        Candidate.HealthFraction = 1.0f;
        if (Memory)
        {
            Candidate.HealthFraction = Memory->LastKnownHealthFraction;
        }
        Candidate.ThreatStrength = ThreatStrength;
        Candidate.SecondsSinceSensed = SecondsSinceSensed;
        Candidate.bEligible = bObservable;
        Candidate.bVisible = bVisible;
        Candidate.bCurrentlySensed = bCurrentlySensed;
        Candidate.bCurrentTarget = bObservable && CandidatePawn == CurrentTarget;
        PawnByStableIdentifier.Add(Candidate.StableIdentifier, CandidatePawn);
    }

    const FRedFactionAltAITargetSelection Selection =
        FRedFactionAltAITargetSelection::Select(
            Candidates,
            MaximumDistanceCentimeters,
            Profile.ThreatMemorySeconds);
    APawn* SelectedPawn = PawnByStableIdentifier.FindRef(Selection.StableIdentifier);
    if (InvestigationTarget.IsValid() && InvestigationTarget.Get() != SelectedPawn)
    {
        ClearUnrealInvestigation();
    }
    return SelectedPawn;
}

bool URedFactionAIPerceptionComponent::ConditionallyStoreSuccessfulStimulus(
    FAIStimulus& StimulusStore, const FAIStimulus& NewStimulus)
{
    // UE otherwise suppresses repeated successful sight notifications even
    // though it replaces the stored position. Ask for a notification only at
    // this real sample-admission boundary, never from a target query.
    const bool bAccepted = NewStimulus.GetAge() <= StimulusStore.GetAge() ||
        StimulusStore.Strength < NewStimulus.Strength;
    const bool bSuperChanged = Super::ConditionallyStoreSuccessfulStimulus(StimulusStore, NewStimulus);
    return bSuperChanged || (bAccepted && NewStimulus.Type == UAISense::GetSenseID<UAISense_Sight>() &&
        NewStimulus.IsValid() && NewStimulus.WasSuccessfullySensed() && !NewStimulus.IsExpired() &&
        IsUsableThreatLocation(NewStimulus.StimulusLocation));
}

bool ARedFactionAIController::IsEligibleUnrealCombatTarget(const APawn* Target) const
{
    if (AIPipeline != ERedFactionAIPipeline::Unreal || !IsValid(GetPawn()) ||
        !IsValid(Target) || Target == GetPawn() || Target->GetWorld() != GetWorld() ||
        Target->IsActorBeingDestroyed() || !Target->IsActorInitialized())
    {
        return false;
    }
    const ARedFactionBrowserCharacter* LocalBot = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (LocalBot && LocalBot->IsLocalMultiplayerBot())
    {
        return RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(LocalBot,Target);
    }
    if (!Target->IsPlayerControlled()) { return false; }
    // IsPlayerControlled only identifies a non-bot PlayerState. A retained
    // state alone does not establish a current player possession.
    const APlayerController* Player = Cast<APlayerController>(Target->GetController());
    if (!IsValid(Player) || Player->GetPawn() != Target)
    {
        return false;
    }
    const ARedFactionBrowserCharacter* Character = Cast<ARedFactionBrowserCharacter>(Target);
    return !Character || Character->IsAltAICombatTargetAvailable();
}

bool ARedFactionAIController::HasLocalMultiplayerReactionElapsed(const APawn* Target) const
{
    const ARedFactionBrowserCharacter* LocalBot = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!LocalBot || !LocalBot->IsLocalMultiplayerBot()) { return true; }
    const FThreatMemory* Memory = IsValid(Target) ? ThreatMemoryByPawn.Find(Target) : nullptr;
    const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0;
    return IsEligibleUnrealCombatTarget(Target) && Memory &&
        Memory->FirstSensedTimeSeconds >= 0.0 && Now >= Memory->FirstSensedTimeSeconds &&
        Now - Memory->FirstSensedTimeSeconds >=
            FRedFactionMultiplayerBotSkillProfile::ForSkill(
                LocalBot->GetLocalMultiplayerBotSkill()).ReactionSeconds;
}

void ARedFactionAIController::RetireUnrealCombatTargetMoves(const TWeakObjectPtr<const APawn> Target)
{
    if (AIPipeline != ERedFactionAIPipeline::Unreal || Target.IsExplicitlyNull() ||
        IsEligibleUnrealCombatTarget(Target.Get()))
    {
        return;
    }
    const uint64 RetiredCoverRevision = CoverMoveRevision;
    // Distinct destroyed targets can both resolve to null. Ownership still
    // requires the original object index and serial, not resolved equality.
    if (InvestigationTarget.HasSameIndexAndSerialNumber(Target))
    {
        ClearUnrealInvestigation();
    }
    if (Search.Target.HasSameIndexAndSerialNumber(Target)) { ClearUnrealSearch(); }
    if (Flank.Target.HasSameIndexAndSerialNumber(Target)) { ClearUnrealFlank(); }
    // Investigation completion can synchronously acquire a new cover owner.
    // Never retire that replacement, or stop a foreign path request.
    if (CoverMoveRevision == RetiredCoverRevision)
    {
        ClearUnrealCoverMove();
    }
}

void ARedFactionAIController::HandleTargetPerceptionUpdated(
    AActor* Actor,
    const FAIStimulus Stimulus)
{
    if (AIPipeline != ERedFactionAIPipeline::Unreal || !IsValid(GetPawn()) || !IsValid(Actor))
    {
        return;
    }

    APawn* SourcePawn = Cast<APawn>(Actor);
    if (!SourcePawn)
    {
        SourcePawn = Actor->GetInstigator();
    }
    if (!IsEligibleUnrealCombatTarget(SourcePawn))
    {
        return;
    }

    const bool bSightStimulus =
        Stimulus.Type == UAISense::GetSenseID<UAISense_Sight>();
    if (bSightStimulus && !Stimulus.WasSuccessfullySensed())
    {
        if (FThreatMemory* Memory = ThreatMemoryByPawn.Find(SourcePawn))
        {
            Memory->bCurrentlyVisible = false;
        }
        return;
    }
    if (!Stimulus.WasSuccessfullySensed())
    {
        return;
    }

    const FVector StimulusLocation = Stimulus.StimulusLocation;
    if (!Stimulus.IsValid() || Stimulus.IsExpired() ||
        !IsUsableThreatLocation(StimulusLocation))
    {
        // A broken hearing/damage observation must not reveal an unseen pawn.
        return;
    }
    const bool bDamageStimulus =
        Stimulus.Type == UAISense::GetSenseID<UAISense_Damage>();
    RecordThreatStimulus(
        SourcePawn,
        StimulusLocation,
        bSightStimulus,
        bDamageStimulus ? FMath::Max(Stimulus.Strength, 0.0f) : 0.0f,
        Stimulus.GetAge());
}

void ARedFactionAIController::RecordThreatStimulus(
    APawn* SourcePawn,
    const FVector& Location,
    const bool bVisible,
    const float DamageAmount,
    const float ObservationAgeSeconds)
{
    UWorld* World = GetWorld();
    if (!World ||
        AIPipeline != ERedFactionAIPipeline::Unreal ||
        !IsEligibleUnrealCombatTarget(SourcePawn) || !IsUsableThreatLocation(Location) ||
        !FMath::IsFinite(ObservationAgeSeconds) || ObservationAgeSeconds < 0.0f)
    {
        return;
    }

    const double NowSeconds = World->GetTimeSeconds();
    const double ObservationTimeSeconds = NowSeconds - ObservationAgeSeconds;
    const FRedFactionAIPipelineProfile Profile = FRedFactionAIPipelineProfile::ForPipeline(AIPipeline);
    if (ObservationAgeSeconds > Profile.ThreatMemorySeconds || ObservationTimeSeconds < 0.0)
    {
        if (bVisible)
        {
            if (FThreatMemory* Memory = ThreatMemoryByPawn.Find(SourcePawn)) { Memory->bCurrentlyVisible = false; }
        }
        return;
    }
    FThreatMemory& Memory = ThreatMemoryByPawn.FindOrAdd(SourcePawn);
    if (Memory.FirstSensedTimeSeconds < 0.0 || Memory.LastSensedTimeSeconds < 0.0 ||
        ObservationTimeSeconds - Memory.LastSensedTimeSeconds > Profile.ThreatMemorySeconds)
    {
        // A delayed observation cannot pre-age a new bot's reaction delay.
        Memory.FirstSensedTimeSeconds = NowSeconds;
    }
    if (ObservationTimeSeconds >= Memory.LastSensedTimeSeconds)
    {
        Memory.LastKnownLocation = Location;
        Memory.LastSensedTimeSeconds = ObservationTimeSeconds;
    }
    if (bVisible)
    {
        // UE can accept an older but stronger stimulus. Do not pair that
        // obsolete store with the position/velocity of a newer sight sample.
        if (ObservationTimeSeconds < Memory.LastVisibleTimeSeconds)
        {
            Memory.bCurrentlyVisible = false;
            return;
        }
        if (Memory.LastVisibleTimeSeconds < 0.0 ||
            ObservationTimeSeconds - Memory.LastVisibleTimeSeconds > Profile.ThreatMemorySeconds)
        {
            // Raise one alert per sighting, not one per sight update.
            Memory.SquadAlertTimeSeconds = NowSeconds + UnrealSquadAlertDelaySeconds;
        }
        Memory.LastVisibleTimeSeconds = ObservationTimeSeconds;
        Memory.LastVisibleLocation = Location;
        Memory.LastVisibleVelocity = FVector::ZeroVector;
        Memory.bCurrentlyVisible = true;
        if (ObservationAgeSeconds == 0.0f)
        {
            // Velocity/health are sampled when a new unaged sight observation
            // is processed, not historical source-frame values or live query
            // oracles. An aged observation has no trustworthy velocity sample.
            const FVector Velocity = SourcePawn->GetVelocity();
            if (!Velocity.ContainsNaN()) { Memory.LastVisibleVelocity = Velocity; }
            if (const ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(SourcePawn))
            {
                Memory.LastKnownHealthFraction = FMath::Clamp(BrowserCharacter->GetCombatHealthFraction(), 0.0f, 1.0f);
            }
        }
    }
    if (FMath::IsFinite(DamageAmount) && DamageAmount > 0.0f &&
        ObservationTimeSeconds >= Memory.LastDamageTimeSeconds)
    {
        const float DamageDecaySeconds = FMath::Max(
            Profile.ThreatMemorySeconds * 0.65f,
            0.1f);
        const float SecondsSincePreviousDamage =
            Memory.LastDamageTimeSeconds >= 0.0
            ? static_cast<float>(FMath::Max(
                ObservationTimeSeconds - Memory.LastDamageTimeSeconds,
                0.0))
            : 0.0f;
        Memory.AccumulatedDamage =
            FRedFactionAltAIThreatMemory::DecayAndAccumulateDamage(
                Memory.AccumulatedDamage,
                SecondsSincePreviousDamage,
                DamageDecaySeconds,
                DamageAmount);
        Memory.LastDamageTimeSeconds = ObservationTimeSeconds;
    }
    // For later, when combat memory has faded and the character walks about again.
    if (auto* Autonomy = URedFactionAutonomySubsystem::Find(this))
    {
        Autonomy->NoticeThreat(*this, *SourcePawn, Memory.LastKnownLocation);
        if (DamageAmount > 0.0f) Autonomy->NoticeInjury(*this, GetPawn() ? GetPawn()->GetNavAgentLocation() : Location);
    }
}

void ARedFactionAIController::PruneThreatMemory(
    const double NowSeconds,
    const float MemorySeconds)
{
    const double MaximumAgeSeconds = FMath::Max(
        static_cast<double>(MemorySeconds) * 1.5,
        0.1);
    for (auto Iterator = ThreatMemoryByPawn.CreateIterator(); Iterator; ++Iterator)
    {
        const FThreatMemory& Memory = Iterator.Value();
        if (const APawn* Gone = Iterator.Key().Get(true); Gone && !IsEligibleUnrealCombatTarget(Gone))
        {
            // Dead or no longer an enemy: nothing left to go and look for.
            if (auto* Autonomy = URedFactionAutonomySubsystem::Find(this)) Autonomy->ForgetThreat(*this, *Gone);
        }
        if (!IsEligibleUnrealCombatTarget(Iterator.Key().Get()) ||
            Memory.LastSensedTimeSeconds < 0.0 ||
            NowSeconds - Memory.LastSensedTimeSeconds > MaximumAgeSeconds)
        {
            Iterator.RemoveCurrent();
        }
    }
}

bool ARedFactionAIController::GetUnrealLastKnownTargetLocation(
    const APawn* Target,
    FVector& OutLocation,
    float& OutAgeSeconds) const
{
    OutLocation = FVector::ZeroVector;
    OutAgeSeconds = TNumericLimits<float>::Max();
    UWorld* World = GetWorld();
    const FThreatMemory* Memory = IsValid(Target)
        ? ThreatMemoryByPawn.Find(Target)
        : nullptr;
    if (AIPipeline != ERedFactionAIPipeline::Unreal ||
        !World ||
        !IsEligibleUnrealCombatTarget(Target) ||
        !Memory ||
        Memory->LastSensedTimeSeconds < 0.0)
    {
        return false;
    }

    const FRedFactionAIPipelineProfile Profile =
        FRedFactionAIPipelineProfile::ForPipeline(AIPipeline);
    OutAgeSeconds = static_cast<float>(FMath::Max(
        static_cast<double>(World->GetTimeSeconds()) - Memory->LastSensedTimeSeconds,
        0.0));
    if (OutAgeSeconds > Profile.ThreatMemorySeconds ||
        !IsUsableThreatLocation(Memory->LastKnownLocation))
    {
        return false;
    }
    OutLocation = Memory->LastKnownLocation;
    return true;
}

bool ARedFactionAIController::IsUnrealTacticalCover(
    const FVector& CandidateFeet,
    const FVector& ObservedThreatEye,
    const AActor* ThreatActor,
    const FCollisionQueryParams* SharedQuery) const
{
    const APawn* Body = GetPawn();
    UWorld* World = GetWorld();
    if (AIPipeline != ERedFactionAIPipeline::Unreal || !Body || !World ||
        !IsUsableThreatLocation(CandidateFeet) || !IsUsableThreatLocation(ObservedThreatEye))
    {
        return false;
    }
    const FVector CurrentFeet = Body->GetNavAgentLocation();
    FVector Eye;
    FRotator EyeRotation;
    Body->GetActorEyesViewPoint(Eye, EyeRotation);
    if (!IsUsableThreatLocation(CurrentFeet) || !IsUsableThreatLocation(Eye))
    {
        return false;
    }
    // Nav projections are feet locations. Preserve this body's actual chest
    // and eye offsets, including crouch/scale, rather than tracing at knee height.
    const FVector Chest = CandidateFeet + Body->GetActorLocation() - CurrentFeet;
    const FVector CandidateEye = CandidateFeet + Eye - CurrentFeet;
    const FVector Side = FVector::CrossProduct(FVector::UpVector,
        ObservedThreatEye - CandidateFeet).GetSafeNormal() * Body->GetSimpleCollisionRadius() * 0.65f;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAITacticalCover), true, Body);
    if (!SharedQuery)
    {
        Query.AddIgnoredActor(ThreatActor);
        for (TActorIterator<APawn> Iterator(World); Iterator; ++Iterator)
        {
            Query.AddIgnoredActor(*Iterator);
        }
    }
    for (const FVector& Sample : {Chest - Side, Chest + Side, CandidateEye - Side, CandidateEye + Side})
    {
        if (!World->LineTraceTestByChannel(ObservedThreatEye, Sample, ECC_Visibility,
                SharedQuery ? *SharedQuery : Query))
        {
            return false;
        }
    }
    return true;
}

void ARedFactionAIController::ClearUnrealInvestigation()
{
    ++InvestigationStateRevision;
    const FAIRequestID OwnedRequest = InvestigationMoveId;
    // AbortMove broadcasts completion synchronously. Retire this request's
    // state first so an observer can start a replacement investigation safely.
    InvestigationTarget.Reset();
    InvestigationPawn.Reset();
    InvestigationMoveId = FAIRequestID::InvalidRequest;
    InvestigationObservation = InvestigationDestination = FVector::ZeroVector;
    NextInvestigationQueryTime = 0.0;
    InvestigationAcceptanceRadius = 0.0f;
    bInvestigationArrived = bInvestigationUnreachable = false;
    if (OwnedRequest.IsValid() && GetCurrentMoveRequestID() == OwnedRequest)
    {
        StopMovement();
    }
}

bool ARedFactionAIController::IsUnrealInvestigationPawnAvailable(const APawn* ExpectedPawn) const
{
    const auto* Character = Cast<ARedFactionBrowserCharacter>(ExpectedPawn);
    return !AreUnrealMovementRequestsBlocked() && HasAuthority() && !IsActorBeingDestroyed() &&
        AIPipeline == ERedFactionAIPipeline::Unreal && GetWorld() && !GetWorld()->bIsTearingDown &&
        IsValid(Character) && GetPawn() == Character && Character->IsAltAICombatMovementAvailable();
}

bool ARedFactionAIController::UpdateUnrealInvestigation(
    const APawn* Target, const float AcceptanceRadius)
{
    const TWeakObjectPtr<APawn> Body = GetPawn();
    const TWeakObjectPtr<const APawn> ObservedTarget = Target;
    FVector Observation;
    float Age = 0.0f;
    if (!IsUnrealInvestigationPawnAvailable(Body.Get()) ||
        !FMath::IsFinite(AcceptanceRadius) || AcceptanceRadius < 0.0f ||
        !GetUnrealLastKnownTargetLocation(ObservedTarget.Get(), Observation, Age))
    {
        ClearUnrealInvestigation();
        return false;
    }

    uint64 ExpectedRevision = ++InvestigationStateRevision;
    const FAIRequestID PreviousRequest = GetCurrentMoveRequestID();
    const auto HasNewerLiveDecision = [this, Body]()
    {
        if (!IsUnrealInvestigationPawnAvailable(Body.Get())) { return false; }
        FVector CoverDestination;
        bool bCoverArrived = false;
        return GetCurrentMoveRequestID().IsValid() ||
            GetUnrealCoverMoveState(CoverDestination, bCoverArrived) ||
            (InvestigationPawn == Body && bInvestigationArrived &&
                GetPathFollowingComponent() && GetPathFollowingComponent()->HasReached(
                    InvestigationDestination, EPathFollowingReachMode::OverlapAgent, InvestigationAcceptanceRadius));
    };
    const auto IsCurrentInvocation = [this, Body, &ExpectedRevision]()
    {
        return InvestigationStateRevision == ExpectedRevision && IsUnrealInvestigationPawnAvailable(Body.Get());
    };
    const auto InterruptedResult = [this, &ExpectedRevision, &HasNewerLiveDecision]()
    {
        // A same-invocation lifecycle disable retires only its owned request.
        // A new possession or nested decision has a different revision.
        if (InvestigationStateRevision == ExpectedRevision) { ClearUnrealInvestigation(); }
        return HasNewerLiveDecision();
    };

    ClearUnrealWeaponScavenging();
    if (!IsCurrentInvocation()) { return InterruptedResult(); }
    if (GetCurrentMoveRequestID().IsValid() && GetCurrentMoveRequestID() != PreviousRequest) { return HasNewerLiveDecision(); }
    ClearUnrealCoverMove();
    if (!IsCurrentInvocation()) { return InterruptedResult(); }
    if (GetCurrentMoveRequestID().IsValid() && GetCurrentMoveRequestID() != PreviousRequest) { return HasNewerLiveDecision(); }
    if (!GetUnrealLastKnownTargetLocation(ObservedTarget.Get(), Observation, Age))
    {
        ClearUnrealInvestigation();
        return HasNewerLiveDecision();
    }

    const bool bNewObservation = InvestigationPawn != Body || InvestigationTarget != ObservedTarget ||
        !InvestigationObservation.Equals(Observation, 10.0f) ||
        !FMath::IsNearlyEqual(InvestigationAcceptanceRadius, AcceptanceRadius);
    if (bNewObservation)
    {
        ExpectedRevision = InvestigationStateRevision + 1;
        ClearUnrealInvestigation();
        if (!IsCurrentInvocation()) { return InterruptedResult(); }
        if (GetCurrentMoveRequestID().IsValid() && GetCurrentMoveRequestID() != PreviousRequest) { return HasNewerLiveDecision(); }
        InvestigationPawn = Body;
        InvestigationTarget = ObservedTarget;
        InvestigationObservation = Observation;
        InvestigationAcceptanceRadius = AcceptanceRadius;
    }
    else if (InvestigationMoveId.IsValid() && GetCurrentMoveRequestID() == InvestigationMoveId &&
        GetMoveStatus() != EPathFollowingStatus::Idle)
    {
        return true;
    }
    else if (bInvestigationArrived && !GetCurrentMoveRequestID().IsValid() && GetPathFollowingComponent() &&
        GetPathFollowingComponent()->HasReached(InvestigationDestination,
            EPathFollowingReachMode::OverlapAgent, InvestigationAcceptanceRadius))
    {
        return true;
    }
    bInvestigationArrived = false;

    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextInvestigationQueryTime) { return HasNewerLiveDecision(); }
    // MoveToLocation aborts implicitly before returning, allowing its callback
    // replacement to be overwritten inside the wrapper. Retire the captured
    // previous request explicitly, then reject any newer request before MoveTo.
    if (GetCurrentMoveRequestID().IsValid())
    {
        if (GetCurrentMoveRequestID() != PreviousRequest) { return HasNewerLiveDecision(); }
        StopMovement();
        if (!IsCurrentInvocation()) { return InterruptedResult(); }
        if (GetCurrentMoveRequestID().IsValid()) { return HasNewerLiveDecision(); }
    }
    if (!GetUnrealLastKnownTargetLocation(ObservedTarget.Get(), Observation, Age))
    {
        ClearUnrealInvestigation();
        return HasNewerLiveDecision();
    }
    InvestigationObservation = Observation;
    NextInvestigationQueryTime = Now + FMath::Max(
        FRedFactionAIPipelineProfile::ForPipeline(AIPipeline).TacticalQueryIntervalSeconds, 0.1f);
    FRedFactionAltAICombatDecision Decision;
    Decision.Intent = ERedFactionAltAITacticalIntent::Investigate;
    FVector Destination;
    if (!FindUnrealTacticalLocation(Observation, ObservedTarget.Get(), Decision, Destination, AcceptanceRadius))
    {
        bInvestigationUnreachable = true;
        return false;
    }
    bInvestigationUnreachable = false;
    if (!IsCurrentInvocation()) { return InterruptedResult(); }
    if (GetCurrentMoveRequestID().IsValid()) { return HasNewerLiveDecision(); }

    FAIMoveRequest Request(Destination);
    Request.SetUsePathfinding(true);
    Request.SetAllowPartialPath(false);
    Request.SetProjectGoalLocation(false);
    Request.SetNavigationFilter(GetDefaultNavigationFilterClass());
    Request.SetAcceptanceRadius(AcceptanceRadius);
    Request.SetReachTestIncludesAgentRadius(true); // preserve investigation's overlap policy
    Request.SetCanStrafe(true);
    const FPathFollowingRequestResult Result = MoveTo(Request);
    if (!IsCurrentInvocation())
    {
        if (Result.MoveId.IsValid() && GetCurrentMoveRequestID() == Result.MoveId) { StopMovement(); }
        return InterruptedResult();
    }
    if (Result.Code == EPathFollowingRequestResult::Failed ||
        (Result.Code == EPathFollowingRequestResult::RequestSuccessful && GetCurrentMoveRequestID() != Result.MoveId) ||
        (Result.Code == EPathFollowingRequestResult::AlreadyAtGoal && GetCurrentMoveRequestID().IsValid()))
    {
        return HasNewerLiveDecision();
    }
    InvestigationDestination = Destination;
    InvestigationMoveId = Result.Code == EPathFollowingRequestResult::RequestSuccessful
        ? Result.MoveId : FAIRequestID::InvalidRequest;
    bInvestigationArrived = Result.Code == EPathFollowingRequestResult::AlreadyAtGoal;
    return true;
}

bool ARedFactionAIController::FindUnrealTacticalLocation(
    const FVector& ThreatLocation,
    const AActor* ThreatActor,
    const FRedFactionAltAICombatDecision& Decision,
    FVector& OutLocation,
    const float InvestigationReachRadius) const
{
    OutLocation = FVector::ZeroVector;
    UWorld* World = GetWorld();
    APawn* ControlledPawn = GetPawn();
    if (AIPipeline != ERedFactionAIPipeline::Unreal ||
        !World ||
        !ControlledPawn ||
        !IsUsableThreatLocation(ThreatLocation) ||
        Decision.Intent == ERedFactionAltAITacticalIntent::Hold)
    {
        return false;
    }

    const FVector PawnLocation = ControlledPawn->GetNavAgentLocation();
    UNavigationSystemV1* NavigationSystem =
        UNavigationSystemV1::GetCurrent(World);
    if (!NavigationSystem || !IsUsableThreatLocation(PawnLocation))
    {
        return false;
    }
    const ANavigationData* NavData = NavigationSystem->GetNavDataForProps(
        ControlledPawn->GetNavAgentPropertiesRef(), PawnLocation);
    if (!NavData)
    {
        return false;
    }
    const FSharedConstNavQueryFilter QueryFilter = UNavigationQueryFilter::GetQueryFilter(
        *NavData, this, GetDefaultNavigationFilterClass());

    if (Decision.Intent == ERedFactionAltAITacticalIntent::Investigate)
    {
        if (!FMath::IsFinite(InvestigationReachRadius) || InvestigationReachRadius < 0.0f)
        {
            return false;
        }
        FNavLocation ProjectedLocation;
        if (!NavigationSystem->ProjectPointToNavigation(
                ThreatLocation,
                ProjectedLocation,
                FVector(180.0f, 180.0f, 260.0f), NavData, QueryFilter))
        {
            return false;
        }
        // A projected observation already inside UE's reach test needs no
        // multi-point route. Recast may return a one-point path here, which
        // UNavigationPath considers invalid before MoveTo can report arrival.
        if (GetPathFollowingComponent() && GetPathFollowingComponent()->HasReached(
                ProjectedLocation.Location, EPathFollowingReachMode::OverlapAgent, InvestigationReachRadius))
        {
            OutLocation = ProjectedLocation.Location;
            return true;
        }
        if (UNavigationPath* Path =
                UNavigationSystemV1::FindPathToLocationSynchronously(
                    World,
                    PawnLocation,
                    ProjectedLocation.Location,
                    const_cast<ARedFactionAIController*>(this), GetDefaultNavigationFilterClass());
            Path && Path->IsValid() && !Path->IsPartial())
        {
            OutLocation = ProjectedLocation.Location;
            return true;
        }
        return false;
    }

    FVector AwayFromThreat = PawnLocation - ThreatLocation;
    AwayFromThreat.Z = 0.0f;
    if (!AwayFromThreat.Normalize())
    {
        AwayFromThreat = -ControlledPawn->GetActorForwardVector().GetSafeNormal2D();
    }
    if (AwayFromThreat.IsNearlyZero())
    {
        AwayFromThreat = FVector::ForwardVector;
    }

    float IntentAngleDegrees = 0.0f;
    switch (Decision.Intent)
    {
        case ERedFactionAltAITacticalIntent::FlankLeft:
            IntentAngleDegrees = -58.0f;
            break;
        case ERedFactionAltAITacticalIntent::FlankRight:
            IntentAngleDegrees = 58.0f;
            break;
        case ERedFactionAltAITacticalIntent::TakeCover:
            IntentAngleDegrees = Decision.LateralDirection < 0 ? -32.0f : 32.0f;
            break;
        default:
            break;
    }

    const float PreferredRange = FMath::Max(
        Decision.PreferredRangeCentimeters,
        220.0f);
    const float IntentOffsetsDegrees[] = {
        0.0f,
        24.0f,
        -24.0f,
        52.0f,
        -52.0f,
        86.0f,
        -86.0f,
        132.0f,
        -132.0f,
    };

    // Gather the squad once per tactical decision. Pawns influence spacing but
    // never count as hard cover; only level/world geometry may satisfy the
    // occlusion bonus.
    TArray<FVector, TInlineAllocator<16>> PeerLocations;
    FCollisionQueryParams CoverQuery(SCENE_QUERY_STAT(RedFactionAltAITacticalCover), true, ControlledPawn);
    CoverQuery.AddIgnoredActor(ThreatActor);
    for (TActorIterator<APawn> Iterator(World); Iterator; ++Iterator)
    {
        APawn* WorldPawn = *Iterator;
        if (!IsValid(WorldPawn))
        {
            continue;
        }
        CoverQuery.AddIgnoredActor(WorldPawn);
        const ARedFactionBrowserCharacter* Peer =
            Cast<ARedFactionBrowserCharacter>(WorldPawn);
        if (Peer &&
            Peer != ControlledPawn &&
            !Peer->IsPlayerControlled() &&
            !Peer->IsCombatDead() &&
            !RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(ControlledPawn,Peer))
        {
            PeerLocations.Add(Peer->GetActorLocation());
            FVector ReservedDestination = FVector::ZeroVector;
            if (Peer->GetAltAITacticalDestination(ReservedDestination))
            {
                PeerLocations.Add(ReservedDestination);
            }
        }
    }

    struct FScoredTacticalLocation
    {
        FVector Location = FVector::ZeroVector;
        float Score = TNumericLimits<float>::Max();
        int32 Ordinal = INDEX_NONE;
    };
    TArray<FScoredTacticalLocation, TInlineAllocator<9>> ScoredLocations;
    int32 CandidateOrdinal = 0;

    for (const float OffsetDegrees : IntentOffsetsDegrees)
    {
        const FVector CandidateDirection = AwayFromThreat.RotateAngleAxis(
            IntentAngleDegrees + OffsetDegrees,
            FVector::UpVector).GetSafeNormal2D();
        const float CandidateRangeScale = FMath::Abs(OffsetDegrees) >= 80.0f
            ? 0.88f
            : 1.0f;
        const FVector DesiredLocation = ThreatLocation +
            CandidateDirection * PreferredRange * CandidateRangeScale;

        FNavLocation ProjectedLocation;
        if (!NavigationSystem->ProjectPointToNavigation(
                DesiredLocation,
                ProjectedLocation,
                FVector(220.0f, 220.0f, 300.0f), NavData, QueryFilter))
        {
            ++CandidateOrdinal;
            continue;
        }

        const float CandidateThreatDistance = FVector::Dist2D(
            ProjectedLocation.Location,
            ThreatLocation);
        float Score = FMath::Abs(CandidateThreatDistance - PreferredRange) /
            PreferredRange;
        Score += FVector::Dist2D(PawnLocation, ProjectedLocation.Location) /
            FMath::Max(PreferredRange, 400.0f) * 0.18f;
        Score += FMath::Abs(OffsetDegrees) / 180.0f * 0.08f;

        // ThreatLocation is the caller's observed aim point, already elevated.
        const bool bOccludedFromThreat = IsUnrealTacticalCover(
            ProjectedLocation.Location, ThreatLocation, ThreatActor, &CoverQuery);
        if (Decision.Intent == ERedFactionAltAITacticalIntent::TakeCover && !bOccludedFromThreat)
        {
            ++CandidateOrdinal;
            continue;
        }
        if (Decision.bPreferCover)
        {
            Score += bOccludedFromThreat ? -1.6f : 1.6f;
        }
        else if (Decision.Intent == ERedFactionAltAITacticalIntent::FlankLeft ||
                 Decision.Intent == ERedFactionAltAITacticalIntent::FlankRight ||
                 Decision.Intent == ERedFactionAltAITacticalIntent::Advance)
        {
            Score += bOccludedFromThreat ? 0.65f : -0.18f;
        }

        for (const FVector& PeerLocation : PeerLocations)
        {
            const float PeerDistance = FVector::Dist2D(
                ProjectedLocation.Location,
                PeerLocation);
            if (PeerDistance < 260.0f)
            {
                Score += 2.0f * (1.0f - PeerDistance / 260.0f);
            }
        }

        if (FMath::IsFinite(Score))
        {
            FScoredTacticalLocation& ScoredLocation =
                ScoredLocations.AddDefaulted_GetRef();
            ScoredLocation.Location = ProjectedLocation.Location;
            ScoredLocation.Score = Score;
            ScoredLocation.Ordinal = CandidateOrdinal;
        }
        ++CandidateOrdinal;
    }

    if (Decision.Intent == ERedFactionAltAITacticalIntent::TakeCover)
    {
        // The ring above misses most corners. The path grid knows real places.
        TArray<FVector> Places;
        FindUnrealGridCover(ThreatLocation, ThreatActor, CoverQuery, Places);
        for (const FVector& Place : Places)
        {
            float Score = FMath::Abs(FVector::Dist2D(Place, ThreatLocation) - PreferredRange) / PreferredRange * 0.5f - 1.6f;
            Score += FVector::Dist2D(PawnLocation, Place) / FMath::Max(PreferredRange, 400.0f) * 0.18f;
            for (const FVector& PeerLocation : PeerLocations)
            {
                Score += 2.0f * FMath::Max(1.0f - static_cast<float>(FVector::Dist2D(Place, PeerLocation)) / 260.0f, 0.0f);
            }
            ScoredLocations.Add({Place, Score, CandidateOrdinal++});
        }
    }

    ScoredLocations.Sort(
        [](const FScoredTacticalLocation& Left,
           const FScoredTacticalLocation& Right)
        {
            return Left.Score == Right.Score
                ? Left.Ordinal < Right.Ordinal
                : Left.Score < Right.Score;
        });

    // Compare complete routes with the same agent and filter used by MoveTo.
    // An attractive point across a long detour must not beat nearby usable cover
    // merely because the straight-line distance is short. At most 14 queries.
    const int32 MaximumPathPreflightCount = ScoredLocations.Num();
    double BestRouteScore = TNumericLimits<double>::Max();
    bool bFoundRoute = false;
    for (int32 CandidateIndex = 0;
         CandidateIndex < MaximumPathPreflightCount;
         ++CandidateIndex)
    {
        const FScoredTacticalLocation& Candidate =
            ScoredLocations[CandidateIndex];
        if (UNavigationPath* Path =
                UNavigationSystemV1::FindPathToLocationSynchronously(
                    World,
                    PawnLocation,
                    Candidate.Location,
                    const_cast<ARedFactionAIController*>(this), GetDefaultNavigationFilterClass());
            Path && Path->IsValid() && !Path->IsPartial())
        {
            const double Length = Path->GetPathLength();
            const double Cost = Path->GetPathCost();
            const double RouteScore = Candidate.Score +
                (Length * 0.15 + Cost * 0.20) / PreferredRange;
            if (FMath::IsFinite(Length) && Length >= 0.0 &&
                FMath::IsFinite(Cost) && Cost >= 0.0 && RouteScore < BestRouteScore)
            {
                BestRouteScore = RouteScore;
                OutLocation = Candidate.Location;
                bFoundRoute = true;
            }
        }
    }
    return bFoundRoute;
}

bool ARedFactionAIController::HasUnrealLineOfSightTo(const AActor* Target) const
{
    FVector Location, Velocity;
    float AgeSeconds = 0.0f;
    return GetUnrealSightObservation(Cast<APawn>(Target), Location, Velocity, AgeSeconds);
}

bool ARedFactionAIController::GetUnrealSightObservation(
    const APawn* Target, FVector& OutLocation, FVector& OutVelocity, float& OutAgeSeconds) const
{
    OutLocation = FVector::ZeroVector;
    OutVelocity = FVector::ZeroVector;
    OutAgeSeconds = TNumericLimits<float>::Max();
    if (!IsEligibleUnrealCombatTarget(Target) || !AIPerceptionComponent)
    {
        return false;
    }
    const FThreatMemory* Memory = ThreatMemoryByPawn.Find(Target);
    if (!Memory || !Memory->bCurrentlyVisible || Memory->LastVisibleTimeSeconds < 0.0)
    {
        return false;
    }
    const FAISenseID Sight = UAISense::GetSenseID<UAISense_Sight>();
    FActorPerceptionBlueprintInfo Info;
    if (!AIPerceptionComponent->HasActiveStimulus(*Target, Sight) ||
        !AIPerceptionComponent->GetActorsPerception(const_cast<APawn*>(Target), Info))
    {
        return false;
    }
    for (const FAIStimulus& Stimulus : Info.LastSensedStimuli)
    {
        if (Stimulus.Type != Sight || !Stimulus.IsValid() || !Stimulus.WasSuccessfullySensed() ||
            Stimulus.IsExpired() || !IsUsableThreatLocation(Stimulus.StimulusLocation) ||
            !Stimulus.StimulusLocation.Equals(Memory->LastVisibleLocation, 0.0))
        {
            continue;
        }
        const float Age = FMath::Max(Stimulus.GetAge(), static_cast<float>(FMath::Max(
            static_cast<double>(GetWorld()->GetTimeSeconds()) - Memory->LastVisibleTimeSeconds, 0.0)));
        if (!FMath::IsFinite(Age) || Age > FRedFactionAIPipelineProfile::ForPipeline(AIPipeline).ThreatMemorySeconds)
        {
            return false;
        }
        OutLocation = Stimulus.StimulusLocation;
        OutVelocity = Memory->LastVisibleVelocity;
        OutAgeSeconds = Age;
        return true;
    }
    return false;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionAIControllerPerceptionLifecycleTest,
    "UnrealRed.AI.PerceptionLifecycleRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIControllerPerceptionLifecycleTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedPerceptionWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ~FScopedPerceptionWorld()
        {
            if (World) { World->EndPlay(EEndPlayReason::Quit); }
            if (GameInstance) { GameInstance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;
    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(FName(*FString::Printf(
        TEXT("rf_perception_lifecycle_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("Perception lifecycle fixture has a game world"), Fixture.World)) { return false; }
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    UAIPerceptionSystem* PerceptionSystem = UAIPerceptionSystem::GetCurrent(Fixture.World);
    if (!TestNotNull(TEXT("The real UE perception system is available"), PerceptionSystem)) { return false; }

    ARedFactionAIController* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    APawn* Body = Fixture.World->SpawnActor<APawn>();
    APawn* ReplacementBody = Fixture.World->SpawnActor<APawn>();
    APawn* OldTarget = Fixture.World->SpawnActor<APawn>();
    APawn* FreshTarget = Fixture.World->SpawnActor<APawn>();
    APlayerController* OldTargetController = Fixture.World->SpawnActor<APlayerController>();
    APlayerController* FreshTargetController = Fixture.World->SpawnActor<APlayerController>();
    APlayerState* OldTargetState = Fixture.World->SpawnActor<APlayerState>();
    APlayerState* FreshTargetState = Fixture.World->SpawnActor<APlayerState>();
    if (!Controller || !Body || !ReplacementBody || !OldTarget || !FreshTarget ||
        !OldTargetController || !FreshTargetController || !OldTargetState || !FreshTargetState)
    {
        AddError(TEXT("The perception lifecycle actors could not be spawned."));
        return false;
    }
    OldTargetController->Possess(OldTarget);
    FreshTargetController->Possess(FreshTarget);
    OldTarget->SetPlayerState(OldTargetState);
    FreshTarget->SetPlayerState(FreshTargetState);
    TestTrue(TEXT("Both target fixtures satisfy UE player classification"),
        OldTarget->IsPlayerControlled() && FreshTarget->IsPlayerControlled());
    Controller->Possess(Body);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    // The minimal standalone fixture has no GameMode to dispatch actor
    // BeginPlay. Route the real callback before delivering engine stimuli.
    Controller->DispatchBeginPlay();
    URedFactionAIPerceptionComponent* Perception = Controller->AIPerceptionComponent;
    if (!TestTrue(TEXT("The controller has entered play before perception delivery"), Controller->HasActorBegunPlay()) ||
        !TestTrue(TEXT("Initial BeginPlay binds the production perception delegate"),
            Perception->OnTargetPerceptionUpdated.IsAlreadyBound(
                Controller, &ARedFactionAIController::HandleTargetPerceptionUpdated)))
    {
        return false;
    }
    const auto QueueHearing = [Perception](APawn* Target, const FVector& Location)
    {
        Perception->RegisterStimulus(Target, FAIStimulus(
            *GetDefault<UAISense_Hearing>(), 1.0f, Location, FVector::ZeroVector));
    };
    const auto HasPerception = [Perception](APawn* Target)
    {
        FActorPerceptionBlueprintInfo Info;
        return Perception->GetActorsPerception(Target, Info);
    };
    QueueHearing(OldTarget, FVector(100.0f, 0.0f, 0.0f));
    Perception->ProcessStimuli();
    TestTrue(TEXT("A fresh UE stimulus populates engine perception"), HasPerception(OldTarget));
    TestTrue(TEXT("The bound delegate records fresh utility memory"), Controller->ThreatMemoryByPawn.Contains(OldTarget));

    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    TestFalse(TEXT("Same-backend reconfiguration discards processed perception"), HasPerception(OldTarget));
    TestTrue(TEXT("Same-backend reconfiguration clears utility memory"), Controller->ThreatMemoryByPawn.IsEmpty());
    QueueHearing(OldTarget, FVector(150.0f, 0.0f, 0.0f));
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    QueueHearing(FreshTarget, FVector(175.0f, 0.0f, 0.0f));
    Perception->ProcessStimuli();
    TestFalse(TEXT("Same-backend reset alone cancels an undelivered old stimulus"), HasPerception(OldTarget));
    TestFalse(TEXT("Same-backend reset alone prevents stale utility memory"), Controller->ThreatMemoryByPawn.Contains(OldTarget));
    TestTrue(TEXT("Same-backend reset still accepts a fresh stimulus"), Controller->ThreatMemoryByPawn.Contains(FreshTarget));
    QueueHearing(OldTarget, FVector(200.0f, 0.0f, 0.0f));
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    Perception->UnregisterComponent();
    Perception->RegisterComponent();
    TestFalse(TEXT("Original sight remains disabled after component re-registration"),
        Perception->IsSenseEnabled(UAISense_Sight::StaticClass()));
    TestFalse(TEXT("Original hearing remains disabled after component re-registration"),
        Perception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
    TestFalse(TEXT("Original damage sense remains disabled after component re-registration"),
        Perception->IsSenseEnabled(UAISense_Damage::StaticClass()));

    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    QueueHearing(FreshTarget, FVector(300.0f, 0.0f, 0.0f));
    Perception->ProcessStimuli();
    TestFalse(TEXT("Queued old-backend stimulus cannot reappear in engine perception"), HasPerception(OldTarget));
    TestFalse(TEXT("Queued old-backend stimulus cannot repopulate utility memory"), Controller->ThreatMemoryByPawn.Contains(OldTarget));
    TestTrue(TEXT("Fresh post-switch perception still reaches the current body"), Controller->ThreatMemoryByPawn.Contains(FreshTarget));

    QueueHearing(OldTarget, FVector(400.0f, 0.0f, 0.0f));
    Controller->UnPossess();
    TestFalse(TEXT("An unpossessed controller has no active hearing listener"),
        Perception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
    TestTrue(TEXT("Unpossession clears utility memory immediately"), Controller->ThreatMemoryByPawn.IsEmpty());
    Controller->Possess(ReplacementBody);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    QueueHearing(FreshTarget, FVector(500.0f, 0.0f, 0.0f));
    Perception->ProcessStimuli();
    TestFalse(TEXT("Replacement possession cannot inherit an old queued stimulus"), HasPerception(OldTarget));
    TestTrue(TEXT("Replacement possession accepts a newly delivered stimulus"), Controller->ThreatMemoryByPawn.Contains(FreshTarget));

    QueueHearing(OldTarget, FVector(600.0f, 0.0f, 0.0f));
    Perception->UnregisterComponent();
    Perception->RegisterComponent();
    QueueHearing(FreshTarget, FVector(700.0f, 0.0f, 0.0f));
    Perception->ProcessStimuli();
    TestFalse(TEXT("Component removal cancels undelivered stimuli before re-registration"), HasPerception(OldTarget));
    TestTrue(TEXT("The Unreal listener resumes after re-registration"),
        Perception->IsSenseEnabled(UAISense_Hearing::StaticClass()) && HasPerception(FreshTarget));

    // Hearing first enters the perception system's delayed queue, independently
    // of the component queue tested above. Exercise that real delivery path.
    const auto VerifyDelayedListenerTransition =
        [&](const TCHAR* Context, TFunctionRef<void()> Transition)
    {
        Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
        const FPerceptionListenerID OldListenerId = Perception->GetListenerId();
        TestTrue(FString::Printf(TEXT("%s starts with a registered listener"), Context),
            OldListenerId != FPerceptionListenerID::InvalidID());
        PerceptionSystem->RegisterDelayedStimulus(OldListenerId, 0.1f, OldTarget,
            FAIStimulus(*GetDefault<UAISense_Hearing>(), 1.0f,
                FVector(800.0f, 0.0f, 0.0f), FVector::ZeroVector));
        TestFalse(FString::Printf(TEXT("%s event remains outside component perception before delivery"), Context),
            HasPerception(OldTarget));

        Transition();

        const FPerceptionListenerID FreshListenerId = Perception->GetListenerId();
        TestTrue(FString::Printf(TEXT("%s creates a different valid listener identity"), Context),
            FreshListenerId != FPerceptionListenerID::InvalidID() && FreshListenerId != OldListenerId);
        TestTrue(FString::Printf(TEXT("%s preserves active Unreal hearing"), Context),
            Perception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
        const FVector FreshLocation(900.0f, 25.0f, 0.0f);
        PerceptionSystem->RegisterDelayedStimulus(FreshListenerId, 0.1f, FreshTarget,
            FAIStimulus(*GetDefault<UAISense_Hearing>(), 1.0f,
                FreshLocation, FVector::ZeroVector));
        // Isolate system-delayed hearing from automatically registered pawn
        // sight sources while retaining the real world and sensory dispatcher.
        Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
        const double BeforeDeliveryTime = Fixture.World->GetTimeSeconds();
        Fixture.World->Tick(LEVELTICK_All, 0.25f);
        PerceptionSystem->Tick(0.25f);
        TestTrue(FString::Printf(TEXT("%s advances beyond the delayed delivery deadline"), Context),
            Fixture.World->GetTimeSeconds() > BeforeDeliveryTime + 0.1);
        TestFalse(FString::Printf(TEXT("%s rejects the old system-delayed observation"), Context),
            HasPerception(OldTarget));
        TestFalse(FString::Printf(TEXT("%s cannot restore old utility memory"), Context),
            Controller->ThreatMemoryByPawn.Contains(OldTarget));
        TestTrue(FString::Printf(TEXT("%s delivers a fresh system observation"), Context),
            HasPerception(FreshTarget));
        const auto* FreshMemory = Controller->ThreatMemoryByPawn.Find(FreshTarget);
        TestTrue(FString::Printf(TEXT("%s records the new listener's actual hearing location"), Context),
            FreshMemory && FreshMemory->LastKnownLocation.Equals(FreshLocation, 0.0));
    };

    VerifyDelayedListenerTransition(TEXT("Same-backend reset"), [&]()
    {
        Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    });
    VerifyDelayedListenerTransition(TEXT("Original/Unreal roundtrip"), [&]()
    {
        Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
        TestFalse(TEXT("Original disables hearing while a retired event is pending"),
            Perception->IsSenseEnabled(UAISense_Hearing::StaticClass()));
        TestTrue(TEXT("Original has no utility memory while a retired event is pending"),
            Controller->ThreatMemoryByPawn.IsEmpty());
        Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    });
    VerifyDelayedListenerTransition(TEXT("Replacement possession"), [&]()
    {
        Controller->UnPossess();
        Controller->Possess(Body);
        Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
        TestTrue(TEXT("Delayed possession coverage uses the replacement body"), Controller->GetPawn() == Body);
    });
    VerifyDelayedListenerTransition(TEXT("Component re-registration"), [&]()
    {
        Perception->UnregisterComponent();
        TestTrue(TEXT("Unregistration retires the listener without creating another"),
            Perception->GetListenerId() == FPerceptionListenerID::InvalidID());
        Perception->RegisterComponent();
    });
    VerifyDelayedListenerTransition(TEXT("Streamed controller reentry"), [&]()
    {
        Controller->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
        TestTrue(TEXT("Controller EndPlay retires its listener without renewal"),
            Perception->GetListenerId() == FPerceptionListenerID::InvalidID());
        TestTrue(TEXT("Controller EndPlay releases utility memory"), Controller->ThreatMemoryByPawn.IsEmpty());
        TestFalse(TEXT("Controller EndPlay releases its perception delegate"),
            Perception->OnTargetPerceptionUpdated.IsAlreadyBound(
                Controller, &ARedFactionAIController::HandleTargetPerceptionUpdated));
        Controller->UnregisterAllComponents();
        Controller->RegisterAllComponents();
        Controller->PreInitializeComponents();
        Controller->InitializeComponents();
        Controller->PostInitializeComponents();
        Controller->DispatchBeginPlay(true);
        TestTrue(TEXT("Controller reentry enters a real second BeginPlay"), Controller->HasActorBegunPlay());
        TestTrue(TEXT("Controller reentry restores its perception delegate exactly once"),
            Perception->OnTargetPerceptionUpdated.IsAlreadyBound(
                Controller, &ARedFactionAIController::HandleTargetPerceptionUpdated));
    });
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealAIControllerComponentsTest,
    "UnrealRed.AI.UnrealControllerComponents",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealAIControllerComponentsTest::RunTest(const FString& Parameters)
{
    const ARedFactionAIController* ControllerDefaults =
        GetDefault<ARedFactionAIController>();
    if (!TestNotNull(TEXT("The Red Faction AI controller defaults exist"), ControllerDefaults))
    {
        return false;
    }

    TestNotNull(
        TEXT("The Unreal AI backend owns an AI Perception component"),
        ControllerDefaults->GetRedFactionPerceptionComponent());
    TestNotNull(
        TEXT("The Alt AI backend owns a hearing sense configuration"),
        ControllerDefaults->GetRedFactionHearingConfig());
    TestNotNull(
        TEXT("The Alt AI backend owns a damage sense configuration"),
        ControllerDefaults->GetRedFactionDamageConfig());
    return TestEqual(
        TEXT("The controller defaults to the RF-faithful backend"),
        ControllerDefaults->GetAIPipeline(),
        ERedFactionAIPipeline::Original);
}
#endif
