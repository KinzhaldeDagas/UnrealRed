#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionMultiplayerState.generated.h"

class ARedFactionImportedLevelActor;
struct FRedFactionImportedLevelDescriptor;

USTRUCT(BlueprintType)
struct FRedFactionMultiplayerLevelIdentity
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    FString LogicalLevelFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    int64 Generation = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    int64 ContentByteCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    int64 ContentHash = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    bool bMultiplayerLevel = false;

    bool IsValid() const;
    bool IsExactMatch(const FRedFactionMultiplayerLevelIdentity& Other) const;

    static FString NormalizeLogicalLevelFileName(const FString& LogicalLevelFileName);
};

// The actor pointer and its immutable content identity travel in one replicated
// property so clients never bind a generation to another level actor.
USTRUCT(BlueprintType)
struct FRedFactionMultiplayerSessionSnapshot
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    TObjectPtr<ARedFactionImportedLevelActor> ImportedLevelActor;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    FRedFactionMultiplayerLevelIdentity LevelIdentity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    int64 SessionRevision = 0;

    bool IsValid() const;
    bool MatchesRequest(
        const ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedSessionRevision,
        int64 RequestedLevelGeneration,
        int64 RequestedContentByteCount,
        int64 RequestedContentHash) const;
};

USTRUCT(BlueprintType)
struct FRedFactionPlayerLevelReadiness
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    FRedFactionMultiplayerLevelIdentity LevelIdentity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    int64 SessionRevision = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    double AcknowledgedServerWorldTimeSeconds = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer")
    bool bReady = false;

    bool IsReadyFor(const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot) const;
};

UENUM(BlueprintType)
enum class ERedFactionMultiplayerHUDMode : uint8
{
    Disabled,
    Deathmatch,
    CaptureTheFlag,
    TeamDeathmatch,
};

UENUM(BlueprintType)
enum class ERedFactionCTFFlagState : uint8
{
    AtBase,
    Missing,
    Carried,
};

UENUM(BlueprintType, meta=(Bitflags))
enum class ERedFactionMultiplayerPowerupFlags : uint8
{
    None = 0,
    DamageAmplifier = 1 << 0,
    Invulnerability = 1 << 1,
    NanoTech = 1 << 2,
};
ENUM_CLASS_FLAGS(ERedFactionMultiplayerPowerupFlags)

UENUM(BlueprintType)
enum class ERedFactionMultiplayerHUDNotificationStyle : uint8
{
    RedPlayer = 0,
    BluePlayer = 1,
    Red = 2,
    Blue = 3,
    White = 4,
    Default = 5,
};

UENUM()
enum class ERedFactionMultiplayerHUDDeathKind : uint8
{
    None,
    Killed,
    Suicide,
    Mysterious,
};

USTRUCT(BlueprintType)
struct FRedFactionMultiplayerHUDNotificationRow
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    FString PrefixText;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    FString SuffixText;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    ERedFactionMultiplayerHUDNotificationStyle Style =
        ERedFactionMultiplayerHUDNotificationStyle::Default;

    // The server captures the event once. Each HUD resolves the native local
    // victim/killer wording using persistent session identities, never names.
    UPROPERTY() ERedFactionMultiplayerHUDDeathKind DeathKind = ERedFactionMultiplayerHUDDeathKind::None;
    UPROPERTY() FString VictimIdentity;
    UPROPERTY() FString KillerIdentity;
    UPROPERTY() FString VictimName;
    UPROPERTY() FString KillerName;
    UPROPERTY() bool bRiotStick = false;
    UPROPERTY() bool bVictimFemale = false;
    UPROPERTY() int64 SessionRevision = 0;
    UPROPERTY() int64 LevelGeneration = 0;
    // The player who did it reads this instead.
    UPROPERTY() FString ActorIdentity;
    UPROPERTY() FString ActorText;

    FRedFactionMultiplayerHUDNotificationRow ResolveForViewer(const FString& ViewerIdentity) const;
};

UENUM(BlueprintType)
enum class ERedFactionLocalMultiplayerMatchPhase : uint8
{
    Loading,
    Playing,
    Intermission,
};

UENUM(BlueprintType)
enum class ERedFactionLocalMultiplayerMatchEndReason : uint8
{
    None,
    FragLimit,
    TimeLimit,
};

