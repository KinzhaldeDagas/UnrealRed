#include "RedFactionLocalMultiplayerProbe.h"

#if !UE_BUILD_SHIPPING
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionBrowserCharacter.h"
#include "Components/BoxComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionLocalMultiplayerSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionMultiplayerBotController.h"
#include "RedFactionNativeDirectedRoute.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

class FRedFactionOriginalMPProbeAccess
{
public:
    static bool HasTarget(const ARedFactionBrowserCharacter* Body, const APawn* Target)
    { return Body->PreviewEnemyCombatTargetPawn.Get() == Target && Body->bPreviewEnemyCombatHasLineOfSight; }
    static float Health(const ARedFactionBrowserCharacter* Body) { return Body->CurrentLife; }
    static FString Diagnostic(const ARedFactionBrowserCharacter* Body)
    { return FString::Printf(TEXT("pipeline=%d target=%d los=%d ready=%d weapon=%s dead=%d"),
        int32(Body->GetAIPipeline()),Body->bPreviewEnemyHasCombatTarget,Body->bPreviewEnemyCombatHasLineOfSight,
        Body->bPreviewEnemyWeaponReady,*Body->EquippedWeaponName,Body->IsCombatDead()); }
};

namespace
{
    FTSTicker::FDelegateHandle DevModeProbeTicker;
    int32 Step = 0, ExpectedRound = 0;
    TWeakObjectPtr<ARedFactionBrowserCharacter> OriginalBot;
    FVector InitialBotLocation;
    float InitialPlayerHealth = 0;
    bool SawTarget = false, SawMove = false, SawDamage = false;
    double Deadline = 0;
    TWeakObjectPtr<APawn> PreviousBody;
    int64 PreviousRevision = 0;
    TArray<FString> Identities;

