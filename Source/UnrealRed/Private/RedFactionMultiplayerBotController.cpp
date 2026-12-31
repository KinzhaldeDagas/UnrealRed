#include "RedFactionMultiplayerBotController.h"

#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionBrowserGameMode.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "GameFramework/CharacterMovementComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionMultiplayerBot, Log, All);

namespace
{
    struct FRedFactionBotCapturedBody
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> Body;
        uint64 Operation = 0;
        explicit FRedFactionBotCapturedBody(const TWeakObjectPtr<ARedFactionBrowserCharacter>& InBody)
            : Body(InBody), Operation(Body.IsValid() ? Body->GetCorpsePresentationOperationSerial() : 0) {}
        bool IsCurrent() const
        {
            return Body.IsValid() && Body->GetCorpsePresentationOperationSerial() == Operation;
        }
    };

    // Ownership of the explicit host LAN adapter. This does not replace RF's
    // deferred-delete/common-list teardown with a claimed native free path.
    struct FRedFactionBotCleanupOwner
    {
        TWeakObjectPtr<ARedFactionMultiplayerBotController> Self;
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<ARedFactionMultiplayerGameState> State;
        TWeakObjectPtr<ARedFactionMultiplayerPlayerState> Player;
        TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
        TWeakObjectPtr<APawn> Pawn;
        APawn* PawnRaw = nullptr;
        TWeakObjectPtr<ARedFactionBrowserCharacter> PawnCharacter;
        uint64 PawnOperation = 0;
        ARedFactionMultiplayerGameState* StateRaw = nullptr;
        ARedFactionMultiplayerPlayerState* PlayerRaw = nullptr;
        ARedFactionImportedLevelActor* LevelRaw = nullptr;
        FRedFactionMultiplayerSessionSnapshot Session;
        FString PlayerIdentity;
        int32 PlayerLife = 0;
        int64 Generation = 0;
        uint64 Publication = 0;
        FTransform Frame;
        ERedFactionMultiplayerHUDMode Mode = ERedFactionMultiplayerHUDMode::Disabled;
        ERedFactionLocalMultiplayerMatchPhase Phase = ERedFactionLocalMultiplayerMatchPhase::Loading;
        int32 Round = 0;
        bool bDestroying = false;
        bool bTearingDown = false;
        bool bAuthority = false;
        bool bLevelDestroying = false;
        bool bLocalSession = false;

        bool Capture(ARedFactionMultiplayerBotController* Controller,
            ARedFactionImportedLevelActor* InLevel)
        {
            Self = Controller;
            if (!Self.IsValid()) return false;
            LevelRaw = InLevel;
            Level = InLevel;
            PawnRaw = Controller->GetPawn();
            Pawn = PawnRaw;
            PlayerRaw = Controller->GetPlayerState<ARedFactionMultiplayerPlayerState>();
            Player = PlayerRaw;
            bDestroying = Controller->IsActorBeingDestroyed();
            bAuthority = Controller->HasAuthority();
            if ((PawnRaw && !Pawn.IsValid()) || (PlayerRaw && !Player.IsValid()) ||
                (LevelRaw && !Level.IsValid())) return false;
            PawnCharacter = Cast<ARedFactionBrowserCharacter>(PawnRaw);
            if (PawnCharacter.IsValid()) PawnOperation = PawnCharacter->GetCorpsePresentationOperationSerial();
            if (PlayerRaw)
            {
                PlayerIdentity = Player->GetSessionPlayerIdentity();
                PlayerLife = Player->GetLifeSequence();
            }
            if (LevelRaw)
            {
                Generation = Level->GetImportedLevelGeneration();
                Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
                Frame = Level->GetActorTransform();
                bLevelDestroying = Level->IsActorBeingDestroyed();
            }
            World = Controller->GetWorld();
            if (!Self.IsValid() || !World.IsValid() ||
                (PawnRaw && !Pawn.IsValid()) || (PlayerRaw && !Player.IsValid()) ||
                (LevelRaw && !Level.IsValid())) return false;
            bTearingDown = World->bIsTearingDown;
            StateRaw = World->GetGameState<ARedFactionMultiplayerGameState>();
            State = StateRaw;
            if (StateRaw)
            {
                if (!State.IsValid()) return false;
                Session = State->GetSessionSnapshot();
                bLocalSession = State->IsLocalMultiplayerSession();
                Mode = State->GetRetailHUDPresentation().Mode;
                Phase = State->GetLocalMultiplayerMatchState().Phase;
                Round = State->GetLocalMultiplayerMatchState().RoundSequence;
            }
            return Current();
        }

        bool PureCurrent(const bool RequirePawn = true) const
        {
            if (!Self.IsValid() || !World.IsValid() ||
                Self->IsActorBeingDestroyed() != bDestroying || Self->HasAuthority() != bAuthority ||
                World->bIsTearingDown != bTearingDown ||
                (RequirePawn && (Self->GetPawn() != PawnRaw || (PawnRaw && !Pawn.IsValid()) ||
                    (PawnCharacter.IsValid() && PawnCharacter->GetCorpsePresentationOperationSerial() != PawnOperation))) ||
                Self->GetPlayerState<ARedFactionMultiplayerPlayerState>() != PlayerRaw ||
                (PlayerRaw && (!Player.IsValid() || Player->GetSessionPlayerIdentity() != PlayerIdentity ||
                    Player->GetLifeSequence() != PlayerLife)) ||
                World->GetGameState<ARedFactionMultiplayerGameState>() != StateRaw ||
                (StateRaw && !State.IsValid()) || (LevelRaw && !Level.IsValid())) return false;
            if (StateRaw)
            {
                const auto& CurrentSession = State->GetSessionSnapshot();
                if (State->IsLocalMultiplayerSession() != bLocalSession ||
                    CurrentSession.ImportedLevelActor != Session.ImportedLevelActor ||
                    CurrentSession.SessionRevision != Session.SessionRevision ||
                    CurrentSession.LevelIdentity.LogicalLevelFileName != Session.LevelIdentity.LogicalLevelFileName ||
                    CurrentSession.LevelIdentity.Generation != Session.LevelIdentity.Generation ||
                    CurrentSession.LevelIdentity.ContentByteCount != Session.LevelIdentity.ContentByteCount ||
                    CurrentSession.LevelIdentity.ContentHash != Session.LevelIdentity.ContentHash ||
                    CurrentSession.LevelIdentity.bMultiplayerLevel != Session.LevelIdentity.bMultiplayerLevel ||
                    State->GetRetailHUDPresentation().Mode != Mode ||
                    State->GetLocalMultiplayerMatchState().Phase != Phase ||
                    State->GetLocalMultiplayerMatchState().RoundSequence != Round) return false;
            }
            return !LevelRaw || (Level->IsActorBeingDestroyed() == bLevelDestroying &&
                Level->GetImportedLevelGeneration() == Generation &&
                Level->GetImportedRuntimeGeometryPublicationEpoch() == Publication &&
                Level->GetActorTransform().Equals(Frame, 0.0));
        }

        bool Current(const bool RequirePawn = true) const
        {
            if (!Self.IsValid() || !World.IsValid() || Self->GetWorld() != World.Get() ||
                !Self.IsValid() || !World.IsValid() || (LevelRaw && !Level.IsValid())) return false;
            if (LevelRaw && Level->GetWorld() != World.Get()) return false;
            return PureCurrent(RequirePawn);
        }
    };
}

ARedFactionMultiplayerBotController::ARedFactionMultiplayerBotController()
{
    bWantsPlayerState = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
}

