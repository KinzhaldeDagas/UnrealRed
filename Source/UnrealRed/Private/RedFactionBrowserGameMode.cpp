#include "RedFactionBrowserGameMode.h"

#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserHUD.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionCaptureTheFlag.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerBotController.h"
#include "Engine/GameInstance.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/GameSession.h"
#include "Kismet/GameplayStatics.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLocalGameMode, Log, All);

namespace
{
    int32 AddRfMultiplayerFrag(const int32 Score, const int32 Delta)
    {
        // RF 0x4E26A0 stores the result in a signed 16-bit word. Keep that
        // boundary explicit rather than relying on a narrowing signed cast.
        const uint16 Bits = static_cast<uint16>(static_cast<uint16>(Score) + Delta);
        return Bits < 0x8000 ? static_cast<int32>(Bits) : static_cast<int32>(Bits) - 0x10000;
    }
}

ARedFactionBrowserGameMode::ARedFactionBrowserGameMode()
{
    DefaultPawnClass = ARedFactionBrowserCharacter::StaticClass();
    PlayerControllerClass = ARedFactionBrowserPlayerController::StaticClass();
    GameStateClass = ARedFactionMultiplayerGameState::StaticClass();
    PlayerStateClass = ARedFactionMultiplayerPlayerState::StaticClass();
    HUDClass = ARedFactionBrowserHUD::StaticClass();
    bUseSeamlessTravel = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = 0.1f;
}

void ARedFactionBrowserGameMode::InitGame(
    const FString& MapName, const FString& Options, FString& ErrorMessage)
{
    Super::InitGame(MapName,Options,ErrorMessage);
    BodyCreditHistory.Reset();
    BodyCreditSessionRevision = 0;
    if (!ErrorMessage.IsEmpty() ||
        UGameplayStatics::ParseOption(Options,TEXT("RFLocalMultiplayer")) != TEXT("1"))
    {
        return;
    }
    URedFactionLocalMultiplayerSubsystem* Session = GetGameInstance()
        ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    if (!Session || !Session->IsHosting() || !Session->IsHostInstallSourceCurrent())
    {
        ErrorMessage = TEXT("The LAN host request is no longer valid for the selected installation.");
        if (Session) { Session->ReportFailure(ErrorMessage); }
        return;
    }
    bLocalMultiplayerMatch = true;
    bStartPlayersAsSpectators = true;
    LocalMaximumPlayers = Session->GetHostOptions().MaxPlayers;
    LocalBotCount = Session->GetHostOptions().BotCount;
    LocalCaptureLimit = Session->GetHostOptions().CaptureLimit;
    LocalFragLimit = Session->GetHostOptions().FragLimit;
    LocalTimeLimitMinutes = Session->GetHostOptions().TimeLimitMinutes;
    if (GameSession) { GameSession->MaxPlayers = LocalMaximumPlayers; }
}

void ARedFactionBrowserGameMode::StartPlay()
{
    Super::StartPlay();
    if (!bLocalMultiplayerMatch) { return; }
    URedFactionLocalMultiplayerSubsystem* Session = GetGameInstance()
        ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    ARedFactionMultiplayerGameState* State = GetGameState<ARedFactionMultiplayerGameState>();
    if (!Session || !Session->IsHostInstallSourceCurrent() || !State)
    {
        if (Session) { Session->ReportFailure(TEXT("The LAN host lost its validated installation or game state.")); }
        return;
    }
    UNetDriver* Driver = GetWorld()->GetNetDriver();
    if (!Session->GetHostOptions().bOfflinePractice &&
        (!Driver || !Driver->LowLevelGetNetworkNumber().EndsWith(
            FString::Printf(TEXT(":%d"),Session->GetHostOptions().Port))))
    {
        Session->ReportFailure(TEXT("The selected LAN port could not be opened. Choose another port."));
        return;
    }
    State->SetLocalMultiplayerSession(true);
    FRedFactionLocalMultiplayerMatchState Match;
    Match.RoundSequence = LocalRoundSequence;
    Match.FragLimit = LocalFragLimit;
    Match.TimeLimitMinutes = LocalTimeLimitMinutes;
    State->SetLocalMultiplayerMatchState(Match);
    LocalLoadingDeadlineSeconds = GetWorld()->GetTimeSeconds() + 90.0;
    State->SetRetailHUDMode(Session->GetHostOptions().MatchMode);
    // The small score list never closed. The full board is on its own key.
    State->SetRetailCompactScoreboardEnabled(false);
    LocalMultiplayerLevel = GetWorld()->SpawnActorDeferred<ARedFactionImportedLevelActor>(
        ARedFactionImportedLevelActor::StaticClass(),FTransform::Identity,this,nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    FString Error;
    if (LocalMultiplayerLevel)
    {
        LocalMultiplayerLevel->VirtualLevelFileName = Session->GetHostOptions().LogicalLevelFileName;
        LocalMultiplayerLevel->RoomIndex = INDEX_NONE;
        LocalMultiplayerLevel->bIncludeTransparent = false;
        LocalMultiplayerLevel->bIncludeSkyRooms = true;
        LocalMultiplayerLevel->bCreateCollision = true;
        LocalMultiplayerLevel->bImportOnBeginPlay = false;
        LocalMultiplayerLevel->bEnableUnrealGeo = true;
        LocalMultiplayerLevel->bPartitionLargeUnrealGeoSections = true;
        LocalMultiplayerLevel->bBuildNavMeshOnImport = LocalBotCount > 0;
        LocalMultiplayerLevel->FinishSpawning(FTransform::Identity);
        if (LocalMultiplayerLevel->ImportNow(Error) &&
            LocalMultiplayerLevel->ImportedLevel.LevelInfo.bMultiplayerLevel &&
            Session->IsHostInstallSourceCurrent())
        {
            bLocalMultiplayerLevelImported = true;
            ResetLocalMatchPresentation();
            if (!ResetCaptureTheFlag(Error)) { Session->ReportFailure(Error); return; }
            UE_LOG(LogRedFactionLocalGameMode,Log,
                TEXT("RF_LAN_LEVEL_IMPORTED level=%s generation=%lld max_players=%d"),
                *LocalMultiplayerLevel->ImportedLevel.LogicalFileName,
                LocalMultiplayerLevel->GetImportedLevelGeneration(),LocalMaximumPlayers);
            return;
        }
        LocalMultiplayerLevel->Destroy();
        LocalMultiplayerLevel = nullptr;
    }
    Session->ReportFailure(Error.IsEmpty()
        ? TEXT("The multiplayer level could not be imported from the selected installation.") : Error);
}

void ARedFactionBrowserGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
    // Entry has no RF content yet. A LAN entrant gets its first physical body
    // only after both peers have finished exact-identity reconstruction/cooking.
    if (!bLocalMultiplayerMatch)
    {
        Super::HandleStartingNewPlayer_Implementation(NewPlayer);
    }
}