USTRUCT(BlueprintType)
struct FRedFactionLocalMultiplayerMatchState
{
    GENERATED_BODY()
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) ERedFactionLocalMultiplayerMatchPhase Phase = ERedFactionLocalMultiplayerMatchPhase::Loading;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) ERedFactionLocalMultiplayerMatchEndReason EndReason = ERedFactionLocalMultiplayerMatchEndReason::None;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) int32 RoundSequence = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) int32 FragLimit = 30;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) int32 TimeLimitMinutes = 30;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) int64 SessionRevision = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) int64 LevelGeneration = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) double IntermissionEndServerWorldTimeSeconds = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMultiplayerHUDPresentation
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    ERedFactionMultiplayerHUDMode Mode = ERedFactionMultiplayerHUDMode::Disabled;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    bool bMatchTimerActive = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    double MatchEndServerWorldTimeSeconds = 0.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 RedTeamScore = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 BlueTeamScore = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    ERedFactionCTFFlagState RedFlagState = ERedFactionCTFFlagState::AtBase;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    ERedFactionCTFFlagState BlueFlagState = ERedFactionCTFFlagState::AtBase;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    FString RedFlagCarrierName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    FString BlueFlagCarrierName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    bool bServerLoadingNewLevel = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    bool bCompactScoreboardEnabled = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    TArray<FRedFactionMultiplayerHUDNotificationRow> NotificationRows;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    double NotificationHoldEndServerWorldTimeSeconds = 0.0;

    bool IsActive() const;
    bool IsTeamMode() const;
    int32 ResolveRemainingSeconds(double ServerWorldTimeSeconds) const;
    float ResolveNotificationAlpha(double ServerWorldTimeSeconds) const;
    FString ResolveFlagStatus(bool bRedFlag) const;
    static FString FormatTimeLeft(int32 RemainingSeconds);
};

USTRUCT(BlueprintType)
struct FRedFactionMissionCountdownPresentation
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|HUD")
    double EndServerWorldTimeSeconds = 0.0;

    float ResolveRemainingSeconds(double ServerWorldTimeSeconds) const;
};

USTRUCT(BlueprintType)
struct FRedFactionMultiplayerHUDPlayerRow
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    FString PlayerName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 Team = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 Score = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 Captures = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 PingMilliseconds = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionMultiplayerHUDSnapshot
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    FRedFactionMultiplayerHUDPresentation Presentation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    int32 RemainingSeconds = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    TArray<FRedFactionMultiplayerHUDPlayerRow> Players;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD", meta=(Bitmask, BitmaskEnum="/Script/UnrealRed.ERedFactionMultiplayerPowerupFlags"))
    int32 LocalPowerupFlags = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Multiplayer|HUD")
    float NotificationAlpha = 0.0f;
};