bool ARedFactionMultiplayerBotController::InitializeLocalBot(
    ARedFactionImportedLevelActor* LevelActor, const int32 BotNumber,
    const ERedFactionMultiplayerBotSkill Skill, FString& OutError)
{
    const TWeakObjectPtr<ARedFactionMultiplayerBotController> Self = this;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> LevelOwner = LevelActor;
    UWorld* World = GetWorld();
    const TWeakObjectPtr<UWorld> WorldOwner = World;
    if (!Self.IsValid() || !WorldOwner.IsValid() || World->bIsTearingDown ||
        !LevelOwner.IsValid() || !HasAuthority() || bInitializedLocalBot || bEndingLocalBotPlay ||
        bRoundBodyCleanupActive || bRetiringCompletedBody)
    {
        OutError = TEXT("A ready authoritative LAN level is required to create a bot.");
        return false;
    }
    const bool Ready = LevelActor->GetWorld() == World && Self.IsValid() &&
        WorldOwner.IsValid() && !World->bIsTearingDown && LevelOwner.IsValid() &&
        LevelActor->IsImportedLevelReadyForNetworkGameplay();
    if (!Ready || !Self.IsValid() || !WorldOwner.IsValid() || World->bIsTearingDown ||
        !LevelOwner.IsValid())
    {
        OutError = TEXT("The LAN bot's level owner changed during initialization.");
        return false;
    }
    ARedFactionMultiplayerGameState* State = World->GetGameState<ARedFactionMultiplayerGameState>();
    const TWeakObjectPtr<ARedFactionMultiplayerGameState> StateOwner = State;
    if (!StateOwner.IsValid() || !State->IsLocalMultiplayerSession())
    {
        OutError = TEXT("The LAN bot's authoritative session is unavailable.");
        return false;
    }
    APawn* InitialPawn = GetPawn();
    const TWeakObjectPtr<APawn> InitialPawnOwner = InitialPawn;
    bool bSpawnStarted = false;
    const FRedFactionMultiplayerSessionSnapshot Snapshot = State->GetSessionSnapshot();
    const int64 Generation = LevelActor->GetImportedLevelGeneration();
    const uint64 Publication = LevelActor->GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame = LevelActor->GetActorTransform();
    const auto Phase = State->GetLocalMultiplayerMatchState().Phase;
    const int32 Round = State->GetLocalMultiplayerMatchState().RoundSequence;
    const auto SessionCurrent = [&]()
    {
        if (!Self.IsValid() || !WorldOwner.IsValid() || World->bIsTearingDown ||
            !LevelOwner.IsValid() || !StateOwner.IsValid() || GetWorld() != World ||
            !Self.IsValid() || !WorldOwner.IsValid() || World->bIsTearingDown ||
            !LevelOwner.IsValid() || !StateOwner.IsValid() || LevelActor->GetWorld() != World ||
            !Self.IsValid() || !WorldOwner.IsValid() || World->bIsTearingDown ||
            !LevelOwner.IsValid() || !StateOwner.IsValid() || !HasAuthority() ||
            bInitializedLocalBot || bEndingLocalBotPlay || bRoundBodyCleanupActive || bRetiringCompletedBody || (!bSpawnStarted &&
                (GetPawn() != InitialPawn || (InitialPawn && !InitialPawnOwner.IsValid()))) ||
            World->GetGameState<ARedFactionMultiplayerGameState>() != State ||
            !State->IsLocalMultiplayerSession() ||
            State->GetLocalMultiplayerMatchState().Phase != Phase ||
            State->GetLocalMultiplayerMatchState().RoundSequence != Round ||
            LevelActor->GetImportedLevelGeneration() != Generation ||
            LevelActor->GetImportedRuntimeGeometryPublicationEpoch() != Publication ||
            !LevelActor->GetActorTransform().Equals(Frame, 0.0)) return false;
        const auto& Current = State->GetSessionSnapshot();
        return Snapshot.IsValid() && Snapshot.ImportedLevelActor == LevelActor &&
            Snapshot.LevelIdentity.Generation == Generation && Current.ImportedLevelActor == LevelActor &&
            Current.SessionRevision == Snapshot.SessionRevision &&
            Current.LevelIdentity.IsExactMatch(Snapshot.LevelIdentity);
    };
    if (!SessionCurrent())
    {
        OutError = TEXT("The LAN bot's initial session receipt is unavailable.");
        return false;
    }
    if (!PlayerState) InitPlayerState();
    if (!SessionCurrent())
    {
        OutError = TEXT("The LAN bot's session changed while allocating its player identity.");
        return false;
    }
    ARedFactionMultiplayerPlayerState* Player = GetPlayerState<ARedFactionMultiplayerPlayerState>();
    const TWeakObjectPtr<ARedFactionMultiplayerPlayerState> PlayerOwner = Player;
    if (!PlayerOwner.IsValid())
    {
        OutError = TEXT("The bot could not obtain a multiplayer player identity.");
        return false;
    }
    const int32 InitialPlayerLife = Player->GetLifeSequence();
    const auto PlayerPointerCurrent = [&]()
    {
        return SessionCurrent() && PlayerOwner.IsValid() &&
            GetPlayerState<ARedFactionMultiplayerPlayerState>() == Player &&
            (bSpawnStarted || Player->GetLifeSequence() == InitialPlayerLife);
    };
    Player->SetIsABot(true);
    if (!PlayerPointerCurrent())
    {
        OutError = TEXT("The LAN bot's player changed while configuring its identity.");
        return false;
    }
    Player->SetPlayerName(FString::Printf(TEXT("Bot %d"), BotNumber));
    if (!PlayerPointerCurrent())
    {
        OutError = TEXT("The LAN bot's player changed while configuring its name.");
        return false;
    }
    const bool IdentityReady = Player->EnsureSessionPlayerIdentity();
    if (!PlayerPointerCurrent() || !IdentityReady)
    {
        OutError = TEXT("The bot's persistent multiplayer identity is unavailable.");
        return false;
    }
    const bool TeamReady = Player->SetRedFactionTeam(INDEX_NONE);
    if (!PlayerPointerCurrent() || !TeamReady)
    {
        OutError = TEXT("The LAN bot's player changed while configuring its team.");
        return false;
    }
    const bool CharacterReady = Player->SetSelectedMultiplayerCharacter(
        ARedFactionBrowserCharacter::PickUnusedMultiplayerCharacter(GetWorld(), Player));
    if (!PlayerPointerCurrent() || !CharacterReady)
    {
        OutError = TEXT("The LAN bot's player changed while configuring its character.");
        return false;
    }
    const FString PlayerIdentity = Player->GetSessionPlayerIdentity();
    const auto PlayerCurrent = [&]()
    {
        return SessionCurrent() && PlayerOwner.IsValid() &&
            GetPlayerState<ARedFactionMultiplayerPlayerState>() == Player &&
            Player->GetSessionPlayerIdentity() == PlayerIdentity && Player->IsABot();
    };
    if (!PlayerCurrent())
    {
        OutError = TEXT("The LAN bot's player identity changed during initialization.");
        return false;
    }
    BotLevel = LevelActor;
    BotSkill = Skill;
    if (auto* Mode = GetWorld()->GetAuthGameMode<ARedFactionBrowserGameMode>())
        Mode->AssignLocalMultiplayerTeam(Player);
    if (!State->TryAcknowledgePlayerLevelReady(Player, LevelActor, Snapshot.SessionRevision,
            Snapshot.LevelIdentity.Generation, Snapshot.LevelIdentity.ContentByteCount,
            Snapshot.LevelIdentity.ContentHash) || !PlayerCurrent())
    {
        OutError = TEXT("The bot's authoritative level identity could not be acknowledged.");
        return false;
    }
    BoundSessionRevision = Snapshot.SessionRevision;
    bSpawnStarted = true;
    if (!SpawnFreshBotBody(OutError)) return false;
    const TWeakObjectPtr<ARedFactionBrowserCharacter> SpawnedBody = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (!PlayerCurrent() || !SpawnedBody.IsValid() || GetPawn() != SpawnedBody.Get() ||
        SpawnedBody->GetController() != this || SpawnedBody->GetPlayerState<ARedFactionMultiplayerPlayerState>() != Player ||
        BoundSessionRevision != Snapshot.SessionRevision || BotLevel.Get() != LevelActor)
    {
        OutError = TEXT("The LAN bot's player/session changed before initialization completed.");
        return false;
    }
    bInitializedLocalBot = true;
    UE_LOG(LogRedFactionMultiplayerBot, Log, TEXT("RF_LAN_BOT_READY player=%s skill=%d life=%d"),
        *Player->GetPlayerName(), static_cast<int32>(Skill), Player->GetLifeSequence());
    return true;
}