void ARedFactionBrowserGameMode::PreLogin(const FString& Options, const FString& Address,
    const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)
{
    Super::PreLogin(Options,Address,UniqueId,ErrorMessage);
    if (bLocalMultiplayerMatch && ErrorMessage.IsEmpty() &&
        GetNumPlayers() + GetNumSpectators() >= LocalMaximumPlayers)
    {
        ErrorMessage = TEXT("This LAN game is full.");
    }
}

void ARedFactionBrowserGameMode::PostLogin(APlayerController* NewPlayer)
{
    Super::PostLogin(NewPlayer);

    ARedFactionMultiplayerPlayerState* RedFactionPlayerState = NewPlayer
        ? NewPlayer->GetPlayerState<ARedFactionMultiplayerPlayerState>()
        : nullptr;
    if (!RedFactionPlayerState)
    {
        return;
    }

    RedFactionPlayerState->EnsureSessionPlayerIdentity();
    if (const ARedFactionBrowserPlayerController* BrowserController =
            Cast<ARedFactionBrowserPlayerController>(NewPlayer))
    {
        if (RedFactionPlayerState->GetRedFactionTeam() == INDEX_NONE &&
            BrowserController->PlayerRespawnTeam != INDEX_NONE)
        {
            RedFactionPlayerState->SetRedFactionTeam(
                BrowserController->PlayerRespawnTeam);
        }
    }

    if (bLocalMultiplayerMatch)
    {
        AssignLocalMultiplayerTeam(RedFactionPlayerState);
        if (ARedFactionBrowserPlayerController* BrowserController =
                Cast<ARedFactionBrowserPlayerController>(NewPlayer))
        {
            PlayerJoinTimes.Add(BrowserController,GetWorld()->GetTimeSeconds());
            UE_LOG(LogRedFactionLocalGameMode,Log,TEXT("RF_LAN_PLAYER_CONNECTED player=%s"),
                *RedFactionPlayerState->GetPlayerName());
            if (GetNumPlayers() + GetNumSpectators() > LocalMaximumPlayers)
            {
                RejectLocalMultiplayerPlayer(BrowserController,TEXT("This LAN game is full."));
            }
        }
    }
}

FString ARedFactionBrowserGameMode::InitNewPlayer(APlayerController* NewPlayerController,
    const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
    FString RequestedName;
    if (bLocalMultiplayerMatch)
    {
        const FString Input = UGameplayStatics::ParseOption(Options,TEXT("RFPlayerName"));
        FString Error;
        if (!Input.IsEmpty() && !URedFactionLocalMultiplayerSubsystem::NormalizePlayerName(
                Input,RequestedName,Error))
        {
            return Error;
        }
    }
    FString Error = Super::InitNewPlayer(NewPlayerController,UniqueId,Options,Portal);
    if (Error.IsEmpty() && bLocalMultiplayerMatch && !RequestedName.IsEmpty())
    {
        // ULocalPlayer overwrites the standard Name option with the machine
        // nickname. Preserve the name explicitly entered in the LAN form.
        ChangeName(NewPlayerController,RequestedName,false);
    }
    return Error;
}

