#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "RedFactionMultiplayerBodyCredit.h"
#include "RedFactionBrowserGameMode.generated.h"

class ARedFactionBrowserCharacter;
class ARedFactionBrowserPlayerController;
class ARedFactionCaptureTheFlagMatch;
class ARedFactionImportedLevelActor;
class ARedFactionMultiplayerBotController;
class ARedFactionMultiplayerPlayerState;
enum class ERedFactionLocalMultiplayerMatchEndReason : uint8;
enum class ERedFactionMultiplayerHUDMode : uint8;

UCLASS()
class UNREALRED_API ARedFactionBrowserGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    ARedFactionBrowserGameMode();

    virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
    virtual void StartPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(EEndPlayReason::Type EndPlayReason) override;
    virtual void PreLogin(const FString& Options, const FString& Address,
        const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
    virtual void PostLogin(APlayerController* NewPlayer) override;
    virtual FString InitNewPlayer(APlayerController* NewPlayerController,
        const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal) override;
    virtual void Logout(AController* Exiting) override;
    virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;

    bool IsLocalMultiplayerMatch() const { return bLocalMultiplayerMatch; }
    bool RestartDeveloperMatch(ARedFactionBrowserPlayerController* Requester,
        ERedFactionMultiplayerHUDMode Mode, FString& OutError, const FString& NewLevel = FString());
    void AssignLocalMultiplayerTeam(ARedFactionMultiplayerPlayerState* Player);
    static ERedFactionLocalMultiplayerMatchEndReason EvaluateLocalMatchEnd(
        int32 FragLimit, float TimeLimitSeconds, double ElapsedSeconds, TConstArrayView<int32> Scores);
    void RecordLocalMultiplayerDeath(ARedFactionBrowserCharacter* Victim, AActor* Killer,
        const TWeakObjectPtr<AActor>& SourceBodyIdentity = TWeakObjectPtr<AActor>());
    void RetainLocalMultiplayerBodyCredit(ARedFactionBrowserCharacter* Body);

private:
    ARedFactionMultiplayerPlayerState* ResolveLocalMultiplayerKiller(
        const TWeakObjectPtr<AActor>& SourceBodyIdentity) const;
    FRedFactionMultiplayerBodyCreditHistory BodyCreditHistory;
    int64 BodyCreditSessionRevision = 0;
    void SetLocalMatchSuppressed(bool bSuppressed);
    void BeginLocalMatchIntermission(ERedFactionLocalMultiplayerMatchEndReason Reason);
    bool ReloadLocalMatch();
    void ResetLocalMatchPresentation();
    // Places the flags in a Capture the Flag match, removes them in others.
    bool ResetCaptureTheFlag(FString& OutError);
    int32 LocalFragLimit = 30;
    int32 LocalCaptureLimit = 5;
    int32 LocalTimeLimitMinutes = 30;
    int32 LocalRoundSequence = 1;
    double LocalRoundStartSeconds = -1;
    double LocalLoadingDeadlineSeconds = 0;
    void RejectLocalMultiplayerPlayer(ARedFactionBrowserPlayerController* Controller, const FString& Error);

    bool bLocalMultiplayerMatch = false;
    bool bLocalMultiplayerLevelImported = false;
    int32 LocalMaximumPlayers = 8;
    int32 LocalBotCount = 0;
    bool bLocalBotsCreated = false;

    UPROPERTY(Transient)
    TObjectPtr<ARedFactionImportedLevelActor> LocalMultiplayerLevel;

    UPROPERTY(Transient)
    TObjectPtr<ARedFactionCaptureTheFlagMatch> CaptureTheFlag;

    UPROPERTY(Transient)
    TArray<TObjectPtr<ARedFactionMultiplayerBotController>> LocalMultiplayerBots;

    TMap<TWeakObjectPtr<ARedFactionBrowserPlayerController>, int64> InitializedPlayerRevisions;
    TMap<TWeakObjectPtr<ARedFactionBrowserPlayerController>, double> PlayerJoinTimes;
    TMap<TWeakObjectPtr<ARedFactionBrowserPlayerController>, double> PlayerNextSpawnAttempt;
    TMap<TWeakObjectPtr<ARedFactionBrowserPlayerController>, int32> PlayerSpawnAttempts;
    TMap<TWeakObjectPtr<ARedFactionBrowserCharacter>, int32> ScoredPlayerLives;
};