bool ARedFactionMultiplayerBotController::SpawnFreshBotBody(FString& OutError)
{
    // This is the existing host LAN AI adapter, not a native RF bot lifecycle.
    // A successful selector does not lease its world across construction and
    // possession callbacks. Retain that ownership through this whole attempt.
    const TWeakObjectPtr<ARedFactionMultiplayerBotController> Self = this;
    UWorld* World = GetWorld();
    const TWeakObjectPtr<UWorld> WorldOwner = World;
    if (!Self.IsValid() || IsActorBeingDestroyed() || bEndingLocalBotPlay || bRoundBodyCleanupActive || bRetiringCompletedBody || !WorldOwner.IsValid() || World->bIsTearingDown)
    {
        OutError = TEXT("The bot spawn controller or world retired during ingress.");
        return false;
    }
    ARedFactionImportedLevelActor* Level = BotLevel.Get();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> LevelOwner = Level;
    ARedFactionMultiplayerPlayerState* Player = GetPlayerState<ARedFactionMultiplayerPlayerState>();
    const TWeakObjectPtr<ARedFactionMultiplayerPlayerState> PlayerOwner = Player;
    APawn* PreviousPawn = GetPawn();
    const TWeakObjectPtr<APawn> PreviousPawnOwner = PreviousPawn;
    ARedFactionBrowserCharacter* PreviousBody = Cast<ARedFactionBrowserCharacter>(PreviousPawn);
    ARedFactionMultiplayerGameState* State = WorldOwner.IsValid()
        ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    const TWeakObjectPtr<ARedFactionMultiplayerGameState> StateOwner = State;
    if (!Self.IsValid() || !HasAuthority() || !WorldOwner.IsValid() || World->bIsTearingDown ||
        !LevelOwner.IsValid() || !PlayerOwner.IsValid() || !StateOwner.IsValid())
    {
        OutError = TEXT("The bot's authoritative spawn owner is unavailable.");
        return false;
    }
    const FRedFactionMultiplayerSessionSnapshot Session = State->GetSessionSnapshot();
    int64 ExpectedBoundRevision = BoundSessionRevision;
    const int64 Generation = Level->GetImportedLevelGeneration();
    const uint64 Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform LevelFrame = Level->GetActorTransform();
    const auto Mode = State->GetRetailHUDPresentation().Mode;
    const auto Phase = State->GetLocalMultiplayerMatchState().Phase;
    const int32 Round = State->GetLocalMultiplayerMatchState().RoundSequence;
    const FString PlayerIdentity = Player->GetSessionPlayerIdentity();
    const int32 Team = Player->GetRedFactionTeam();
    int32 ExpectedCharacter = Player->GetSelectedMultiplayerCharacter();
    int32 ExpectedLife = Player->GetLifeSequence();
    const auto Skill = BotSkill;
    const bool Initialized = bInitializedLocalBot;
    const bool AdvanceRoundLife = bAdvanceLifeOnNextRoundSpawn;
    bool ExpectedAdvanceRoundLife = AdvanceRoundLife;
    const auto PureOwnerCurrent = [&]()
    {
        if (!Self.IsValid() || IsActorBeingDestroyed() || bEndingLocalBotPlay || bRoundBodyCleanupActive || bRetiringCompletedBody || !WorldOwner.IsValid() || World->bIsTearingDown ||
            !LevelOwner.IsValid() || Level->IsActorBeingDestroyed() ||
            !PlayerOwner.IsValid() || !StateOwner.IsValid() || !HasAuthority() ||
            BotLevel.Get() != Level || GetPlayerState<ARedFactionMultiplayerPlayerState>() != Player ||
            World->GetGameState<ARedFactionMultiplayerGameState>() != State ||
            BoundSessionRevision != ExpectedBoundRevision || BotSkill != Skill ||
            bInitializedLocalBot != Initialized || bAdvanceLifeOnNextRoundSpawn != ExpectedAdvanceRoundLife ||
            Level->GetImportedLevelGeneration() != Generation ||
            Level->GetImportedRuntimeGeometryPublicationEpoch() != Publication ||
            !Level->GetActorTransform().Equals(LevelFrame, 0.0) ||
            Player->GetSessionPlayerIdentity() != PlayerIdentity || PlayerIdentity.IsEmpty() ||
            Player->GetRedFactionTeam() != Team ||
            Player->GetSelectedMultiplayerCharacter() != ExpectedCharacter ||
            Player->GetLifeSequence() != ExpectedLife || !Player->HasAuthority() || !Player->IsABot() ||
            !State->IsLocalMultiplayerSession() ||
            State->GetRetailHUDPresentation().Mode != Mode ||
            State->GetLocalMultiplayerMatchState().Phase != Phase ||
            State->GetLocalMultiplayerMatchState().RoundSequence != Round) return false;
        const auto& CurrentSession = State->GetSessionSnapshot();
        return Session.IsValid() && Session.ImportedLevelActor == Level &&
            Session.LevelIdentity.Generation == Generation &&
            CurrentSession.ImportedLevelActor == Level &&
            CurrentSession.SessionRevision == Session.SessionRevision &&
            CurrentSession.LevelIdentity.IsExactMatch(Session.LevelIdentity) &&
            Player->IsReadyForSession(Session);
    };
    const auto OwnerCurrent = [&]()
    {
        // Complete callback-capable queries before the final pure receipt.
        if (!Self.IsValid() || !WorldOwner.IsValid() || !LevelOwner.IsValid() ||
            GetWorld() != World || !Self.IsValid() || !WorldOwner.IsValid() || !LevelOwner.IsValid() ||
            Level->GetWorld() != World || !Self.IsValid() || !WorldOwner.IsValid() ||
            !LevelOwner.IsValid() || World->bIsTearingDown ||
            !Level->IsImportedLevelReadyForNetworkGameplay()) return false;
        return PureOwnerCurrent();
    };
    TWeakObjectPtr<ARedFactionBrowserCharacter> FreshBody;
    bool bFreshAllocated = false;
    bool bFreshPossessed = false;
    bool bCommitted = false;
    bool bPreviousRetired = false;
    const auto AttemptCurrent = [&](APawn* ExpectedPawn)
    {
        if (!OwnerCurrent() || (bFreshAllocated && !FreshBody.IsValid())) return false;
        if (bFreshAllocated && FreshBody->GetWorld() != World) return false;
        if (!PureOwnerCurrent() || (bFreshAllocated &&
                (!FreshBody.IsValid() || FreshBody->IsActorBeingDestroyed())) ||
            GetPawn() != ExpectedPawn) return false;
        if (ExpectedPawn && !IsValid(ExpectedPawn)) return false;
        if (PreviousPawn && !bPreviousRetired &&
            (!PreviousPawnOwner.IsValid() || PreviousPawn->IsActorBeingDestroyed() || PreviousPawn->GetController() !=
                (ExpectedPawn == PreviousPawn ? this : nullptr))) return false;
        return !bFreshAllocated || (FreshBody->GetOwner() == this &&
            FreshBody->GetController() == (ExpectedPawn == FreshBody.Get() ? this : nullptr) &&
            (ExpectedPawn != FreshBody.Get() ||
                FreshBody->GetPlayerState<ARedFactionMultiplayerPlayerState>() == Player));
    };
    const auto Fail = [&](const TCHAR* Reason)
    {
        if (OutError.IsEmpty()) OutError = Reason;
        // Cleanup may retire only this attempt's still-unadopted actor. A
        // changed controller/player/pawn owns its own lifecycle and is never
        // unpossessed or replaced by our rollback.
        ARedFactionBrowserCharacter* Body = FreshBody.Get();
        const bool QueriedOwnWorld = !bCommitted && FreshBody.IsValid() && Self.IsValid() &&
            WorldOwner.IsValid() && Body->GetWorld() == World;
        const auto MayRetire = [&]()
        {
            return !bCommitted && FreshBody.IsValid() && !Body->IsActorBeingDestroyed() &&
                Self.IsValid() && !IsActorBeingDestroyed() && WorldOwner.IsValid() &&
                Body->GetOwner() == this && (!bFreshPossessed || PureOwnerCurrent()) &&
                (!Body->GetController() ||
                    (Body->GetController() == this && GetPawn() == Body && PureOwnerCurrent()));
        };
        if (QueriedOwnWorld && MayRetire())
        {
            if (GetPawn() == Body)
            {
                UnPossess();
                // UnPossess clears the owner; without it the body would stay behind.
                if (FreshBody.IsValid() && !Body->GetOwner() && !Body->GetController()) Body->SetOwner(this);
            }
            const bool StillOwnWorld = FreshBody.IsValid() && Body->GetWorld() == World;
            if (StillOwnWorld && MayRetire() && !Body->GetController()) Body->Destroy();
        }
        if (!bCommitted && OwnerCurrent() && PreviousPawnOwner.IsValid() &&
            !PreviousPawn->IsActorBeingDestroyed() && !GetPawn() && !PreviousPawn->GetController()) Possess(PreviousPawn);
        return false;
    };
    if (!AttemptCurrent(PreviousPawn) || LevelFrame.ContainsNaN())
        return Fail(TEXT("The bot's ready session or prior body changed before spawn selection."));
    if ((PreviousPawnOwner.IsValid() || AdvanceRoundLife) && ExpectedLife >= MAX_int32)
        return Fail(TEXT("The bot's next life sequence is exhausted."));
    FVector FootLocation;
    FRotator SpawnRotation;
    if (!ARedFactionBrowserPlayerController::FindLocalMultiplayerSpawn(
            World, Level, Team, PreviousBody, FootLocation, SpawnRotation, OutError) ||
        !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's spawn owner changed during selection."));
    // A committed shared RF random draw is never rewound when a later host
    // callback retires this attempt.
    const ARedFactionBrowserCharacter* Defaults = GetDefault<ARedFactionBrowserCharacter>();
    const FVector Center = FootLocation + FVector::UpVector *
        (Defaults->GetSimpleCollisionHalfHeight() + 8.0f);
    const FTransform SpawnTransform(FRotator(0, SpawnRotation.Yaw, 0), Center);
    ARedFactionBrowserCharacter* Body = World->SpawnActorDeferred<ARedFactionBrowserCharacter>(
        ARedFactionBrowserCharacter::StaticClass(), SpawnTransform, this, nullptr,
        ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
    FreshBody = Body;
    bFreshAllocated = true;
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's fresh RF body allocation lost its owner."));
    Body->RequestedCharacterIndex = ExpectedCharacter;
    Body->bUseRandomMultiplayerCharacter = false;
    Body->ConfigureAsPreviewEnemy(URedFactionAIPipelineSubsystem::ResolveMatchBotAIPipeline(this));
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during AI configuration."));
    Body->AutoPossessAI = EAutoPossessAI::Disabled;
    Body->AIControllerClass = StaticClass();
    Body->Tags.AddUnique(TEXT("RedFactionEnemy"));
    Body->ConfigureLocalMultiplayerBotSkill(Skill);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during skill configuration."));
    Body->SetMultiplayerRules(true);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during multiplayer-rule configuration."));
    Body->SetMultiplayerFallDamageEnabled(Level->bFallDamage);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during multiplayer configuration."));
    Body->FinishSpawning(SpawnTransform);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during body construction."));
    const bool VisualReady = Body->RefreshRedFactionVisual();
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn) || !VisualReady)
        return Fail(TEXT("The bot's RF visual is unavailable or its owner changed."));
    const bool ResetReady = Body->ResetForMultiplayerRespawn(OutError);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn) || !ResetReady || Body->IsCombatDead())
        return Fail(TEXT("The bot's multiplayer body reset is unavailable or its owner changed."));
    Body->SetActorLocation(FootLocation + FVector::UpVector *
        (Body->GetSimpleCollisionHalfHeight() + 8.0f), false, nullptr, ETeleportType::TeleportPhysics);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during spawn placement."));
    Body->ConfigurePreviewEnemyExploration(Level->ImportedLevel, INDEX_NONE, Level);
    if (!FreshBody.IsValid() || !AttemptCurrent(PreviousPawn))
        return Fail(TEXT("The bot's owner changed during exploration configuration."));
    UnPossess();
    if (!FreshBody.IsValid() || !AttemptCurrent(nullptr))
        return Fail(TEXT("The bot's prior possession changed during unpossession."));
    bFreshPossessed = true;
    Possess(Body);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's fresh body could not retain possession."));
    FString EntityConstructionError;
    const bool NativeBeginReady = Body->BeginDecodedNativeEntityConstruction(EntityConstructionError);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's owner changed during native entity construction."));
    const bool NativeCompleteReady = NativeBeginReady &&
        Body->CompleteDecodedNativeEntityConstruction(EntityConstructionError);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's owner changed during native entity publication."));
    if (!NativeCompleteReady)
        UE_LOG(LogRedFactionMultiplayerBot, Verbose, TEXT("Native bot entity publication pending: %s"), *EntityConstructionError);
    SetControlRotation(SpawnRotation);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's owner changed before committing its new life."));
    const int32 NewCharacter = FMath::Max(Body->CharacterMetadata.ResolvedCharacterIndex, 0);
    // The setters write before ForceNetUpdate, whose world/driver callbacks
    // may retire an owner. Stage the expected write, then fence immediately.
    ExpectedCharacter = NewCharacter;
    const bool CharacterCommitted = Player->SetSelectedMultiplayerCharacter(NewCharacter);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body) || !CharacterCommitted)
        return Fail(TEXT("The bot's selected character could not retain its owner."));
    // Admission above proves Player authority and a non-exhausted life. Record
    // consumption before AdvanceLifeSequence's post-write net callbacks. Never
    // overwrite replacement-round state after a callback returns.
    bCommitted = true;
    BoundSessionRevision = Session.SessionRevision;
    ExpectedBoundRevision = Session.SessionRevision;
    bAdvanceLifeOnNextRoundSpawn = false;
    ExpectedAdvanceRoundLife = false;
    if (PreviousPawnOwner.IsValid() || AdvanceRoundLife)
    {
        ++ExpectedLife;
        const bool LifeCommitted = Player->AdvanceLifeSequence();
        if (!FreshBody.IsValid() || !AttemptCurrent(Body) || !LifeCommitted)
            return Fail(TEXT("The bot's new life could not retain its owner."));
    }
    if (!AttemptCurrent(Body)) return Fail(TEXT("The bot's owner changed while committing its new life."));
    if (IsValid(PreviousBody))
    {
        Level->ResetWeaponsStayForCharacter(PreviousBody);
        if (!FreshBody.IsValid() || !AttemptCurrent(Body))
            return Fail(TEXT("The bot's owner changed while retiring its old loadout."));
        if (PreviousBody->IsCombatDead())
        {
            // UnPossess clears the owner. RetireCompletedBody accepts only
            // bodies of this bot, so without it the dead stay forever.
            if (!PreviousBody->GetOwner() && !PreviousBody->GetController()) PreviousBody->SetOwner(this);
            if (!FreshBody.IsValid() || !AttemptCurrent(Body) || !IsValid(PreviousBody))
                return Fail(TEXT("The bot's owner changed while keeping its old body."));
            if (PreviousBody->IsDeathPresentationFinalized())
            {
                bPreviousRetired = true;
                PendingDeathBodies.AddUnique(PreviousBody);
                const TWeakObjectPtr<ARedFactionBrowserCharacter> PendingBody = PreviousBody;
                if (RetireCompletedBody(PreviousBody))
                    PendingDeathBodies.RemoveAllSwap([&](const auto& Entry) { return Entry == PendingBody; });
            }
            else PendingDeathBodies.AddUnique(PreviousBody);
        }
        else
        {
            bPreviousRetired = true;
            PreviousBody->Destroy();
        }
        if (!FreshBody.IsValid() || !AttemptCurrent(Body))
            return Fail(TEXT("The bot's owner changed while retiring its old body."));
    }
    Body->ForceAuthoritativeCombatSnapshotCorrection(true);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's owner changed during combat snapshot publication."));
    Body->ForceNetUpdate();
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's owner changed during its network update."));
    Body->PresentMultiplayerEntityCreate(Level);
    if (!FreshBody.IsValid() || !AttemptCurrent(Body))
        return Fail(TEXT("The bot's owner changed during entity-create presentation."));
    if (!State->IsLocalMultiplayerGameplayActive())
    {
        Body->SetPreviewWorldPaused(true);
        if (!FreshBody.IsValid() || !AttemptCurrent(Body))
            return Fail(TEXT("The bot's owner changed during round suppression."));
    }
    bAdvanceLifeOnNextRoundSpawn = false;
    FailedSpawnAttempts = 0;
    OutError.Reset();
    UE_LOG(LogRedFactionMultiplayerBot, Log, TEXT("RF_LAN_BOT_SPAWN player=%s body=%s life=%d location=%s"),
        *Player->GetPlayerName(), *Body->GetName(), Player->GetLifeSequence(), *Body->GetActorLocation().ToCompactString());
    return true;
}