void ARedFactionBrowserGameMode::Logout(AController* Exiting)
{
    if (ARedFactionBrowserPlayerController* Controller = Cast<ARedFactionBrowserPlayerController>(Exiting))
    {
        InitializedPlayerRevisions.Remove(Controller);
        PlayerJoinTimes.Remove(Controller);
        PlayerNextSpawnAttempt.Remove(Controller);
        PlayerSpawnAttempts.Remove(Controller);
    }
    Super::Logout(Exiting);
}

void ARedFactionBrowserGameMode::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bLocalMultiplayerMatch || !bLocalMultiplayerLevelImported) { return; }
    ARedFactionMultiplayerGameState* State = GetGameState<ARedFactionMultiplayerGameState>();
    if (!State) { return; }
    const double MatchNow = GetWorld()->GetTimeSeconds();
    if (State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Intermission)
    {
        if (MatchNow >= State->GetLocalMultiplayerMatchState().IntermissionEndServerWorldTimeSeconds) { ReloadLocalMatch(); }
        return;
    }
    if (State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Loading &&
        MatchNow > LocalLoadingDeadlineSeconds)
    {
        if (auto* Session = GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>())
        { Session->ReportFailure(TEXT("The next LAN round did not finish loading within 90 seconds.")); }
        return;
    }
    if (!State->GetSessionSnapshot().IsValid()) { return; }
    const FRedFactionMultiplayerSessionSnapshot Snapshot = State->GetSessionSnapshot();
    ARedFactionImportedLevelActor* Level = Snapshot.ImportedLevelActor;
    if (!IsValid(Level) || !Level->IsImportedLevelReadyForNetworkGameplay()) { return; }
    if (!bLocalBotsCreated)
    {
        URedFactionLocalMultiplayerSubsystem* Session = GetGameInstance()
            ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
        if (!Session || !Session->IsHosting()) { return; }
        const int32 BatchEnd = LocalMultiplayerBots.Num() + FMath::Min(8, LocalBotCount - LocalMultiplayerBots.Num());
        for (int32 I = LocalMultiplayerBots.Num(); I < BatchEnd; ++I)
        {
            FActorSpawnParameters Parameters;
            Parameters.Owner = this;
            ARedFactionMultiplayerBotController* Bot =
                GetWorld()->SpawnActor<ARedFactionMultiplayerBotController>(Parameters);
            FString Error;
            if (!Bot || !Bot->InitializeLocalBot(Level,I + 1,Session->GetHostOptions().BotSkill,Error))
            {
                if (IsValid(Bot)) { Bot->Destroy(); }
                for (ARedFactionMultiplayerBotController* Existing : LocalMultiplayerBots)
                {
                    if (IsValid(Existing)) { Existing->Destroy(); }
                }
                LocalMultiplayerBots.Reset();
                Session->ReportFailure(Error.IsEmpty()
                    ? TEXT("The configured LAN opponents could not be initialized.") : Error);
                return;
            }
            LocalMultiplayerBots.Add(Bot);
        }
        bLocalBotsCreated = LocalMultiplayerBots.Num() == LocalBotCount;
        LocalLoadingDeadlineSeconds = GetWorld()->GetTimeSeconds() + 90.0;
        if (!bLocalBotsCreated) return;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    TArray<TPair<ARedFactionBrowserPlayerController*,FString>> Rejections;
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        ARedFactionBrowserPlayerController* Controller = Cast<ARedFactionBrowserPlayerController>(It->Get());
        ARedFactionMultiplayerPlayerState* Player = Controller
            ? Controller->GetPlayerState<ARedFactionMultiplayerPlayerState>() : nullptr;
        if (!Controller || !Player ||
            InitializedPlayerRevisions.FindRef(Controller) == Snapshot.SessionRevision)
        {
            continue;
        }
        if (InitializedPlayerRevisions.Contains(Controller))
        {
            InitializedPlayerRevisions.Remove(Controller);
            PlayerJoinTimes.Add(Controller,Now);
            PlayerNextSpawnAttempt.Remove(Controller);
            PlayerSpawnAttempts.Remove(Controller);
        }
        const double* Joined = PlayerJoinTimes.Find(Controller);
        if (!Joined) { PlayerJoinTimes.Add(Controller,Now); Joined = PlayerJoinTimes.Find(Controller); }
        if (!Player->IsReadyForSession(Snapshot))
        {
            if (Now - *Joined > 90.0)
            {
                Rejections.Emplace(Controller,TEXT("The selected installation did not finish matching the server level within 90 seconds."));
            }
            continue;
        }
        if (Now < PlayerNextSpawnAttempt.FindRef(Controller)) { continue; }
        FString Error;
        if (Controller->InitializeLocalMultiplayerPlayer(Level,Error))
        {
            InitializedPlayerRevisions.Add(Controller,Snapshot.SessionRevision);
            PlayerNextSpawnAttempt.Remove(Controller);
            PlayerSpawnAttempts.Remove(Controller);
            UE_LOG(LogRedFactionLocalGameMode,Log,
                TEXT("RF_LAN_PLAYER_READY player=%s generation=%lld revision=%lld"),
                *Player->GetPlayerName(),Snapshot.LevelIdentity.Generation,Snapshot.SessionRevision);
        }
        else
        {
            int32& Attempts = PlayerSpawnAttempts.FindOrAdd(Controller);
            ++Attempts;
            if (Attempts >= 3)
            {
                Rejections.Emplace(Controller,Error.IsEmpty()
                    ? TEXT("A valid RF player body could not be created.") : Error);
            }
            else { PlayerNextSpawnAttempt.Add(Controller,Now + 1.0); }
        }
    }
    for (const auto& Rejection : Rejections)
    {
        RejectLocalMultiplayerPlayer(Rejection.Key,Rejection.Value);
    }
    for (auto It = ScoredPlayerLives.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid()) { It.RemoveCurrent(); }
    }
    if (State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Loading)
    {
        auto* Host = Cast<ARedFactionBrowserPlayerController>(GetWorld()->GetFirstPlayerController());
        bool bReady = Host && Host->IsLocalController() &&
            InitializedPlayerRevisions.FindRef(Host) == Snapshot.SessionRevision;
        for (ARedFactionMultiplayerBotController* Bot : LocalMultiplayerBots)
        {
            bReady &= IsValid(Bot) && Bot->IsLocalBotReadyForSession(Snapshot.SessionRevision);
            // The previous body's pause owns controller suppression. Permit
            // the controller to build a replacement while gameplay stays shut.
            if (IsValid(Bot)) { Bot->SetActorTickEnabled(true); }
        }
        if (!bReady) { return; }
        FRedFactionLocalMultiplayerMatchState Match = State->GetLocalMultiplayerMatchState();
        Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Playing;
        Match.RoundSequence = LocalRoundSequence;
        State->SetLocalMultiplayerMatchState(Match);
        LocalRoundStartSeconds = Now;
        if (State->GetRetailHUDPresentation().IsActive())
            State->StartRetailMatchTimer(LocalTimeLimitMinutes * 60.0f);
        else
            State->ClearRetailMatchTimer();
        State->SetRetailServerLoadingNewLevel(false);
        SetLocalMatchSuppressed(false);
        UE_LOG(LogRedFactionLocalGameMode,Log,TEXT("RF_LAN_ROUND_PLAYING round=%d revision=%lld generation=%lld frag_limit=%d time_minutes=%d"),
            LocalRoundSequence,Snapshot.SessionRevision,Snapshot.LevelIdentity.Generation,LocalFragLimit,LocalTimeLimitMinutes);
    }
    if (IsValid(CaptureTheFlag)) { CaptureTheFlag->Update(); }
    if (State->IsLocalMultiplayerGameplayActive() && State->GetRetailHUDPresentation().IsActive())
    {
        TArray<int32,TInlineAllocator<32>> Scores;
        const bool bCaptures = State->GetRetailHUDPresentation().Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag;
        if (State->GetRetailHUDPresentation().IsTeamMode())
        {
            Scores.Add(State->GetRetailHUDPresentation().RedTeamScore);
            Scores.Add(State->GetRetailHUDPresentation().BlueTeamScore);
        }
        else
        {
            for (APlayerState* Player : State->PlayerArray)
            { if (auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Player)) { Scores.Add(RF->GetRedFactionScore()); } }
        }
        const auto Reason = EvaluateLocalMatchEnd(bCaptures ? LocalCaptureLimit : LocalFragLimit,
            LocalTimeLimitMinutes*60.0f,Now-LocalRoundStartSeconds,Scores);
        if (Reason != ERedFactionLocalMultiplayerMatchEndReason::None) { BeginLocalMatchIntermission(Reason); }
    }
}