    bool Finish(const bool Success, const FString& Detail)
    {
        UE_LOG(LogTemp, Display, TEXT("RF_DEV_MODE_PROBE_%s step=%d detail=%s"),
            Success ? TEXT("PASS") : TEXT("FAIL"), Step, *Detail);
        FPlatformMisc::RequestExitWithStatus(false, Success ? 0 : 1);
        return false;
    }
    void Advance()
    {
        UE_LOG(LogTemp, Display, TEXT("RF_DEV_MODE_PROBE_STEP_PASS step=%d"), Step);
        ++Step;
        Deadline = FPlatformTime::Seconds() + 150.0;
    }
    bool TickDevModeProbe(float)
    {
        if (FPlatformTime::Seconds() > Deadline) return Finish(false, TEXT("Timed out waiting for production round readiness"));
        UWorld* World = nullptr;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.WorldType == EWorldType::Game && Context.World()) { World = Context.World(); break; }
        auto* PC = World ? Cast<ARedFactionBrowserPlayerController>(World->GetFirstPlayerController()) : nullptr;
        auto* State = World ? World->GetGameState<ARedFactionMultiplayerGameState>() : nullptr;
        auto* Session = World && World->GetGameInstance()
            ? World->GetGameInstance()->GetSubsystem<URedFactionLocalMultiplayerSubsystem>() : nullptr;
        if (!PC || !State || !Session || !PC->HasActorBegunPlay()) return true;
        FString Error;
        if (Step == 0)
        {
            bool Admit = false;
            if (!FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(FVector3f(0,0,0),FVector3f(0,0,0),FVector3f(5,0,0),4,Admit) || !Admit ||
                !FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(FVector3f(0,0,0),FVector3f(-5,0,0),FVector3f(5,0,0),4,Admit) || Admit ||
                !FRedFactionNativeDirectedRoute::EvaluateAvoidSegment(FVector3f(0,2,0),FVector3f(-5,0,0),FVector3f(5,0,0),4,Admit) || !Admit)
                return Finish(false, TEXT("Native avoid segment endpoint escape/crossing/equality contract failed"));

            if (!PC->LoadLevelPreview(TEXT("dm01.rfl"), Error)) return Finish(false, Error);
            PreviousBody = PC->GetPawn();
            PreviousRevision = State->GetSessionSnapshot().SessionRevision;
            Advance(); return true;
        }
        if (Step == 1)
        {
            if (!PC->CanChangeDevGameMode()) return true;
            if (!PC->RestartDevGame(Error)) return Finish(false, Error);
            if (PC->GetPawn() == PreviousBody.Get() || State->GetSessionSnapshot().SessionRevision <= PreviousRevision)
                return Finish(false, TEXT("Plain-level restart did not replace the level and player body"));
            Advance(); return true;
        }
        if (Step == 2)
        {
            if (!PC->CanChangeDevGameMode()) return true;
            if (!PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::Deathmatch, Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (!Session->GetLastError().IsEmpty()) return Finish(false, Session->GetLastError());
        if (Step == 5)
        {
            if (State->GetLocalMultiplayerMatchState().Phase != ERedFactionLocalMultiplayerMatchPhase::Intermission) return true;
            if (State->GetLocalMultiplayerMatchState().EndReason != ERedFactionLocalMultiplayerMatchEndReason::FragLimit)
                return Finish(false, TEXT("Team total did not trigger the frag-limit intermission"));
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->RestartDevGame(Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (!PC->CanChangeDevGameMode() || Session->IsBusy() ||
            State->GetLocalMultiplayerMatchState().Phase != ERedFactionLocalMultiplayerMatchPhase::Playing) return true;
        if (World->GetNetDriver() || World->GetNetMode() != NM_Standalone || !Session->GetHostOptions().bOfflinePractice)
            return Finish(false, TEXT("Offline mode opened a network driver"));
        if (Step == 12)
        {
            auto* PlayerBody = Cast<ARedFactionBrowserCharacter>(PC->GetPawn());
            if (!OriginalBot.IsValid() || !PlayerBody) return Finish(false, TEXT("Original combat lost a participant"));
            if (OriginalBot->GetAIPipeline() != ERedFactionAIPipeline::Original) return Finish(false, TEXT("Bot was forced back to Unreal AI"));
            SawTarget |= FRedFactionOriginalMPProbeAccess::HasTarget(OriginalBot.Get(), PlayerBody);
            const FVector Delta = OriginalBot->GetActorLocation() - InitialBotLocation;
            SawMove |= FMath::Abs(Delta.Y) > 30 || Delta.X < -30;
            SawDamage |= FRedFactionOriginalMPProbeAccess::Health(PlayerBody) < InitialPlayerHealth;
            if (SawTarget && SawMove && SawDamage) return Finish(true, TEXT("Original bot acquired player, strafed/retreated, and dealt real weapon damage; count transitions also passed"));
            if (FPlatformTime::Seconds() > Deadline - 120)
                return Finish(false, FString::Printf(TEXT("Original encounter target=%d move=%d damage=%d %s"),SawTarget,SawMove,SawDamage,
                    *FRedFactionOriginalMPProbeAccess::Diagnostic(OriginalBot.Get())));
            return true;
        }
        if (Step >= 9)
        {
            const int32 ExpectedBots = Step == 9 ? 40 : Step == 10 ? 0 : 3;
            int32 ActualBots = 0;
            for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It) ++ActualBots;
            if (ActualBots != ExpectedBots || State->PlayerArray.Num() != ExpectedBots + 1 ||
                State->GetLocalMultiplayerMatchState().RoundSequence != ExpectedRound)
                return Finish(false, TEXT("Bot count resize lost or duplicated participants"));
            if (Step == 11)
            {
                auto* PlayerBody = Cast<ARedFactionBrowserCharacter>(PC->GetPawn());
                if (!PlayerBody) return Finish(false, TEXT("No player for Original encounter"));
                auto* Floor = World->SpawnActor<AActor>();
                auto* Box = NewObject<UBoxComponent>(Floor);
                Floor->SetRootComponent(Box); Floor->AddInstanceComponent(Box);
                Box->SetBoxExtent(FVector(4000,4000,50));
                Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
                Box->SetCollisionResponseToAllChannels(ECR_Block); Box->RegisterComponent();
                Floor->SetActorLocation(FVector(100000,100000,6000));
                PlayerBody->SetActorLocation(FVector(100800,100000,6150),false,nullptr,ETeleportType::TeleportPhysics);
                PlayerBody->GetCharacterMovement()->StopMovementImmediately();
                InitialPlayerHealth = FRedFactionOriginalMPProbeAccess::Health(PlayerBody);
                for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It)
                {
                    auto* Body = Cast<ARedFactionBrowserCharacter>(It->GetPawn());
                    if (!OriginalBot.IsValid())
                    {
                        OriginalBot = Body;
                        Body->SetActorLocation(FVector(100000,100000,6150),false,nullptr,ETeleportType::TeleportPhysics);
                        Body->SetActorRotation(FRotator::ZeroRotator); Body->GetCharacterMovement()->StopMovementImmediately();
                        Body->SetAIPipeline(ERedFactionAIPipeline::Original);
                        InitialBotLocation = Body->GetActorLocation();
                    }
                    else if (Body) Body->SetPreviewWorldPaused(true);
                }
                auto* Level = State->GetSessionSnapshot().ImportedLevelActor.Get();
                auto* Blocker = World->SpawnActor<AActor>();
                auto* Shape = NewObject<UBoxComponent>(Blocker);
                Blocker->SetRootComponent(Shape); Blocker->AddInstanceComponent(Shape);
                Shape->SetBoxExtent(FVector(50,200,200));
                Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
                Shape->SetCollisionResponseToAllChannels(ECR_Block); Shape->RegisterComponent();
                Blocker->SetActorLocation(FVector(100400,100000,6150));
                int32 A = INDEX_NONE, B = INDEX_NONE; bool Obstructed = true;
                FHitResult Hit;
                const FVector From(100000,100000,6150), To(100800,100000,6150);
                const bool UnrealBlocked = World->LineTraceSingleByChannel(Hit,From,To,ECC_Visibility);
                if (!UnrealBlocked || !Level || !Level->QueryImportedOriginalAIAcquisitionGeometry(From,To,A,B,Obstructed,Error) ||
                    Obstructed || A != INDEX_NONE || B != INDEX_NONE)
                    return Finish(false, TEXT("Native room/sight query substituted UE occluders or nearest-room ownership: ") + Error);
                Blocker->Destroy();
                Advance(); return true;
            }
            ExpectedRound++;
            PC->RFBotCount(Step == 9 ? 0 : 3);
            Advance(); return true;
        }
        int32 Bots = 0, Red = 0, Blue = 0;
        TArray<FString> CurrentIdentities;
        for (APlayerState* Player : State->PlayerArray)
        {
            const auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Player);
            if (!RF || !RF->IsReadyForSession(State->GetSessionSnapshot())) return true;
            if (RF->IsABot()) ++Bots;
            if (RF->GetRedFactionTeam() == 0) ++Red;
            if (RF->GetRedFactionTeam() == 1) ++Blue;
            CurrentIdentities.Add(RF->GetSessionPlayerIdentity());
            if (Step >= 4 && RF->GetRedFactionScore() != 0) return Finish(false, TEXT("Round restart retained a score"));
        }
        if (Bots != 3 || State->PlayerArray.Num() != 4) return Finish(false, TEXT("Round restart duplicated or lost participants"));
        int32 BotControllers = 0;
        for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It) ++BotControllers;
        if (BotControllers != 3) return Finish(false, TEXT("Round restart duplicated bot controllers"));
        CurrentIdentities.Sort();
        if (Step == 3) Identities = CurrentIdentities;
        else if (Identities != CurrentIdentities) return Finish(false, TEXT("Mode switch replaced persistent player identities"));
        if (Step >= 4 && State->GetLocalMultiplayerMatchState().RoundSequence != ExpectedRound)
            return Finish(false, TEXT("Restart advanced the round more than once"));
        if (Step == 3)
        {
            if (PC->GetDevGameMode() != ERedFactionMultiplayerHUDMode::Deathmatch || !State->GetRetailHUDPresentation().bMatchTimerActive)
                return Finish(false, TEXT("Deathmatch rules did not start"));
            const int64 Revision = State->GetSessionSnapshot().SessionRevision;
            if (PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::CaptureTheFlag, Error) || Error.IsEmpty() ||
                State->GetSessionSnapshot().SessionRevision != Revision)
                return Finish(false, TEXT("Unsupported CTF mutated the current match"));
            auto* Remote = World->SpawnActor<ARedFactionBrowserPlayerController>();
            const bool Denied = Remote && !Remote->SetDevGameMode(ERedFactionMultiplayerHUDMode::Disabled, Error);
            if (Remote) Remote->Destroy();
            if (!Denied || State->GetSessionSnapshot().SessionRevision != Revision)
                return Finish(false, TEXT("A non-local controller changed the host's rules"));
            PC->GetPlayerState<ARedFactionMultiplayerPlayerState>()->SetRedFactionScore(7);
            PreviousBody = PC->GetPawn();
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::TeamDeathmatch, Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (Step == 4 || Step == 6)
        {
            if (PC->GetDevGameMode() != ERedFactionMultiplayerHUDMode::TeamDeathmatch || Red != 2 || Blue != 2 ||
                State->GetRetailHUDPresentation().RedTeamScore != 0 || State->GetRetailHUDPresentation().BlueTeamScore != 0)
                return Finish(false, TEXT("Team mode did not reset scores or balance teams"));
            for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It)
            {
                const auto* BotPlayer = It->GetPlayerState<ARedFactionMultiplayerPlayerState>();
                for (APlayerState* Other : State->PlayerArray)
                {
                    const auto* RF = Cast<ARedFactionMultiplayerPlayerState>(Other);
                    if (RF == BotPlayer) continue;
                    if (RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(It->GetPawn(), RF->GetPawn()) !=
                        (BotPlayer->GetRedFactionTeam() != RF->GetRedFactionTeam()))
                        return Finish(false, TEXT("Team bot targeting did not distinguish allies and opponents"));
                }
            }
            if (Step == 4)
            {
                if (PC->GetPawn() == PreviousBody.Get()) return Finish(false, TEXT("Mode switch reused the old player body"));
                // Exercise the actual authority limit path with a team total;
                // individual scores remain below the match limit.
                State->SetRetailTeamScores(State->GetLocalMultiplayerMatchState().FragLimit, 0);
                Advance(); return true;
            }
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->SetDevGameMode(ERedFactionMultiplayerHUDMode::Disabled, Error)) return Finish(false, Error);
            Advance(); return true;
        }
        if (Step == 7 || Step == 8)
        {
            if (PC->GetDevGameMode() != ERedFactionMultiplayerHUDMode::Disabled || Red || Blue ||
                State->GetRetailHUDPresentation().bMatchTimerActive)
                return Finish(false, TEXT("Off retained team rules or the match timer"));
            for (TActorIterator<ARedFactionMultiplayerBotController> It(World); It; ++It)
                if (!RedFactionLocalMultiplayerAI::IsDeathmatchOpponent(It->GetPawn(), PC->GetPawn()))
                    return Finish(false, TEXT("Unscored Free Play stopped bot opponent admission"));
            if (Step == 8)
            {
                ExpectedRound++;
                PC->RFBotCount(40);
                Advance(); return true;
            }
            ExpectedRound = State->GetLocalMultiplayerMatchState().RoundSequence + 1;
            if (!PC->RestartDevGame(Error)) return Finish(false, Error);
            Advance(); return true;
        }
        return Finish(false, TEXT("Unexpected probe stage"));
    }
}

void StartRedFactionDevGameModeProbe()
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("RFDevGameModeProbe"))) return;
    Deadline = FPlatformTime::Seconds() + 150.0;
    DevModeProbeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickDevModeProbe));
}
void StopRedFactionDevGameModeProbe()
{
    FTSTicker::GetCoreTicker().RemoveTicker(DevModeProbeTicker);
    DevModeProbeTicker.Reset();
}
#else
void StartRedFactionDevGameModeProbe() {}
void StopRedFactionDevGameModeProbe() {}
#endif