bool ARedFactionMultiplayerBotController::IsLocalBotReadyForSession(const int64 Revision) const
{
    const UWorld* World = GetWorld();
    const auto* State = World ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
    const auto* Player = GetPlayerState<ARedFactionMultiplayerPlayerState>();
    const auto* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    return HasAuthority() && bInitializedLocalBot && BoundSessionRevision == Revision &&
        State && State->IsLocalMultiplayerSession() &&
        State->GetSessionSnapshot().SessionRevision == Revision &&
        Player && Player->IsABot() && Player->IsReadyForSession(State->GetSessionSnapshot()) &&
        IsValid(Body) && Body->IsLocalMultiplayerBot() && Body->GetController() == this &&
        Body->GetPlayerState<ARedFactionMultiplayerPlayerState>() == Player &&
        Body->IsAltAICombatTargetAvailable();
}

void ARedFactionMultiplayerBotController::RetireLocalMultiplayerRoundBodies()
{
    const TWeakObjectPtr<ARedFactionMultiplayerBotController> Self = this;
    if (!Self.IsValid() || IsActorBeingDestroyed() || !HasAuthority() || bEndingLocalBotPlay || bRoundBodyCleanupActive) return;
    const uint64 Operation = ++BotBodyCleanupSequence;
    bRoundBodyCleanupActive = true;
    bRetiringCompletedBody = false;
    ON_SCOPE_EXIT
    {
        if (Self.IsValid() && BotBodyCleanupSequence == Operation) bRoundBodyCleanupActive = false;
    };
    const int64 BoundRevision = BoundSessionRevision;
    const bool Initialized = bInitializedLocalBot;
    TArray<FRedFactionBotCapturedBody> PendingSnapshot;
    TArray<FRedFactionBotCapturedBody> CorpseSnapshot;
    for (const auto& Entry : PendingDeathBodies) PendingSnapshot.Add(FRedFactionBotCapturedBody(Entry));
    for (const auto& Entry : RetainedCorpses) CorpseSnapshot.Add(FRedFactionBotCapturedBody(Entry));
    FRedFactionBotCleanupOwner Owner;
    if (!Owner.Capture(this, BotLevel.Get())) return;
    const auto PureCurrent = [&]()
    {
        return Owner.PureCurrent(false) && BotBodyCleanupSequence == Operation &&
            !bEndingLocalBotPlay && bRoundBodyCleanupActive && BoundSessionRevision == BoundRevision &&
            bInitializedLocalBot == Initialized && BotLevel.Get() == Owner.Level.Get();
    };
    const auto Current = [&]() { return Owner.Current(false) && PureCurrent(); };
    if (!Current()) return;
    if (Initialized) bAdvanceLifeOnNextRoundSpawn = true;
    NextSpawnAttemptSeconds = 0.0;
    FailedSpawnAttempts = 0;
    APawn* Body = Owner.Pawn.Get();
    const auto RemoveCaptured = [&](const TWeakObjectPtr<ARedFactionBrowserCharacter>& Entry)
    {
        PendingDeathBodies.RemoveAllSwap([&](const auto& Value) { return Value == Entry; });
        RetainedCorpses.RemoveAllSwap([&](const auto& Value) { return Value == Entry; });
    };
    if (Owner.PawnRaw)
    {
        if (!Owner.Pawn.IsValid() || Body->GetController() != this || Body->GetOwner() != this) return;
        // Retain the old weak claim until this particular actor is retired;
        // a callback may supersede the round before its destruction.
        if (auto* Character = Cast<ARedFactionBrowserCharacter>(Body)) PendingDeathBodies.AddUnique(Character);
        UnPossess();
        if (!Current()) return;
        if (Owner.Pawn.IsValid() && !Body->GetOwner() && !Body->GetController()) Body->SetOwner(this);
        if (!Current()) return;
        if (Owner.Pawn.IsValid() && Owner.PawnCharacter.IsValid() &&
            Owner.PawnCharacter->GetCorpsePresentationOperationSerial() == Owner.PawnOperation && !Body->IsActorBeingDestroyed() && !Body->GetController() && Body->GetOwner() == this)
        {
            UWorld* BodyWorld = Body->GetWorld();
            if (!PureCurrent() || !Owner.Pawn.IsValid()) return;
            if (BodyWorld == Owner.World.Get() && Owner.PawnCharacter.IsValid() &&
                Owner.PawnCharacter->GetCorpsePresentationOperationSerial() == Owner.PawnOperation &&
                !Body->GetController() && Body->GetOwner() == this)
            {
                if (auto* Character = Cast<ARedFactionBrowserCharacter>(Body)) RemoveCaptured(Character);
                Body->Destroy();
            }
        }
        if (!Current()) return;
        if (Owner.PawnCharacter.IsValid() &&
            (Owner.PawnCharacter->GetCorpsePresentationOperationSerial() != Owner.PawnOperation ||
                Body->GetController() || Body->GetOwner() != this)) RemoveCaptured(Owner.PawnCharacter);
    }
    const auto RetireCaptured = [&](const FRedFactionBotCapturedBody& Captured)
    {
        const auto& Entry = Captured.Body;
        if (!Current()) return false;
        if (!Entry.IsValid()) { RemoveCaptured(Entry); return true; }
        if (!Captured.IsCurrent()) { RemoveCaptured(Entry); return true; }
        ARedFactionBrowserCharacter* Actor = Entry.Get();
        AActor* ActorOwner = Actor->GetOwner();
        if (Actor->GetController() || (ActorOwner && ActorOwner != this))
        {
            RemoveCaptured(Entry); // another controller owns its subsequent lifetime
            return true;
        }
        UWorld* ActorWorld = Actor->GetWorld();
        if (!PureCurrent() || !Entry.IsValid()) return false;
        if (!Captured.IsCurrent()) { RemoveCaptured(Entry); return true; }
        if (ActorWorld != Owner.World.Get() || Actor->GetController() || Actor->GetOwner() != ActorOwner)
        {
            RemoveCaptured(Entry);
            return true;
        }
        RemoveCaptured(Entry); // detach only this entry before Destroy callbacks
        if (!Actor->IsActorBeingDestroyed()) Actor->Destroy();
        return PureCurrent();
    };
    for (const auto& Pending : PendingSnapshot) if (!RetireCaptured(Pending)) return;
    for (const auto& Corpse : CorpseSnapshot) if (!RetireCaptured(Corpse)) return;
    // Callback-added entries and a newly adopted pawn belong to their own
    // lifecycle. No blanket Reset or further UnPossess follows these calls.
    if (Current()) SetActorTickEnabled(true);
}