ERedFactionLocalMultiplayerMatchEndReason ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(
    const int32 FragLimit, const float TimeLimitSeconds, const double ElapsedSeconds, TConstArrayView<int32> Scores)
{
    // RF 0x48F490 compares signed 16-bit frags before the positive time limit.
    for (const int32 Score : Scores)
    { if (AddRfMultiplayerFrag(Score,0) >= FragLimit) { return ERedFactionLocalMultiplayerMatchEndReason::FragLimit; } }
    return FMath::IsFinite(ElapsedSeconds) && TimeLimitSeconds > 0 && ElapsedSeconds >= TimeLimitSeconds
        ? ERedFactionLocalMultiplayerMatchEndReason::TimeLimit : ERedFactionLocalMultiplayerMatchEndReason::None;
}

void ARedFactionBrowserGameMode::SetLocalMatchSuppressed(const bool bSuppressed)
{
    if (IsValid(LocalMultiplayerLevel)) { LocalMultiplayerLevel->SetImportedWorldPaused(bSuppressed); }
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    { if (auto* PC = Cast<ARedFactionBrowserPlayerController>(It->Get())) { PC->UpdateLocalMultiplayerMatchPresentation(); } }
    for (ARedFactionMultiplayerBotController* Bot : LocalMultiplayerBots)
    { if (IsValid(Bot)) { if (auto* Body = Cast<ARedFactionBrowserCharacter>(Bot->GetPawn())) { Body->SetPreviewWorldPaused(bSuppressed); } } }
}