UCLASS()
class UNREALRED_API ARedFactionMultiplayerPlayerState : public APlayerState
{
    GENERATED_BODY()

public:
    ARedFactionMultiplayerPlayerState();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    bool EnsureSessionPlayerIdentity();
    bool SetRedFactionTeam(int32 NewTeam);
    bool SetSelectedMultiplayerCharacter(int32 NewCharacterIndex);
    bool SetRedFactionScore(int32 NewScore);
    bool SetRetailCaptureCount(int32 NewCaptureCount);
    bool SetRetailPowerupFlags(ERedFactionMultiplayerPowerupFlags NewFlags);
    bool AdvanceLifeSequence();
    void ResetLevelReadiness(const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot);
    bool AcknowledgeLevelReadiness(
        const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot,
        double ServerWorldTimeSeconds);

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    FString GetSessionPlayerIdentity() const
    {
        return SessionPlayerIdentity;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    int32 GetRedFactionTeam() const
    {
        return RedFactionTeam;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    int32 GetLifeSequence() const
    {
        return LifeSequence;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    int32 GetSelectedMultiplayerCharacter() const
    {
        return SelectedMultiplayerCharacter;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer|HUD")
    int32 GetRedFactionScore() const
    {
        return FMath::TruncToInt(GetScore());
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer|HUD")
    int32 GetRetailCaptureCount() const
    {
        return RetailCaptureCount;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer|HUD")
    ERedFactionMultiplayerPowerupFlags GetRetailPowerupFlags() const
    {
        return RetailPowerupFlags;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    bool IsReadyForSession(const FRedFactionMultiplayerSessionSnapshot& SessionSnapshot) const
    {
        return LevelReadiness.IsReadyFor(SessionSnapshot);
    }

    const FRedFactionPlayerLevelReadiness& GetLevelReadiness() const
    {
        return LevelReadiness;
    }

    FString BuildWeaponsStayConsumerPrefix() const;
    FString BuildWeaponsStayConsumerKey() const;

protected:
    virtual void CopyProperties(APlayerState* PlayerState) override;
    virtual void OverrideWith(APlayerState* PlayerState) override;

private:
    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    FString SessionPlayerIdentity;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    int32 RedFactionTeam = INDEX_NONE;

    // Packet-14-equivalent storage may be outside the loaded table until
    // fresh-body creation resolves it to RF's slot-zero fallback.
    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    int32 SelectedMultiplayerCharacter = 0;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    int32 LifeSequence = 1;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer|HUD")
    ERedFactionMultiplayerPowerupFlags RetailPowerupFlags =
        ERedFactionMultiplayerPowerupFlags::None;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer|HUD")
    int32 RetailCaptureCount = 0;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    FRedFactionPlayerLevelReadiness LevelReadiness;
};

UCLASS()
class UNREALRED_API ARedFactionMultiplayerGameState : public AGameStateBase
{
    GENERATED_BODY()

public:
    ARedFactionMultiplayerGameState();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void AddPlayerState(APlayerState* PlayerState) override;

    bool SetLocalMultiplayerSession(bool bEnabled);
    bool SetLocalMultiplayerMatchState(const FRedFactionLocalMultiplayerMatchState& NewState);
    bool SetBurnPresentationState(const FRedFactionBurnPresentationState& NewState);
    const FRedFactionBurnPresentationState& GetBurnPresentationState() const { return BurnPresentationState; }
    const FRedFactionLocalMultiplayerMatchState& GetLocalMultiplayerMatchState() const { return LocalMultiplayerMatchState; }
    bool IsLocalMultiplayerGameplayActive() const;
    bool IsPlayerReadyForImportedLevel(const ARedFactionMultiplayerPlayerState* PlayerState,
        const ARedFactionImportedLevelActor* RequestedLevelActor, int64 RequestedLevelGeneration) const;

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    bool IsLocalMultiplayerSession() const { return bLocalMultiplayerSession; }

    bool PublishImportedLevel(
        ARedFactionImportedLevelActor* ImportedLevelActor,
        const FRedFactionImportedLevelDescriptor& ImportedLevelDescriptor,
        bool bMultiplayerLevel);
    void ClearImportedLevel(ARedFactionImportedLevelActor* ImportedLevelActor);
    bool TryAcknowledgePlayerLevelReady(
        ARedFactionMultiplayerPlayerState* PlayerState,
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedSessionRevision,
        int64 RequestedLevelGeneration,
        int64 RequestedContentByteCount,
        int64 RequestedContentHash);
    bool CanPlayerMutateImportedLevel(
        const ARedFactionMultiplayerPlayerState* PlayerState,
        const ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration) const;
    bool SetRetailHUDMode(ERedFactionMultiplayerHUDMode NewMode);
    bool StartRetailMatchTimer(float DurationSeconds);
    bool ClearRetailMatchTimer();
    bool StartRetailMissionCountdown(float DurationSeconds);
    bool ClearRetailMissionCountdown();
    float GetRetailMissionCountdownRemainingSeconds() const;
    bool SetRetailTeamScores(int32 RedScore, int32 BlueScore);
    bool SetRetailCTFFlagState(
        bool bRedFlag,
        ERedFactionCTFFlagState NewState,
        const FString& CarrierName);
    bool SetRetailServerLoadingNewLevel(bool bLoading);
    bool SetRetailCompactScoreboardEnabled(bool bEnabled);
    bool AddRetailHUDNotification(
        const FString& PrefixText,
        const FString& SuffixText,
        ERedFactionMultiplayerHUDNotificationStyle Style);
    bool AddLocalMultiplayerDeathNotification(
        const ARedFactionMultiplayerPlayerState* VictimPlayer,
        const ARedFactionMultiplayerPlayerState* KillerPlayer,
        bool bRiotStickKill, bool bVictimFemale);
    bool AddLocalMultiplayerFlagNotification(
        const ARedFactionMultiplayerPlayerState* Player, const FString& PlayerText,
        const FString& PrefixText, const FString& SuffixText,
        ERedFactionMultiplayerHUDNotificationStyle Style);
    bool ClearRetailHUDNotifications();
    void BuildRetailHUDSnapshot(
        const ARedFactionMultiplayerPlayerState* LocalPlayerState,
        FRedFactionMultiplayerHUDSnapshot& OutSnapshot) const;

    const FRedFactionMultiplayerSessionSnapshot& GetSessionSnapshot() const
    {
        return SessionSnapshot;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer")
    int32 GetReadyPlayerCount() const;

    UFUNCTION(BlueprintPure, Category="Red Faction|Multiplayer|HUD")
    const FRedFactionMultiplayerHUDPresentation& GetRetailHUDPresentation() const
    {
        return RetailHUDPresentation;
    }

private:
    bool QueueRetailHUDNotification(FRedFactionMultiplayerHUDNotificationRow Row);

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    bool bLocalMultiplayerSession = false;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer")
    FRedFactionLocalMultiplayerMatchState LocalMultiplayerMatchState;


    UFUNCTION()
    void OnRep_SessionSnapshot();

    UFUNCTION()
    void OnRep_BurnPresentationState();

    void ResetAllPlayerReadiness();

    UPROPERTY(VisibleAnywhere, ReplicatedUsing=OnRep_SessionSnapshot, Category="Red Faction|Multiplayer")
    FRedFactionMultiplayerSessionSnapshot SessionSnapshot;

    UPROPERTY(ReplicatedUsing=OnRep_BurnPresentationState)
    FRedFactionBurnPresentationState BurnPresentationState;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|Multiplayer|HUD")
    FRedFactionMultiplayerHUDPresentation RetailHUDPresentation;

    UPROPERTY(VisibleAnywhere, Replicated, Category="Red Faction|HUD")
    FRedFactionMissionCountdownPresentation RetailMissionCountdown;
};