bool ARedFactionMultiplayerBotController::RetireCompletedBody(ARedFactionBrowserCharacter* Body)
{
    const TWeakObjectPtr<ARedFactionMultiplayerBotController> Self = this;
    const TWeakObjectPtr<ARedFactionBrowserCharacter> Source = Body;
    if (!Self.IsValid() || IsActorBeingDestroyed() || !HasAuthority() || bEndingLocalBotPlay ||
        bRetiringCompletedBody || bRoundBodyCleanupActive || !Source.IsValid() || Body->IsActorBeingDestroyed() ||
        Body->GetOwner() != this || Body->GetController() || !Body->IsCombatDead() ||
        !Body->IsDeathPresentationFinalized() || Body->IsMultiplayerCorpse()) return false;
    bRetiringCompletedBody = true;
    const uint64 Operation = ++BotBodyCleanupSequence;
    ON_SCOPE_EXIT
    {
        if (Self.IsValid() && BotBodyCleanupSequence == Operation) bRetiringCompletedBody = false;
    };
    FRedFactionBotCleanupOwner Owner;
    const int64 BoundRevision = BoundSessionRevision;
    const bool Initialized = bInitializedLocalBot;
    uint64 BodyOperation = Body->GetCorpsePresentationOperationSerial();
    if (!Owner.Capture(this, BotLevel.Get()) || !Source.IsValid() ||
        !Owner.State.IsValid() || !Owner.Level.IsValid() || !Owner.Session.IsValid() ||
        Owner.bTearingDown || Owner.bLevelDestroying ||
        Owner.Session.ImportedLevelActor != Owner.Level.Get() ||
        Owner.Session.LevelIdentity.Generation != Owner.Generation ||
        Owner.Session.SessionRevision != BoundRevision) return false;
    bool bConverted = false;
    const auto PureCurrent = [&]()
    {
        return Owner.PureCurrent() && BotBodyCleanupSequence == Operation && bRetiringCompletedBody &&
            !bEndingLocalBotPlay && BoundSessionRevision == BoundRevision &&
            bInitializedLocalBot == Initialized && BotLevel.Get() == Owner.Level.Get() &&
            Source.IsValid() && !Body->IsActorBeingDestroyed() && !Body->GetController() &&
            Body->IsCombatDead() && Body->IsDeathPresentationFinalized() &&
            Body->IsMultiplayerCorpse() == bConverted &&
            Body->GetOwner() == (bConverted ? nullptr : this) &&
            Body->GetCorpsePresentationOperationSerial() == BodyOperation;
    };
    const auto Current = [&]()
    {
        if (!Owner.Current() || !Source.IsValid() || Body->GetWorld() != Owner.World.Get()) return false;
        return PureCurrent();
    };
    if (!Current()) return false;
    const bool Finalized = Body->FinalizeDeathPresentationForRespawn();
    if (!Source.IsValid() || !Finalized) return false;
    BodyOperation = Body->GetCorpsePresentationOperationSerial();
    if (!Current()) return false;
    bool Interrupted = false;
    ARedFactionBrowserCharacter* Corpse = Body->SpawnDedicatedMultiplayerCorpse(&Interrupted);
    const TWeakObjectPtr<ARedFactionBrowserCharacter> CorpseOwner = Corpse;
    if (Interrupted || !Source.IsValid()) return false;
    BodyOperation = Body->GetCorpsePresentationOperationSerial();
    if (!Current()) return false;
    if (Corpse)
    {
        // The dedicated factory owns this mapping before returning. Re-prove
        // it after the corpse's virtual World query; a callback may adopt it.
        if (Corpse == Body || !CorpseOwner.IsValid() || Corpse->GetWorld() != Owner.World.Get() ||
            !PureCurrent() || !CorpseOwner.IsValid() || Corpse->IsActorBeingDestroyed() ||
            Corpse->GetController() || Corpse->GetOwner() || !Corpse->IsCombatDead() ||
            !Corpse->IsMultiplayerCorpse() || Body->GetRetainedDeathCorpseActor() != Corpse) return false;
        RetainedCorpses.AddUnique(Corpse);
        // This is the last source access. Destroy may end the controller or
        // replace its round, so no collection writes follow it.
        const bool Destroyed = Body->Destroy();
        return Destroyed && Owner.PureCurrent() && BotBodyCleanupSequence == Operation;
    }
    const bool Converted = Body->ConvertToMultiplayerCorpse(&Interrupted);
    if (Interrupted || !Source.IsValid() || !Converted) return false;
    BodyOperation = Body->GetCorpsePresentationOperationSerial();
    bConverted = true;
    if (!Current()) return false;
    // The existing in-place conversion remains an explicit host fallback,
    // unlike RF420140/41D2D0's distinct type7 allocation. Retain its completed
    // prefix before the fade's callback-bearing network update.
    RetainedCorpses.AddUnique(Body);
    const bool RetirementStarted = Body->BeginDecodedCorpseRetirement();
    return Current() && (RetirementStarted || Body->IsDecodedCorpseRetiring());
}