void ARedFactionBrowserGameMode::BeginLocalMatchIntermission(const ERedFactionLocalMultiplayerMatchEndReason Reason)
{
    auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    if (!State || !State->IsLocalMultiplayerGameplayActive()) { return; }
    FRedFactionLocalMultiplayerMatchState Match = State->GetLocalMultiplayerMatchState();
    Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Intermission;
    Match.EndReason = Reason;
    // RF panel 34 initializer 0x4A5BB0 arms exactly 10000 ms.
    Match.IntermissionEndServerWorldTimeSeconds = GetWorld()->GetTimeSeconds() + 10.0;
    State->SetLocalMultiplayerMatchState(Match);
    State->ClearRetailMatchTimer();
    SetLocalMatchSuppressed(true);
    UE_LOG(LogRedFactionLocalGameMode,Log,TEXT("RF_LAN_INTERMISSION round=%d reason=%d until=%.3f"),
        LocalRoundSequence,static_cast<int32>(Reason),Match.IntermissionEndServerWorldTimeSeconds);
}

bool ARedFactionBrowserGameMode::ReloadLocalMatch()
{
    auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    auto* Session = GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>();
    if (!State || !Session || !Session->IsHostInstallSourceCurrent() || !IsValid(LocalMultiplayerLevel) || LocalRoundSequence == MAX_int32)
    { if (Session) { Session->ReportFailure(TEXT("The next LAN round lost its level or selected installation.")); } return false; }
    LocalBotCount = Session->GetHostOptions().BotCount;
    LocalCaptureLimit = Session->GetHostOptions().CaptureLimit;
    while (LocalMultiplayerBots.Num() > LocalBotCount)
    {
        auto Bot = LocalMultiplayerBots.Pop();
        if (IsValid(Bot)) { Bot->RetireLocalMultiplayerRoundBodies(); Bot->Destroy(); }
    }
    bLocalBotsCreated = LocalMultiplayerBots.Num() == LocalBotCount;
    LocalMultiplayerLevel->bBuildNavMeshOnImport = LocalBotCount > 0;
    FRedFactionLocalMultiplayerMatchState Match = State->GetLocalMultiplayerMatchState();
    Match.Phase = ERedFactionLocalMultiplayerMatchPhase::Loading;
    Match.EndReason = ERedFactionLocalMultiplayerMatchEndReason::None;
    Match.IntermissionEndServerWorldTimeSeconds = 0;
    Match.RoundSequence = ++LocalRoundSequence;
    State->SetLocalMultiplayerMatchState(Match);
    State->SetRetailServerLoadingNewLevel(true);
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    { if (auto* PC = Cast<ARedFactionBrowserPlayerController>(It->Get())) { PC->RetireLocalMultiplayerRoundBodies(); } }
    for (ARedFactionMultiplayerBotController* Bot : LocalMultiplayerBots)
    { if (IsValid(Bot)) { Bot->RetireLocalMultiplayerRoundBodies(); } }
    FString Error;
    // RF 0x48FEF0 wraps a one-entry rotation; panel 5 rebuilds that RFL.
    // Reuse the streamed-level replacement protocol, preserving connections
    // and player identity while invalidating old actor/generation requests.
    if (!LocalMultiplayerLevel->ImportNow(Error) || !Session->IsHostInstallSourceCurrent())
    { Session->ReportFailure(Error.IsEmpty() ? TEXT("The next LAN round could not reload the selected RFL.") : Error); return false; }
    ResetLocalMatchPresentation();
    if (!ResetCaptureTheFlag(Error)) { Session->ReportFailure(Error); return false; }
    ScoredPlayerLives.Reset();
    BodyCreditHistory.Reset();
    BodyCreditSessionRevision = 0;
    LocalRoundStartSeconds = -1;
    LocalLoadingDeadlineSeconds = GetWorld()->GetTimeSeconds() + 90.0;
    for (ARedFactionMultiplayerBotController* Bot : LocalMultiplayerBots) { if (IsValid(Bot)) { Bot->SetActorTickEnabled(true); } }
    UE_LOG(LogRedFactionLocalGameMode,Log,TEXT("RF_LAN_ROUND_LOADING round=%d revision=%lld generation=%lld"),
        LocalRoundSequence,State->GetSessionSnapshot().SessionRevision,LocalMultiplayerLevel->GetImportedLevelGeneration());
    return true;
}

bool ARedFactionBrowserGameMode::RestartDeveloperMatch(
    ARedFactionBrowserPlayerController* Requester, const ERedFactionMultiplayerHUDMode Mode, FString& OutError,
    const FString& NewLevel)
{
    auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    auto* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    if (!HasAuthority() || !IsValid(Requester) || !Requester->IsLocalPlayerController() ||
        Requester->GetWorld() != GetWorld() || !bLocalMultiplayerMatch || !bLocalMultiplayerLevelImported ||
        !State || State->GetLocalMultiplayerMatchState().Phase == ERedFactionLocalMultiplayerMatchPhase::Loading ||
        LocalRoundSequence == MAX_int32 || !Session ||
        (Mode == ERedFactionMultiplayerHUDMode::CaptureTheFlag && NewLevel.IsEmpty() &&
            !ARedFactionCaptureTheFlagMatch::IsSupportedLevel(LocalMultiplayerLevel, OutError)) ||
        !Session->SetHostMatchMode(Mode, OutError))
    {
        if (OutError.IsEmpty()) OutError = TEXT("Only the ready local host can change modes or restart the match.");
        return false;
    }
    if (!NewLevel.IsEmpty())
    {
        if (!Session->SetHostLevel(NewLevel, OutError)) return false;
        LocalMultiplayerLevel->VirtualLevelFileName = Session->GetHostOptions().LogicalLevelFileName;
    }
    if (!ReloadLocalMatch())
    {
        OutError = Session->GetLastError();
        if (OutError.IsEmpty()) OutError = TEXT("The selected level could not be restarted.");
        return false;
    }
    OutError.Reset();
    return true;
}

void ARedFactionBrowserGameMode::AssignLocalMultiplayerTeam(ARedFactionMultiplayerPlayerState* Player)
{
    auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    const auto* Session = GetGameInstance() ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
    if (!bLocalMultiplayerMatch || !IsValid(Player) || !State || !Session) return;
    if (Session->GetHostOptions().MatchMode != ERedFactionMultiplayerHUDMode::TeamDeathmatch &&
        Session->GetHostOptions().MatchMode != ERedFactionMultiplayerHUDMode::CaptureTheFlag)
    {
        Player->SetRedFactionTeam(INDEX_NONE);
        if (auto* PC = Cast<ARedFactionBrowserPlayerController>(Player->GetOwner()))
            PC->PlayerRespawnTeam = INDEX_NONE;
        return;
    }
    int32 Counts[2] = {0,0};
    for (APlayerState* Other : State->PlayerArray)
    {
        const auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Other);
        if (RF && RF != Player && RF->GetRedFactionTeam() >= 0 && RF->GetRedFactionTeam() <= 1)
            ++Counts[RF->GetRedFactionTeam()];
    }
    Player->SetRedFactionTeam(Counts[0] <= Counts[1] ? 0 : 1);
    if (auto* PC = Cast<ARedFactionBrowserPlayerController>(Player->GetOwner()))
        PC->PlayerRespawnTeam = Player->GetRedFactionTeam();
}

void ARedFactionBrowserGameMode::ResetLocalMatchPresentation()
{
    auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    const auto* Session = GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>();
    if (!State || !Session) return;
    State->SetRetailHUDMode(Session->GetHostOptions().MatchMode);
    State->SetRetailCompactScoreboardEnabled(false);
    State->ClearRetailMatchTimer();
    State->ClearRetailMissionCountdown();
    State->ClearRetailHUDNotifications();
    State->SetRetailTeamScores(0,0);
    for (APlayerState* Player : State->PlayerArray)
    {
        if (auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Player))
        {
            RF->SetRedFactionScore(0);
            RF->SetRetailCaptureCount(0);
            RF->SetRetailPowerupFlags(ERedFactionMultiplayerPowerupFlags::None);
            RF->SetRedFactionTeam(INDEX_NONE);
        }
    }
    for (APlayerState* Player : State->PlayerArray)
        if (auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Player)) AssignLocalMultiplayerTeam(RF);
}

bool ARedFactionBrowserGameMode::ResetCaptureTheFlag(FString& OutError)
{
    if (IsValid(CaptureTheFlag)) { CaptureTheFlag->Destroy(); }
    CaptureTheFlag = nullptr;
    const auto* Session = GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>();
    if (!Session || Session->GetHostOptions().MatchMode != ERedFactionMultiplayerHUDMode::CaptureTheFlag) { return true; }
    CaptureTheFlag = GetWorld()->SpawnActor<ARedFactionCaptureTheFlagMatch>();
    return CaptureTheFlag && CaptureTheFlag->Begin(LocalMultiplayerLevel, OutError);
}

void ARedFactionBrowserGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    BodyCreditHistory.Reset();
    BodyCreditSessionRevision = 0;
    for (ARedFactionMultiplayerBotController* Bot : LocalMultiplayerBots)
    {
        if (IsValid(Bot)) { Bot->Destroy(); }
    }
    LocalMultiplayerBots.Reset();
    Super::EndPlay(EndPlayReason);
}

void ARedFactionBrowserGameMode::RejectLocalMultiplayerPlayer(
    ARedFactionBrowserPlayerController* Controller, const FString& Error)
{
    if (!IsValid(Controller)) { return; }
    UE_LOG(LogRedFactionLocalGameMode,Warning,TEXT("RF_LAN_PLAYER_REJECTED player=%s reason=%s"),
        *GetNameSafe(Controller),*Error);
    if (GameSession && GameSession->KickPlayer(Controller,FText::FromString(Error))) { return; }
    if (Controller->IsLocalController())
    {
        if (URedFactionLocalMultiplayerSubsystem* Session = GetGameInstance()
                ? GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr)
        {
            Session->ReportFailure(Error);
        }
    }
    else
    {
        Controller->ClientReturnToMainMenuWithTextReason(FText::FromString(Error));
        Controller->Destroy();
    }
}