void ARedFactionMultiplayerBotController::Tick(const float DeltaSeconds)
{
    const TWeakObjectPtr<ARedFactionMultiplayerBotController> Self = this;
    Super::Tick(DeltaSeconds);
    if (!Self.IsValid() || IsActorBeingDestroyed() || bEndingLocalBotPlay || bRoundBodyCleanupActive || bRetiringCompletedBody || !HasAuthority() || !bInitializedLocalBot) { return; }
    UWorld* TickWorld = GetWorld();
    const TWeakObjectPtr<UWorld> WorldOwner = TickWorld;
    if (!Self.IsValid() || IsActorBeingDestroyed() || !WorldOwner.IsValid() || TickWorld->bIsTearingDown) return;
    TArray<FRedFactionBotCapturedBody> PendingSnapshot;
    for (const auto& Entry : PendingDeathBodies) PendingSnapshot.Add(FRedFactionBotCapturedBody(Entry));
    FRedFactionBotCleanupOwner PendingOwner;
    if (!PendingOwner.Capture(this, BotLevel.Get())) return;
    for (const auto& Captured : PendingSnapshot)
    {
        const auto& Pending = Captured.Body;
        ARedFactionBrowserCharacter* Body = Pending.Get();
        if (!PendingOwner.PureCurrent() || !Self.IsValid() || bEndingLocalBotPlay ||
            bRoundBodyCleanupActive || !bInitializedLocalBot) return;
        if (!IsValid(Body) || !Captured.IsCurrent())
        {
            PendingDeathBodies.RemoveAllSwap([&](const auto& Entry) { return Entry == Pending; });
            continue;
        }
        if (Body->IsDeathPresentationFinalized())
        {
            const bool Retired = RetireCompletedBody(Body);
            // A helper may complete a prefix while its callback replaces the
            // session. That result cannot renew this Tick in the new owner.
            if (!PendingOwner.PureCurrent() || !Self.IsValid() || IsActorBeingDestroyed() ||
                bEndingLocalBotPlay || bRoundBodyCleanupActive || !bInitializedLocalBot) return;
            if (Retired) PendingDeathBodies.RemoveAllSwap([&](const auto& Entry) { return Entry == Pending; });
        }
    }
    RetainedCorpses.RemoveAllSwap([](const auto& Corpse) { return !Corpse.IsValid(); });
    ARedFactionMultiplayerGameState* State = TickWorld->GetGameState<ARedFactionMultiplayerGameState>();
    ARedFactionMultiplayerPlayerState* Player = GetPlayerState<ARedFactionMultiplayerPlayerState>();
    if (!State || !State->IsLocalMultiplayerSession() || !Player ||
        !State->GetSessionSnapshot().IsValid()) { return; }
    if (State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Intermission)
    {
        return;
    }
    const TWeakObjectPtr<ARedFactionMultiplayerGameState> StateOwner = State;
    const TWeakObjectPtr<ARedFactionMultiplayerPlayerState> PlayerOwner = Player;
    APawn* EnteredPawnRaw = GetPawn();
    const TWeakObjectPtr<APawn> EnteredPawn = EnteredPawnRaw;
    const int32 EnteredLife = Player->GetLifeSequence();
    bool bSpawnStarted = false;
    const FRedFactionMultiplayerSessionSnapshot Snapshot = State->GetSessionSnapshot();
    ARedFactionImportedLevelActor* Level = Snapshot.ImportedLevelActor.Get();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> InitialLevelOwner = Level;
    if (!InitialLevelOwner.IsValid()) return;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> LevelOwner = Level;
    const int64 EnteredBoundRevision = BoundSessionRevision;
    const uint64 Publication = Level->GetImportedRuntimeGeometryPublicationEpoch();
    const FTransform Frame = Level->GetActorTransform();
    const auto Mode = State->GetRetailHUDPresentation().Mode;
    const auto EnteredPhase = State->GetLocalMultiplayerMatchState().Phase;
    const int32 EnteredRound = State->GetLocalMultiplayerMatchState().RoundSequence;
    if (!InitialLevelOwner.IsValid() || !Level->IsImportedLevelReadyForNetworkGameplay() ||
        !Self.IsValid() || !WorldOwner.IsValid() || TickWorld->bIsTearingDown ||
        !InitialLevelOwner.IsValid() || !StateOwner.IsValid() || !PlayerOwner.IsValid()) { return; }
    const auto SessionStillCurrent = [&](const bool AllowCommittedBound = false)
    {
        if (!Self.IsValid() || !WorldOwner.IsValid() || WorldOwner->bIsTearingDown ||
            GetWorld() != WorldOwner.Get() || !Self.IsValid() || !WorldOwner.IsValid() ||
            WorldOwner->bIsTearingDown || !StateOwner.IsValid() || !PlayerOwner.IsValid() ||
            !LevelOwner.IsValid() || IsActorBeingDestroyed() ||
            (!bSpawnStarted && (GetPawn() != EnteredPawnRaw ||
                (EnteredPawnRaw && !EnteredPawn.IsValid()) || Player->GetLifeSequence() != EnteredLife)) ||
            GetPlayerState<ARedFactionMultiplayerPlayerState>() != Player ||
            WorldOwner->GetGameState<ARedFactionMultiplayerGameState>() != State ||
            (BoundSessionRevision != EnteredBoundRevision &&
                (!AllowCommittedBound || BoundSessionRevision != Snapshot.SessionRevision)) ||
            Level->GetImportedRuntimeGeometryPublicationEpoch() != Publication ||
            !Level->GetActorTransform().Equals(Frame, 0.0) ||
            State->GetRetailHUDPresentation().Mode != Mode ||
            State->GetLocalMultiplayerMatchState().Phase != EnteredPhase ||
            State->GetLocalMultiplayerMatchState().RoundSequence != EnteredRound) return false;
        const auto& Current = State->GetSessionSnapshot();
        return bInitializedLocalBot && State->IsLocalMultiplayerSession() &&
            Current.ImportedLevelActor == Level && Current.SessionRevision == Snapshot.SessionRevision &&
            Current.LevelIdentity.IsExactMatch(Snapshot.LevelIdentity) &&
            Level->GetImportedLevelGeneration() == Snapshot.LevelIdentity.Generation;
    };
    if (!SessionStillCurrent()) return;
    bool bReplacementLevel = false;
    if (BoundSessionRevision != Snapshot.SessionRevision)
    {
        BotLevel = Level;
        if (!State->TryAcknowledgePlayerLevelReady(Player,Level,Snapshot.SessionRevision,
                Snapshot.LevelIdentity.Generation,Snapshot.LevelIdentity.ContentByteCount,
                Snapshot.LevelIdentity.ContentHash) || !SessionStillCurrent()) { return; }
        bReplacementLevel = true;
    }
    if (!SessionStillCurrent()) return;
    const double Now = WorldOwner->GetTimeSeconds();
    ARedFactionBrowserCharacter* Body = Cast<ARedFactionBrowserCharacter>(GetPawn());
    if (State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Loading &&
        !bReplacementLevel && IsValid(Body))
    {
        // Loading may replace an old-generation body, but may not turn a
        // death from the previous round into a premature ordinary respawn.
        return;
    }
    const bool bRespawnReady = !Body || bReplacementLevel ||
        (Body->IsCombatDead() && Body->GetCombatDeathTimeSeconds() >= 0 &&
            Now + KINDA_SMALL_NUMBER >= Body->GetCombatDeathTimeSeconds() + 1.0);
    if (!bRespawnReady || Now < NextSpawnAttemptSeconds) { return; }
    const bool WillAdvanceLife = EnteredPawn.IsValid() || bAdvanceLifeOnNextRoundSpawn;
    FString Error;
    bSpawnStarted = true;
    const bool Spawned = SpawnFreshBotBody(Error);
    // A returned result owns exactly the pawn/life at this boundary. The
    // following session query can invoke callbacks that adopt another owner.
    if (!Self.IsValid() || !PlayerOwner.IsValid() ||
        GetPlayerState<ARedFactionMultiplayerPlayerState>() != Player) return;
    APawn* ReturnedPawnRaw = GetPawn();
    const TWeakObjectPtr<APawn> ReturnedPawn = ReturnedPawnRaw;
    const int32 ReturnedLife = Player->GetLifeSequence();
    // Do not acknowledge or count a result into a replacement round/player.
    if (!SessionStillCurrent(true) || GetPawn() != ReturnedPawnRaw ||
        (ReturnedPawnRaw && (!ReturnedPawn.IsValid() || ReturnedPawnRaw->IsActorBeingDestroyed())) ||
        Player->GetLifeSequence() != ReturnedLife) return;
    if (Spawned)
    {
        BoundSessionRevision = Snapshot.SessionRevision;
    }
    else
    {
        // A failed presentation after the life commit is not a retryable
        // allocation failure. Keep the consumed life/round receipt intact.
        ARedFactionBrowserCharacter* CurrentBody = Cast<ARedFactionBrowserCharacter>(GetPawn());
        if (BoundSessionRevision == Snapshot.SessionRevision && !bAdvanceLifeOnNextRoundSpawn &&
            IsValid(CurrentBody) && CurrentBody != EnteredPawn.Get() && CurrentBody->IsLocalMultiplayerBot() &&
            CurrentBody->GetOwner() == this && CurrentBody->GetController() == this &&
            CurrentBody->GetPlayerState<ARedFactionMultiplayerPlayerState>() == Player &&
            Player->GetLifeSequence() == int64(EnteredLife) + (WillAdvanceLife ? 1 : 0) &&
            !CurrentBody->IsCombatDead()) return;
        if (GetPawn() != EnteredPawnRaw || (EnteredPawnRaw && !EnteredPawn.IsValid()) ||
            Player->GetLifeSequence() != EnteredLife) return;
        NextSpawnAttemptSeconds = Now + 1.0;
        if (++FailedSpawnAttempts >= 3)
        {
            UE_LOG(LogRedFactionMultiplayerBot,Error,TEXT("RF_LAN_BOT_FAILURE reason=%s"),*Error);
            const TWeakObjectPtr<UGameInstance> Instance = GetGameInstance();
            if (!SessionStillCurrent(true) || GetPawn() != EnteredPawnRaw ||
                (EnteredPawnRaw && (!EnteredPawn.IsValid() || EnteredPawnRaw->IsActorBeingDestroyed())) ||
                Player->GetLifeSequence() != EnteredLife || !Instance.IsValid()) return;
            if (URedFactionLocalMultiplayerSubsystem* Session =
                    Instance->GetSubsystem<URedFactionLocalMultiplayerSubsystem>()) Session->ReportFailure(Error);
        }
    }
}