void ARedFactionBrowserGameMode::RetainLocalMultiplayerBodyCredit(
    ARedFactionBrowserCharacter* Body)
{
    const auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    auto* Player = IsValid(Body) ? Body->GetPlayerState<ARedFactionMultiplayerPlayerState>() : nullptr;
    if (!HasAuthority() || !bLocalMultiplayerMatch || !State || !State->IsLocalMultiplayerSession() ||
        !IsValid(Player) || Body->GetWorld() != GetWorld() || !Body->IsCombatDead() ||
        Player->GetWorld() != GetWorld() || Player->GetPawn() != Body ||
        !State->PlayerArray.Contains(Player) || !Player->IsReadyForSession(State->GetSessionSnapshot()))
    {
        return;
    }
    // RF 0x420140 -> 0x4E1D70 records only the still-current player body
    // when death finalizes. An early replacement must not enroll the old body.
    const int64 Revision = State->GetSessionSnapshot().SessionRevision;
    if (BodyCreditSessionRevision != Revision)
    {
        BodyCreditHistory.Reset();
        BodyCreditSessionRevision = Revision;
    }
    BodyCreditHistory.Remember(Body, Player);
}

ARedFactionMultiplayerPlayerState* ARedFactionBrowserGameMode::ResolveLocalMultiplayerKiller(
    const TWeakObjectPtr<AActor>& SourceBodyIdentity) const
{
    const auto* State = GetGameState<ARedFactionMultiplayerGameState>();
    if (!State || SourceBodyIdentity.IsExplicitlyNull()) { return nullptr; }
    ARedFactionMultiplayerPlayerState* Player = nullptr;
    auto* Body = Cast<ARedFactionBrowserCharacter>(SourceBodyIdentity.Get());
    if (IsValid(Body) && Body->GetWorld() == GetWorld() && !Body->IsDeathPresentationFinalized())
    {
        Player = Body->GetPlayerState<ARedFactionMultiplayerPlayerState>();
        // RF 0x4DD720 matches the CURRENT body handle, not a retained
        // PlayerState association on an unpossessed actor.
        if (!IsValid(Player) || Player->GetPawn() != Body) { Player = nullptr; }
    }
    if (!Player && BodyCreditSessionRevision == State->GetSessionSnapshot().SessionRevision)
    {
        Player = BodyCreditHistory.Resolve(SourceBodyIdentity);
    }
    // A historical body may identify only a participant still in this world
    // and roster. A disconnected/reused player record cannot receive credit.
    return IsValid(Player) && Player->GetWorld() == GetWorld() &&
        State->PlayerArray.Contains(Player) && !Player->GetSessionPlayerIdentity().IsEmpty()
        ? Player : nullptr;
}

void ARedFactionBrowserGameMode::RecordLocalMultiplayerDeath(
    ARedFactionBrowserCharacter* Victim, AActor* Killer,
    const TWeakObjectPtr<AActor>& SourceBodyIdentity)
{
    ARedFactionMultiplayerGameState* State = GetGameState<ARedFactionMultiplayerGameState>();
    ARedFactionMultiplayerPlayerState* VictimPlayer = IsValid(Victim)
        ? Victim->GetPlayerState<ARedFactionMultiplayerPlayerState>() : nullptr;
    if (!HasAuthority() || !bLocalMultiplayerMatch || !State || !State->GetRetailHUDPresentation().IsActive() ||
        !State->IsLocalMultiplayerGameplayActive() || !IsValid(VictimPlayer) ||
        Victim->GetWorld() != GetWorld() || !Victim->IsCombatDead() ||
        VictimPlayer->GetPawn() != Victim || !State->PlayerArray.Contains(VictimPlayer) ||
        VictimPlayer->GetSessionPlayerIdentity().IsEmpty() ||
        !VictimPlayer->IsReadyForSession(State->GetSessionSnapshot()))
    {
        return;
    }
    const int32 Life = VictimPlayer->GetLifeSequence();
    if (const int32* Recorded = ScoredPlayerLives.Find(Victim); Recorded && *Recorded == Life)
    {
        return;
    }
    ScoredPlayerLives.Add(Victim,Life);
    ARedFactionMultiplayerPlayerState* KillerPlayer = ResolveLocalMultiplayerKiller(
        SourceBodyIdentity.IsExplicitlyNull() ? TWeakObjectPtr<AActor>(Killer) : SourceBodyIdentity);
    // RF death admission 0x429820: self -1 at 0x42A760, distinct killer +1
    // at 0x42AC36; unattributed environment deaths leave frag scores unchanged.
    const bool bTeamMode = State->GetRetailHUDPresentation().IsTeamMode();
    // Developer Team DM policy: friendly kills and suicides cost the killer's
    // team one frag. This adapter does not claim newly decoded retail parity.
    const bool bFriendlyKill = bTeamMode && KillerPlayer && KillerPlayer != VictimPlayer &&
        KillerPlayer->GetRedFactionTeam() != INDEX_NONE &&
        KillerPlayer->GetRedFactionTeam() == VictimPlayer->GetRedFactionTeam();
    const int32 Delta = KillerPlayer ? ((KillerPlayer == VictimPlayer || bFriendlyKill) ? -1 : 1) : 0;
    if (KillerPlayer)
        KillerPlayer->SetRedFactionScore(AddRfMultiplayerFrag(KillerPlayer->GetRedFactionScore(),Delta));
    // Only captures count for a team in Capture the Flag.
    if (State->GetRetailHUDPresentation().Mode == ERedFactionMultiplayerHUDMode::TeamDeathmatch && KillerPlayer && (KillerPlayer->GetRedFactionTeam() == 0 || KillerPlayer->GetRedFactionTeam() == 1))
    {
        const auto& HUD = State->GetRetailHUDPresentation();
        State->SetRetailTeamScores(
            KillerPlayer->GetRedFactionTeam() == 0 ? AddRfMultiplayerFrag(HUD.RedTeamScore,Delta) : HUD.RedTeamScore,
            KillerPlayer->GetRedFactionTeam() == 1 ? AddRfMultiplayerFrag(HUD.BlueTeamScore,Delta) : HUD.BlueTeamScore);
    }
    // RF 0x429820 captures a death announcement after resolving player records.
    // Riot wording checks the killer's current equipment (not impact weapon);
    // 0x49BBF0 checks the victim's selected pc_multi $EntityAnimType.
    const ARedFactionBrowserCharacter* CurrentKillerBody = KillerPlayer
        ? Cast<ARedFactionBrowserCharacter>(KillerPlayer->GetPawn()) : nullptr;
    State->AddLocalMultiplayerDeathNotification(VictimPlayer,KillerPlayer,
        IsValid(CurrentKillerBody) && CurrentKillerBody->EquippedWeaponName.Equals(TEXT("Riot Stick"),ESearchCase::IgnoreCase),
        Victim->CharacterMetadata.AnimEntityType.Equals(TEXT("multi_female"),ESearchCase::IgnoreCase));
    UE_LOG(LogRedFactionLocalGameMode,Log,
        TEXT("RF_LAN_DEATH victim=%s killer=%s victim_score=%d killer_score=%d life=%d"),
        *VictimPlayer->GetPlayerName(),KillerPlayer ? *KillerPlayer->GetPlayerName() : TEXT("environment"),
        VictimPlayer->GetRedFactionScore(),KillerPlayer ? KillerPlayer->GetRedFactionScore() : 0,Life);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerFragBoundaryTest,
    "UnrealRed.Network.LocalMultiplayer.FragWordBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionLocalMultiplayerFragBoundaryTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("A distinct killer earns one frag"),AddRfMultiplayerFrag(7,1),8);
    TestEqual(TEXT("Suicide loses one frag"),AddRfMultiplayerFrag(0,-1),-1);
    TestEqual(TEXT("Native positive word boundary wraps"),AddRfMultiplayerFrag(32767,1),-32768);
    TestEqual(TEXT("Native negative word boundary wraps"),AddRfMultiplayerFrag(-32768,-1),32767);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLocalMultiplayerMatchRulesTest,
    "UnrealRed.Network.LocalMultiplayer.MatchRules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionLocalMultiplayerMatchRulesTest::RunTest(const FString& Parameters)
{
    const int32 Below[] = {0,29,-1};
    const int32 At[] = {30};
    const int32 Wrapped[] = {65535,32768};
    TestTrue(TEXT("Native defaults are menu-supported 30 frags and 30 minutes"),
        URedFactionLocalMultiplayerSubsystem::IsSupportedMatchLimits(30,30));
    TestTrue(TEXT("Native minimum choices support a real one-frag round"),
        URedFactionLocalMultiplayerSubsystem::IsSupportedMatchLimits(1,5));
    TestFalse(TEXT("Unproven unlimited zero values are not advertised as native options"),
        URedFactionLocalMultiplayerSubsystem::IsSupportedMatchLimits(0,0));
    TestFalse(TEXT("Arbitrary minute values do not enter the native menu-choice contract"),
        URedFactionLocalMultiplayerSubsystem::IsSupportedMatchLimits(30,1));
    TestEqual(TEXT("An ordinary round stays active below both limits"),
        ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(30,1800,1799.99,Below),ERedFactionLocalMultiplayerMatchEndReason::None);
    TestEqual(TEXT("Native score equality ends Deathmatch"),
        ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(30,1800,10,At),ERedFactionLocalMultiplayerMatchEndReason::FragLimit);
    TestEqual(TEXT("Elapsed time equality ends the timed round"),
        ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(30,1800,1800,Below),ERedFactionLocalMultiplayerMatchEndReason::TimeLimit);
    TestEqual(TEXT("The positive time-limit check does not end a round prematurely"),
        ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(30,300,299.999,Below),ERedFactionLocalMultiplayerMatchEndReason::None);
    TestEqual(TEXT("A native five-minute clock expires at 300 seconds"),
        ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(30,300,300,Below),ERedFactionLocalMultiplayerMatchEndReason::TimeLimit);
    TestEqual(TEXT("Signed word frags cannot turn wrapped negative scores into winners"),
        ARedFactionBrowserGameMode::EvaluateLocalMatchEnd(30,1800,10,Wrapped),ERedFactionLocalMultiplayerMatchEndReason::None);
    return !HasAnyErrors();
}

#endif