void ARedFactionMultiplayerBotController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    const TWeakObjectPtr<ARedFactionMultiplayerBotController> Self = this;
    if (!Self.IsValid() || bEndingLocalBotPlay) return;
    bEndingLocalBotPlay = true;
    bRoundBodyCleanupActive = false;
    bInitializedLocalBot = false;
    bRetiringCompletedBody = false;
    const uint64 Operation = ++BotBodyCleanupSequence;
    // Detach terminal ownership before any callback. Reentry cannot clear or
    // traverse arrays subsequently populated by a different lifecycle.
    const auto PendingClaims = MoveTemp(PendingDeathBodies);
    const auto CorpseClaims = MoveTemp(RetainedCorpses);
    TArray<FRedFactionBotCapturedBody> PendingSnapshot;
    TArray<FRedFactionBotCapturedBody> CorpseSnapshot;
    for (const auto& Entry : PendingClaims) PendingSnapshot.Add(FRedFactionBotCapturedBody(Entry));
    for (const auto& Entry : CorpseClaims) CorpseSnapshot.Add(FRedFactionBotCapturedBody(Entry));
    FRedFactionBotCleanupOwner Owner;
    const bool Captured = Owner.Capture(this, BotLevel.Get());
    const auto PureCurrent = [&]()
    {
        return Captured && Owner.PureCurrent(false) && BotBodyCleanupSequence == Operation &&
            bEndingLocalBotPlay && !bInitializedLocalBot;
    };
    const auto Current = [&]() { return Captured && Owner.Current(false) && PureCurrent(); };
    if (Current())
    {
        APawn* Body = Owner.Pawn.Get();
        if (Owner.PawnRaw && Owner.Pawn.IsValid() && GetPawn() == Body && Body->GetController() == this)
        {
            UnPossess();
            // UnPossess clears the owner; without it the body would stay behind.
            if (Current() && Owner.bAuthority && Owner.Pawn.IsValid() && !Body->GetOwner() && !Body->GetController()) Body->SetOwner(this);
            if (Current() && Owner.Pawn.IsValid() && Owner.PawnCharacter.IsValid() &&
                Owner.PawnCharacter->GetCorpsePresentationOperationSerial() == Owner.PawnOperation &&
                !Body->IsActorBeingDestroyed() &&
                !Body->GetController() && Body->GetOwner() == this && Owner.bAuthority)
            {
                UWorld* BodyWorld = Body->GetWorld();
                if (PureCurrent() && Owner.Pawn.IsValid() && Owner.PawnCharacter.IsValid() &&
                    Owner.PawnCharacter->GetCorpsePresentationOperationSerial() == Owner.PawnOperation &&
                    BodyWorld == Owner.World.Get() &&
                    !Body->GetController() && Body->GetOwner() == this) Body->Destroy();
            }
        }
        const auto RetireCaptured = [&](const FRedFactionBotCapturedBody& CapturedBody)
        {
            const auto& Entry = CapturedBody.Body;
            if (!Current()) return false;
            if (!Owner.bAuthority || !Entry.IsValid()) return true;
            if (!CapturedBody.IsCurrent()) return true;
            ARedFactionBrowserCharacter* Actor = Entry.Get();
            AActor* ActorOwner = Actor->GetOwner();
            if (Actor->GetController() || (ActorOwner && ActorOwner != this)) return true;
            UWorld* ActorWorld = Actor->GetWorld();
            if (!PureCurrent() || !Entry.IsValid()) return false;
            if (!CapturedBody.IsCurrent()) return true;
            if (ActorWorld == Owner.World.Get() && !Actor->IsActorBeingDestroyed() &&
                !Actor->GetController() && Actor->GetOwner() == ActorOwner) Actor->Destroy();
            return PureCurrent();
        };
        bool Continue = Current();
        for (const auto& Pending : PendingSnapshot) if (Continue) Continue = RetireCaptured(Pending);
        for (const auto& Corpse : CorpseSnapshot) if (Continue) Continue = RetireCaptured(Corpse);
    }
    // Base EndPlay owns its own movement/perception teardown. A callback that
    // already retired this controller cannot authorize further member calls.
    if (Self.IsValid()) Super::EndPlay(EndPlayReason);
}
