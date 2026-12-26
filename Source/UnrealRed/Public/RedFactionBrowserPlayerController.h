#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "RedFactionGameSettings.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionAIPipeline.h"
#include "RedFactionAssetDestructionPipeline.h"
#include "RedFactionGlassPipeline.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionMultiplayerBotSkill.h"
#include "RedFactionRetailPlayerLimits.h"
#include "RedFactionUnrealGeoPipeline.h"
#include "RedFactionVirtualFileTypes.h"
#include "RedFactionBrowserPlayerController.generated.h"

class AActor;
class ARedFactionBrowserCharacter;
class ARedFactionImportedLevelActor;
class ARedFactionMultiplayerGameState;
class ARedFactionMultiplayerPlayerState;
class SRedFactionMainMenu;
struct FRedFactionImportedLevelTransitionRequest;
struct FRedFactionOrientation;
struct FRedFactionWeaponRuntimeProfile;
class SBorder;
class SOverlay;
class SWidget;
enum class ERedFactionMultiplayerHUDMode : uint8;
class SRedFactionAssetBrowser;
class UMediaPlayer;
class UMediaSoundComponent;
class UMediaTexture;

enum class ERedFactionMoviePurpose : uint8
{
    None,
    StartupLogo,
    CampaignIntro,
    MenuTrailer,
    CampaignEnd
};

UENUM(BlueprintType)
enum class ERedFactionRespawnPipeline : uint8
{
    Original UMETA(DisplayName="Original Respawn"),
    Unreal UMETA(DisplayName="Unreal Respawn")
};

UENUM(BlueprintType)
enum class ERedFactionExperience : uint8
{
    Original UMETA(DisplayName="Original"),
    Unreal UMETA(DisplayName="Unreal")
};

enum class ERedFactionHUDLayer : uint8
{
    Master,
    WeaponStatus,
    PlayerStatus,
    PersonaMessages,
    Reticle,
};

struct FRedFactionHUDVisibilitySnapshot
{
    bool bMasterEnabled = true;
    bool bWeaponStatusEnabled = true;
    bool bPlayerStatusEnabled = true;
    bool bPersonaMessagesEnabled = true;
    bool bReticleEnabled = true;

    bool IsLayerEnabled(const ERedFactionHUDLayer Layer) const
    {
        switch (Layer)
        {
        case ERedFactionHUDLayer::Master:
            return bMasterEnabled;
        case ERedFactionHUDLayer::WeaponStatus:
            return bWeaponStatusEnabled;
        case ERedFactionHUDLayer::PlayerStatus:
            return bPlayerStatusEnabled;
        case ERedFactionHUDLayer::PersonaMessages:
            return bPersonaMessagesEnabled;
        case ERedFactionHUDLayer::Reticle:
            return bReticleEnabled;
        }
        return false;
    }

    void SetLayerEnabled(const ERedFactionHUDLayer Layer, const bool bEnabled)
    {
        switch (Layer)
        {
        case ERedFactionHUDLayer::Master:
            bMasterEnabled = bEnabled;
            break;
        case ERedFactionHUDLayer::WeaponStatus:
            bWeaponStatusEnabled = bEnabled;
            break;
        case ERedFactionHUDLayer::PlayerStatus:
            bPlayerStatusEnabled = bEnabled;
            break;
        case ERedFactionHUDLayer::PersonaMessages:
            bPersonaMessagesEnabled = bEnabled;
            break;
        case ERedFactionHUDLayer::Reticle:
            bReticleEnabled = bEnabled;
            break;
        }
    }

    uint32 ToRetailSaveMask() const
    {
        return (bMasterEnabled ? 0x40u : 0u) |
            (bWeaponStatusEnabled ? 0x80u : 0u) |
            (bPlayerStatusEnabled ? 0x100u : 0u) |
            (bPersonaMessagesEnabled ? 0x200u : 0u) |
            (bReticleEnabled ? 0x400u : 0u);
    }

    static FRedFactionHUDVisibilitySnapshot FromRetailSaveMask(const uint32 Mask)
    {
        FRedFactionHUDVisibilitySnapshot Snapshot;
        Snapshot.bMasterEnabled = (Mask & 0x40u) != 0;
        Snapshot.bWeaponStatusEnabled = (Mask & 0x80u) != 0;
        Snapshot.bPlayerStatusEnabled = (Mask & 0x100u) != 0;
        Snapshot.bPersonaMessagesEnabled = (Mask & 0x200u) != 0;
        Snapshot.bReticleEnabled = (Mask & 0x400u) != 0;
        return Snapshot;
    }
};

UCLASS()
class UNREALRED_API ARedFactionBrowserPlayerController : public APlayerController
{
    GENERATED_BODY()

    friend class FRedFactionAuthoredEntityZeroRespawnsTest;
    friend struct FRedFactionRealLevelTestAccess;
    friend class FRedFactionLevelCombatProbeAccess;
    friend class FRedFactionLocalMultiplayerProbeAccess;

public:
    ARedFactionBrowserPlayerController();

    virtual void BeginPlay() override;
    virtual void SetPlayer(UPlayer* InPlayer) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Tick(float DeltaTime) override;
    virtual void PlayerTick(float DeltaTime) override;
    virtual void SetupInputComponent() override;
    virtual void OnRep_PlayerState() override;
    virtual void OnPossess(APawn* InPawn) override;
    virtual void AcknowledgePossession(APawn* P) override;
    virtual void ClientReturnToMainMenuWithTextReason_Implementation(const FText& ReturnReason) override;

#if WITH_DEV_AUTOMATION_TESTS
    virtual int32 GetFunctionCallspace(UFunction* Function, FFrame* Stack) override;
    virtual bool CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack) override;
#endif

    FString GetCurrentInstallRoot() const;
    FString GetSavedInstallRoot() const;
    bool RememberInstallRoot(const FString& InstallRoot, FString& OutError) const;
    bool PickInstallRoot(FString& OutInstallRoot, FString& OutError) const;
    bool ApplyInstallRootOverride(const FString& InstallRoot, FString& OutError, bool bRefreshCharacterVisual = true);
    bool ScanImportableAssets(FRedFactionAssetScanResults& OutResults, FString& OutError) const;
    bool BuildAssetStreamManifest(FRedFactionAssetStreamManifest& OutManifest, FString& OutError) const;
    void GetVirtualFileCacheStats(FRedFactionAssetStreamCacheStats& OutStats) const;
    bool LoadMeshPreview(const FString& LogicalMeshFileName, FString& OutError);
    bool LoadLevelPreview(
        const FString& LogicalLevelFileName,
        FString& OutError,
        bool bRequirePlayableSpawn = false);
    bool InspectTableAsset(const FString& LogicalTableFileName, FString& OutPreviewText, FString& OutError) const;
    bool StartRedFactionRuntime(FString& OutError);
    // The level list (K): keeps a running match, or leaves it for a campaign level.
    bool OpenLevelFromBrowser(const FString& LogicalLevelFileName, FString& OutError);
    // The player waits at the spawn until the floor exists and the bots are in.
    bool IsHeldAtLevelSpawn() const { return SpawnHoldLevel.IsValid(); }
    void SkipRedFactionStartupMovie();
    void PlayRedFactionMenuTrailer();
    void BeginRedFactionLevel(const FString& LogicalLevelFileName);
    void ReturnFromRedFactionMainMenu();
    // Escape or Start: the main menu over the running game. A game of one's
    // own stands still meanwhile; a match on the network goes on.
    void TogglePauseMenu();
    // The campaign (RedFactionCampaignFlow.cpp).
    bool IsCampaignRunning() const;
    bool CanSaveCampaign(FString& OutReason) const;
    bool SaveCampaign(const FString& Slot, const FString& Name, FString& OutError);
    bool LoadCampaign(const FString& Slot, FString& OutError);
    FString DescribeCampaignLevel() const;
    // The mission is lost, or won. Shows what endgame.tbl says about it.
    void ShowEndgame(const FString& Name);
    void LeaveEndgame();
    // The nuke of the last level: SRedFactionBombScreen.
    void ShowBomb();
    void FinishBomb(bool bDefused);
    void CloseBomb();
    bool IsBombVisible() const { return BombWidget.IsValid(); }
    static FString ReadEndgameText(const FString& Table, const FString& Name);
    static bool FindCampaignArrival(const struct FRedFactionLevelGeometry& Level, const FString& EventName,
        const FVector& Offset, FVector& OutLocation);
    // What the settings pages show and change.
    float GetMenuSetting(ERedFactionSetting Setting) const;
    void SetMenuSetting(ERedFactionSetting Setting, float Value);
    bool IsAnyMenuVisible() const;
    bool IsPadInUse() const { return bPadInUse; }
    static bool IsPadConnected();
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    void QuitFromRedFactionMainMenu(bool bQuitActiveSession);
    bool HasActiveRedFactionSession() const;
    bool IsRedFactionMainMenuVisible() const;

    bool HostLocalMultiplayerGame(const FString& LogicalLevelFileName,
        const FString& PlayerName, int32 Port, int32 MaxPlayers, FString& OutError,
        int32 BotCount = RedFactionRetailPlayerLimits::DefaultBots, ERedFactionMultiplayerBotSkill BotSkill = ERedFactionMultiplayerBotSkill::Normal,
        int32 FragLimit = 30, int32 TimeLimitMinutes = 30,
        ERedFactionMultiplayerHUDMode Mode = ERedFactionMultiplayerHUDMode::Deathmatch,
        int32 CaptureLimit = 5, bool bOffline = false);
    bool JoinLocalMultiplayerGame(const FString& Address,
        const FString& PlayerName, FString& OutError);
    bool LeaveLocalMultiplayerGame(FString& OutError);
    bool IsLocalMultiplayerSession() const;
    bool IsLocalMultiplayerBusy() const;
    FString GetLocalMultiplayerStatusText() const;
    bool InitializeLocalMultiplayerPlayer(ARedFactionImportedLevelActor* LevelActor,
        FString& OutError);
    static bool FindLocalMultiplayerSpawn(UWorld* World,
        ARedFactionImportedLevelActor* LevelActor, int32 Team,
        const ARedFactionBrowserCharacter* IgnoreCharacter,
        FVector& OutLocation, FRotator& OutRotation, FString& OutError,
        int32* OutRespawnIndex = nullptr);

    //Native4494E0 console semantics: 0easy,1medium,2hard,3insane.
    UFUNCTION(Exec)
    void RFOriginalAIDifficulty(int32 Choice);

    UFUNCTION(Exec)
    // GameMode as in RFGameMode: 1 Deathmatch, 2 Team Deathmatch, 3 Capture the Flag.
    void RFHostLAN(const FString& LogicalLevelFileName, int32 Port, int32 MaxPlayers, int32 GameMode = 1);
    UFUNCTION(Exec)
    void RFJoinLAN(const FString& Address);
    UFUNCTION(Exec)
    void RFLeaveLAN();

    UFUNCTION(BlueprintCallable, Category="Red Faction|Browser")
    void ToggleBrowser();

    UFUNCTION(BlueprintCallable, Category="Red Faction|Browser")
    void ToggleDevMenu();

    bool CanChangeDevGameMode() const;
    ERedFactionMultiplayerHUDMode GetDevGameMode() const;
    bool SetDevGameMode(ERedFactionMultiplayerHUDMode Mode, FString& OutError);
    bool RestartDevGame(FString& OutError);

    UFUNCTION(Exec)
    void RFGameMode(int32 Mode);
    UFUNCTION(Exec)
    void RFRestartGame();
    UFUNCTION(Exec)
    void RFBotCount(int32 Count);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    void SetGraphicsPipeline(ERedFactionGraphicsPipeline NewGraphicsPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Graphics")
    ERedFactionGraphicsPipeline GetGraphicsPipeline() const
    {
        return GraphicsPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Experience")
    void SetExperience(ERedFactionExperience NewExperience);

    UFUNCTION(BlueprintPure, Category="Red Faction|Experience")
    ERedFactionExperience GetExperience() const
    {
        return Experience;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|AI")
    void SetAIPipeline(ERedFactionAIPipeline NewAIPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|AI")
    ERedFactionAIPipeline GetAIPipeline() const
    {
        return AIPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Glass")
    void SetGlassPipeline(ERedFactionGlassPipeline NewGlassPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Glass")
    ERedFactionGlassPipeline GetGlassPipeline() const
    {
        return GlassPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Assets")
    void SetAssetDestructionPipeline(
        ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Assets")
    ERedFactionAssetDestructionPipeline GetAssetDestructionPipeline() const
    {
        return AssetDestructionPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|UnrealGeo")
    void SetUnrealGeoDestructionPipeline(EUnrealGeoDestructionPipeline NewPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|UnrealGeo")
    EUnrealGeoDestructionPipeline GetUnrealGeoDestructionPipeline() const
    {
        return UnrealGeoDestructionPipeline;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Respawn")
    void SetRespawnPipeline(ERedFactionRespawnPipeline NewRespawnPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Respawn")
    ERedFactionRespawnPipeline GetRespawnPipeline() const
    {
        return RespawnPipeline;
    }

    bool IsBrowserVisible() const;
    bool IsDevMenuVisible() const;
    const FRedFactionHUDVisibilitySnapshot& GetRetailHUDVisibilitySnapshot() const
    {
        return RetailHUDVisibility;
    }
    bool IsRetailMultiplayerScoreboardVisible() const;
    void UpdateLocalMultiplayerMatchPresentation();
    void RetireLocalMultiplayerRoundBodies();
    bool IsWeaponAltLockReadyForHUD() const
    {
        return bWeaponAltLockReady;
    }
    void HandleAuthoritativeWeaponFireRejection();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer", meta=(ClampMin="-1", ClampMax="1"))
    int32 PlayerRespawnTeam = INDEX_NONE;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer", meta=(ClampMin="0"))
    int32 PlayerSelectedCharacterIndex = 0;

private:
    void SetGamePausedByMenu(bool bPause);
    enum class ECampaignEntry : uint8 { Fresh, Walk, Load };
    // Location is the distance from the event when there is one.
    struct FCampaignArrival { FString EventName; FVector Location = FVector::ZeroVector; FRotator View = FRotator::ZeroRotator; };
    // What the player drives into the next level.
    FString CampaignVehicle;
    float CampaignVehicleLife = 0.0f;
    // Gets in or out. True when the Use key had to do with a vehicle.
    bool TryUseVehicle(ARedFactionImportedLevelActor& Level);
    struct FCampaignRestore { bool bPlayer = false; double Deadline = 0.0; };
    void PrepareCampaignTransition(const FRedFactionImportedLevelTransitionRequest& Request);
    void ApplyCampaignArrival(ARedFactionImportedLevelActor* Level);
    void EnterCampaignLevel(ARedFactionImportedLevelActor* Level);
    void TickCampaign(float DeltaTime);
    bool TryReloadAfterCampaignDeath();
    void ShowCampaignNote(const FString& Text);
    void QuickSave();
    void QuickLoad();
    ECampaignEntry CampaignEntry = ECampaignEntry::Fresh;
    TOptional<FCampaignArrival> CampaignArrival;
    TOptional<FCampaignRestore> CampaignRestore;
    bool bCampaignAutoSavePending = false;
    float CampaignSettleSeconds = 0.0f;
    TSharedPtr<class SWidget> EndgameWidget;
    TSharedPtr<class SRedFactionBombScreen> BombWidget;
    void RecenterVR();
    void TickPadVibration(float DeltaTime);
    bool bGamePausedByMenu = false;
    bool bPadInUse = false;
    TWeakObjectPtr<ARedFactionBrowserCharacter> VibrationBody;
    FString VibrationWeapon;
    float VibrationLife = 0.0f;
    int32 VibrationAmmo = 0;
    TSharedRef<SWidget> BuildDevGameModeControls();
    FString DevGameModeStatus;
    TOptional<int32> DevBotCountOverride;
    TOptional<int32> DevCaptureLimitOverride;
    int32 GetDevBotCount() const;
    int32 GetDevCaptureLimit() const;
    void ApplyDevBotCount();
    friend class FRedFactionMenuInputSuppressionBalanceTest;
    friend class FRedFactionHUDPersonaWorldTest;
    friend class FRedFactionHeadlessMovieRuntimeTest;
    friend class FRedFactionMovieSourceOwnershipTest;
    friend class FRedFactionDeveloperAllWeaponsControllerRuntimeTest;
    friend class FRedFactionDeveloperAltAIControllerRuntimeTest;
    friend class FRedFactionAIPipelineSynchronizationRuntimeTest;

    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewGraphicsPipeline);
    void HandleAIPipelineChanged(ERedFactionAIPipeline NewAIPipeline);
    void SynchronizeAIPipelineToOwningClient();
    void ApplyAIPipelineToSpawnedEnemies();
    void HandleGlassPipelineChanged(
        ERedFactionGlassPipeline NewGlassPipeline);
    void ApplyGlassPipelineToImportedLevels();
    void HandleAssetDestructionPipelineChanged(
        ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline);
    void ApplyAssetDestructionPipelineToImportedLevels();

    UFUNCTION()
    void HandleActiveMovieReachedEnd();
    UFUNCTION()
    void HandleActiveMovieOpened(FString OpenedUrl);
    UFUNCTION()
    void HandleActiveMovieOpenFailed(FString FailedUrl);

    bool ResolveSelectedInstallMoviePath(const FString& RelativeMoviePath, FString& OutMoviePath, FString& OutError) const;
    bool CaptureSelectedInstallMovieSource(const FString& RelativeMoviePath, const FString& MoviePath, FString& OutError);
    bool IsActiveMovieSourceCurrent() const;
    bool IsMovieMediaCallbackCurrent(const UMediaPlayer* Player, uint64 RequestId) const;
    void AbortStaleMoviePlayback();
    bool PlaySelectedInstallMovie(const FString& RelativeMoviePath, ERedFactionMoviePurpose Purpose, FString& OutError);
    bool BeginBinkOneDecode(const FString& MoviePath, ERedFactionMoviePurpose Purpose, FString& OutError);
    bool OpenDecodedMovie(const FString& DecodedMoviePath, ERedFactionMoviePurpose Purpose, FString& OutError);
    void PollBinkOneDecode();
    void CancelBinkOneDecode();
    void CloseMovieMediaPlayer();
    void HandleMoviePlaybackFailure(const FString& Error);
    void HandleMoviePlaybackFailureForPurpose(ERedFactionMoviePurpose Purpose, const FString& Error);
    void ContinueAfterMoviePurpose(ERedFactionMoviePurpose Purpose);
    void FinishActiveMovie();
    void ShowRedFactionLegalLoading();
    void InitializeRedFactionMenuAfterLegalLoading();
    void EnterRedFactionMainMenu();
    void RestoreInstallBrowserAfterStartupFailure(const FString& Error);
    void StartRedFactionRuntimeNextTick();
    void EnterLoadedRedFactionLevel();
    bool ProcessImportedLevelTransitionRequest();
    void QueueImportedLevelTransitionRetry(
        const FRedFactionImportedLevelTransitionRequest& Request,
        ARedFactionImportedLevelActor* SourceLevelActor,
        double CurrentTimeSeconds);
    void ResetImportedLevelTransitionRetry();
    void FocusRedFactionRuntimeWidget();
    void HandleGeomodFire();
    void HandleGeomodFireReleased();
    void HandleAltGeomodFire();
    void HandleAltGeomodFireReleased();
    void BeginHeldWeaponFire(bool bAltFire);
    void ReleaseHeldWeaponFire(bool bAltFire);
    void ReleaseAllHeldWeaponFire();
    void BeginWeaponAltLock(const ARedFactionBrowserCharacter* BrowserCharacter);
    void TickWeaponAltLock(double CurrentTimeSeconds, ARedFactionBrowserCharacter* BrowserCharacter);
    void ResetWeaponAltLockState();
    bool IsWeaponAltLockContextValid(const ARedFactionImportedLevelActor* LevelActor, int64 Generation) const;
    AActor* FindBestWeaponAltLockTarget(const ARedFactionBrowserCharacter* BrowserCharacter) const;
    bool TryRequestPlayerRespawn(bool bBypassManualDelay);
    bool PerformPlayerRespawn(ARedFactionImportedLevelActor* LevelActor,
        bool bInitialMultiplayerSpawn = false);
    void TickPendingPlayerDeathBodies();
    bool RetireRespawnedPlayerBody(ARedFactionBrowserCharacter* BrowserCharacter);
    int32 ResolvePlayerRespawnTeam() const;
    void SynchronizeMultiplayerPlayerState();
    void TickMultiplayerLevelReadiness(double CurrentTimeSeconds);
    void TryEnterLocalMultiplayerGameplay();
    bool IsMultiplayerLevelConnectionReady(
        const ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration) const;
    void AdvanceMultiplayerLifeSequence();
    UFUNCTION(Server, Reliable)
    void ServerAcknowledgeImportedLevelReady(
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedSessionRevision,
        int64 RequestedLevelGeneration,
        int64 RequestedContentByteCount,
        int64 RequestedContentHash,
        EUnrealGeoDestructionPipeline RequestedUnrealGeoPipeline);
    void ClearRetainedPlayerCorpse();
    UFUNCTION(Server, Reliable)
    void ServerRequestPlayerRespawn(
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration,
        int32 RequestedCharacterIndex);
    UFUNCTION(Client, Reliable)
    void ClientApplyPlayerRespawn(
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration);
    UFUNCTION(Client, Reliable)
    void ClientRejectPlayerRespawnRequest();
    bool DispatchWeaponFire(
        bool bAltFire,
        AActor* RequestedHomingTarget = nullptr,
        ARedFactionImportedLevelActor* RequestedLevelActor = nullptr);
    bool DispatchWeaponFireRound(
        bool bAltFire,
        bool bBurstContinuation,
        AActor* RequestedHomingTarget = nullptr,
        ARedFactionImportedLevelActor* RequestedLevelActor = nullptr);
    bool PredictWeaponFireTrigger(
        bool bAltFire,
        ARedFactionImportedLevelActor* RequestedLevelActor);
    bool PredictWeaponFireRound(bool bAltFire, bool bBurstContinuation);
    void TickPredictedWeaponBurst(double CurrentTimeSeconds, ARedFactionBrowserCharacter* BrowserCharacter);
    void CancelPredictedWeaponBurst();
    void TickActiveWeaponBurst(double CurrentTimeSeconds, ARedFactionBrowserCharacter* BrowserCharacter);
    void CancelActiveWeaponBurst();
    void TickAuthoritativeWeaponAltLock(double CurrentTimeSeconds, ARedFactionBrowserCharacter* BrowserCharacter);
    void ResetAuthoritativeWeaponAltLockState();
    AActor* ResolveAuthoritativeWeaponHomingTarget(
        const ARedFactionBrowserCharacter* BrowserCharacter,
        const FRedFactionWeaponRuntimeProfile& WeaponProfile) const;
    void ScheduleNextHeldFireAttempt(bool bAltFire, const ARedFactionBrowserCharacter* BrowserCharacter);
    UFUNCTION(Server, Reliable)
    void ServerHandleGeomodFire(
        bool bAltFire,
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration);
    UFUNCTION(Server, Reliable)
    void ServerSetUnrealGeoDestructionPipeline(
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration,
        EUnrealGeoDestructionPipeline NewPipeline);
    UFUNCTION(Server, Reliable)
    void ServerSetWeaponAltLockActive(bool bActive, uint32 RequestId, ARedFactionImportedLevelActor* LevelActor, int64 Generation);
    UFUNCTION(Client, Reliable)
    void ClientConfirmWeaponAltLockReady(uint32 RequestId, AActor* Target);
    UFUNCTION(Server, Reliable)
    void ServerSetContinuousWeaponFireActive(bool bAltFire, bool bActive);
    UFUNCTION(Server, Reliable)
    void ServerHandleReload();
    UFUNCTION(Server, Reliable)
    void ServerSetEquippedWeaponCustomMode(bool bEnabled);
    UFUNCTION(Server, Reliable)
    void ServerSetGlassPipeline(ERedFactionGlassPipeline NewGlassPipeline);
    UFUNCTION(Server, Reliable)
    void ServerSetAIPipeline(ERedFactionAIPipeline NewAIPipeline);
    UFUNCTION(Client, Reliable)
    void ClientSynchronizeAIPipeline(ERedFactionAIPipeline NewAIPipeline);
    UFUNCTION(Server, Reliable)
    void ServerSetAssetDestructionPipeline(
        ERedFactionAssetDestructionPipeline NewAssetDestructionPipeline);
    UFUNCTION(Server, Reliable)
    void ServerSetPlayerDeveloperToggles(
        bool bAllWeapons,
        bool bInfiniteAmmo,
        bool bNoClip);
    void ApplyRemoteChargeWeaponMode(bool bUseDetonator);
    void HandleSceneInteract();
    ARedFactionImportedLevelActor* ResolveGameplayImportedLevelActor() const;
    void HandleSceneInteractForLevel(ARedFactionImportedLevelActor* LevelActor);
public:
    // Looking through the camera of a monitor. Use or fire ends it.
    bool TryUseSecurityMonitor(const ARedFactionImportedLevelActor& Level);
    void LeaveSecurityMonitor();
    void TickSecurityMonitorView();
    bool IsViewingSecurityMonitor() const { return bViewingSecurityMonitor; }
    // Time left, then the result. Returns the sounds.tbl row to speak now, or INDEX_NONE.
    static int32 ResolveMatchAnnouncement(int32 RemainingSeconds, uint32& InOutSpoken);
    void SetDamageKeptToGeoRegions(bool bKept);
    static bool IsStrictMatchWinner(int32 OwnScore, TConstArrayView<int32> OtherScores);
private:
    TWeakObjectPtr<class URedFactionSecurityMonitorComponent> ViewedSecurityMonitor;
    float SecurityMonitorFieldOfView = 90.0f;
    bool bViewingSecurityMonitor = false;
    void TickMatchAnnouncer();
    int32 AnnouncerRound = INDEX_NONE;
    uint32 AnnouncerSpoken = 0;
    UFUNCTION(Server, Reliable)
    void ServerHandleSceneInteract(
        ARedFactionImportedLevelActor* RequestedLevelActor,
        int64 RequestedLevelGeneration);
    UFUNCTION(Server, Reliable)
    void ServerConfirmWeaponSelector(const FString& WeaponName);
    void HandleWeaponCycle(int32 Direction);
    void HandleWeaponCategory(int32 WeaponCategory);
    void HandleNextWeapon();
    void HandlePreviousWeapon();
    void HandleWeaponCategory1();
    void HandleWeaponCategory2();
    void HandleWeaponCategory3();
    void HandleWeaponCategory4();
    void HandleHideWeapon();
    void HandleReload();
    void BeginRetailMultiplayerScoreboard();
    void EndRetailMultiplayerScoreboard();
    void SetHideMarkersEnabled(bool bEnabled);
    void SetVisibleGeoRegionsEnabled(bool bEnabled);
    void SetDestructionDisabled(bool bDisabled);
    void SetPauseWorldEnabled(bool bEnabled);
    void SetPlayerDamageDisabled(bool bDisabled);
    void SetAllWeaponsEnabled(bool bEnabled);
    void SetInfiniteAmmoEnabled(bool bEnabled);
    void SetNoClipEnabled(bool bEnabled);
    void SetRetailHUDLayerEnabled(ERedFactionHUDLayer Layer, bool bEnabled);
    void ApplyPlayerDeveloperTogglesToPawn();
    void ApplyGraphicsPipelineSelection(
        ERedFactionGraphicsPipeline NewGraphicsPipeline);
    void ApplyDevGraphicsSettingsToLevel(ARedFactionImportedLevelActor* LevelActor);
    FText GetDevMenuExperienceStatusText() const;
    FText GetDevMenuActiveLevelText() const;
    bool HandleGeomodFireInternal(
        bool bAltFire,
        ARedFactionImportedLevelActor* RequestedLevelActor = nullptr,
        bool bBurstContinuation = false,
        AActor* RequestedHomingTarget = nullptr);
    int32 FindPreferredLevelRespawnIndex(const ARedFactionImportedLevelActor* LevelActor) const;
    bool FindPreferredLevelSpawn(const ARedFactionImportedLevelActor* LevelActor, FVector& OutLocation, FRotator& OutRotation) const;
    bool MovePawnToImportedLevelSpawn(ARedFactionImportedLevelActor* LevelActor);
    void SpawnEnemyCharactersForLevel(ARedFactionImportedLevelActor* LevelActor);
    void SpawnAuthoredCharactersForLevel(ARedFactionImportedLevelActor* LevelActor);
    bool TickPendingImportedAIStartup();
    void ClearSpawnedEnemyCharacters();
    void GatherTargetRespawnCharacters(TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>>& OutCharacters) const;
    bool IsTargetRespawnCharacter(const ARedFactionBrowserCharacter* Character) const;
    void TickPreviewEnemyRespawns(
        const double CurrentTimeSeconds,
        ARedFactionImportedLevelActor* LevelActor);
    void TickStandaloneEnemyCorpseHandoffs(
        ARedFactionImportedLevelActor* LevelActor);
    bool RespawnPreviewEnemy(ARedFactionBrowserCharacter* EnemyCharacter, ARedFactionImportedLevelActor* LevelActor);
    void RemovePreviewEnemyRespawnSchedule(const ARedFactionBrowserCharacter* EnemyCharacter);
    void EnsureBrowser();
    void ApplyMenuInputSuppression(bool bShouldSuppress);
    void UpdateInputModeForMenus();
    FVector GetPreviewSpawnLocation(float DistanceAhead) const;
    void FramePreviewActor(AActor* PreviewActor);
    void EnsurePreviewLighting(AActor* PreviewActor, const FBox& PreviewBounds);
    void ApplyPreviewEnvironmentFromLevel(const ARedFactionImportedLevelActor* LevelActor, const FBox& PreviewBounds);
    void ClearPreviewActor();

    void StopStartupPresentation();
    void HoldAtLevelSpawn(ARedFactionImportedLevelActor* LevelActor);
    void UpdateLevelSpawnHold();
    void ReleaseLevelSpawnHold();
    TWeakObjectPtr<ARedFactionImportedLevelActor> SpawnHoldLevel;
    TWeakObjectPtr<APawn> SpawnHoldPawn;
    FVector SpawnHoldLocation = FVector::ZeroVector;
    TEnumAsByte<EMovementMode> SpawnHoldMovementMode = MOVE_None;
    double SpawnHoldDeadline = 0.0;
    bool bKeepBrowserUntilSpawn = false;
    bool bMainMenuUnderBrowser = false;
    TSharedPtr<SRedFactionAssetBrowser> BrowserWidget;
    TSharedPtr<SRedFactionMainMenu> MainMenuWidget;
    TSharedPtr<SOverlay> BrowserOverlayWidget;
    TSharedPtr<SBorder> DevMenuWidget;
    bool bMenuInputSuppressionApplied = false;
    UPROPERTY(Transient)
    TObjectPtr<UMediaPlayer> StartupMoviePlayer;
    UPROPERTY(Transient)
    TObjectPtr<UMediaTexture> StartupMovieTexture;
    UPROPERTY(Transient)
    TObjectPtr<UMediaSoundComponent> StartupMovieSound;
    FProcHandle MovieDecodeProcessHandle;
    FString PendingDecodedMoviePath;
    FString PendingDecodedMovieTemporaryPath;
    FString PendingSourceMoviePath;
    TWeakObjectPtr<URedFactionInstallSubsystem> ActiveMovieInstallSource;
    uint64 ActiveMovieSourceGeneration = 0;
    FString ActiveMovieRelativePath;
    FString ActiveMovieSourcePath;
    FRedFactionInstallSourceFileStamp ActiveMovieSourceStamp;
    uint64 MoviePlaybackRequestId = 0;
    FDelegateHandle MovieMediaEventHandle;
    bool bMovieRuntimeEnded = false;
    bool bMovieSourceInvalidated = false;
    ERedFactionMoviePurpose ActiveMoviePurpose = ERedFactionMoviePurpose::None;
    FTimerHandle StartupTransitionTimerHandle;
    FTimerHandle MovieDecodePollTimerHandle;
    double MovieDecodeStartSeconds = 0.0;
    double LegalLoadingStartSeconds = 0.0;
    TWeakObjectPtr<AActor> ActivePreviewActor;
    TWeakObjectPtr<AActor> ActivePreviewDirectionalLight;
    TWeakObjectPtr<AActor> ActivePreviewSkyLight;
    TWeakObjectPtr<AActor> ActivePreviewFog;
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> SpawnedEnemyCharacters;
    struct FPendingImportedAIStartup;
    TSharedPtr<FPendingImportedAIStartup> PendingImportedAIStartup;
    uint64 AuthoredSpawnRevision = 0;
    // A directly loaded multiplayer level fills once its floor can be traced.
    TWeakObjectPtr<ARedFactionImportedLevelActor> PendingMultiplayerFillLevel;
    uint64 PlayerCorpseCleanupSequence = 0;
    bool bPlayerCorpseRetirementActive = false;
    bool bPlayerCorpseCleanupActive = false;
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> RetainedPlayerCorpses;
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> PendingPlayerDeathBodies;
    struct FPendingImportedLevelTransitionRetry
    {
        TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevelActor;
        int64 SourceEventUid = 0;
        FString AuthoredLevelToken;
        FString LogicalLevelFileName;
        FVector SourceEventPosition = FVector::ZeroVector;
        int32 RawBooleanParameter0 = 0;
        int32 AttemptsPerformed = 0;
        double NextAttemptTimeSeconds = 0.0;
    };
    FPendingImportedLevelTransitionRetry PendingImportedLevelTransitionRetry;
    bool bHasPendingImportedLevelTransitionRetry = false;
    struct FPendingPreviewEnemyRespawn
    {
        TWeakObjectPtr<ARedFactionBrowserCharacter> EnemyCharacter;
        double RespawnTimeSeconds = 0.0;
        bool bCorpseHandoffComplete = false;
        uint64 EntryToken = 0;
        uint64 SourceOperation = 0;
        int64 SourceUid = 0;
        double SourceDeathTime = -1.0;
        TWeakObjectPtr<ARedFactionImportedLevelActor> SourceLevel;
        int64 SourceGeneration = 0;
        TWeakObjectPtr<AActor> SourceOwner;
        AActor* SourceOwnerRaw = nullptr;
        TWeakObjectPtr<AController> SourceController;
        AController* SourceControllerRaw = nullptr;
        bool bAbandonedClaim = false;
    };
    TArray<FPendingPreviewEnemyRespawn> PendingPreviewEnemyRespawns;
    uint64 NextPreviewEnemyRespawnEntryToken = 0;
    void TickPreviewEnemyCorpseHandoffs(double CurrentTimeSeconds,
        ARedFactionImportedLevelActor* LevelActor, bool bRespawnAfterHandoff);
    FDelegateHandle GraphicsPipelineChangedHandle;
    FDelegateHandle AIPipelineChangedHandle;
    FDelegateHandle GlassPipelineChangedHandle;
    FDelegateHandle AssetDestructionPipelineChangedHandle;
    ERedFactionExperience Experience = ERedFactionExperience::Unreal;
    ERedFactionGraphicsPipeline GraphicsPipeline = ERedFactionGraphicsPipeline::Unreal;
    ERedFactionAIPipeline AIPipeline = ERedFactionAIPipeline::Original;
    ERedFactionGlassPipeline GlassPipeline = ERedFactionGlassPipeline::Unreal;
    ERedFactionAssetDestructionPipeline AssetDestructionPipeline =
        ERedFactionAssetDestructionPipeline::UnrealGeo;
    EUnrealGeoDestructionPipeline UnrealGeoDestructionPipeline = EUnrealGeoDestructionPipeline::Unreal;
    bool bUnrealGeoPipelineSelectionPendingServer = false;
    ERedFactionRespawnPipeline RespawnPipeline =
        ERedFactionRespawnPipeline::Unreal;
    bool bApplyingExperienceSelection = false;
    bool bSynchronizingAIPipelineFromAuthority = false;
#if WITH_DEV_AUTOMATION_TESTS
    // Capture only the two generated AI RPCs at their transport boundary.
    TFunction<void(FName, ERedFactionAIPipeline)> AIPipelineRpcCapture;
#endif
    bool bDevSpawnLevelLights = true;
    bool bDevApplyImportedEnvironmentLighting = true;
    bool bDevUseLumenForImportedLevels = true;
    bool bDevSpawnSkyAtmosphereForImportedLevels = true;
    bool bDevUseVolumetricFogForImportedLevels = true;
    bool bDevUseRealTimeSkyCapture = true;
    // Runtime imports should not allocate hundreds of diagnostic scene
    // components unless the developer explicitly asks to visualize them.
    bool bDevHideMarkers = true;
    bool bDevVisibleGeoRegions = false;
    bool bDamageKeptToGeoRegions = true;
    bool bDevBuildImportedSceneInteractions = true;
    bool bDevDisableDestruction = false;
    bool bPauseWorldExceptPlayer = false;
    bool bDevDisablePlayerDamage = false;
    bool bDevAllWeapons = false;
    bool bDevInfiniteAmmo = false;
    bool bDevNoClip = false;
    FRedFactionHUDVisibilitySnapshot RetailHUDVisibility;
    bool bRetailMultiplayerScoreboardHeld = false;
    bool bPrimaryFireHeld = false;
    bool bAltFireHeld = false;
    bool bPrimaryFirePendingInitialAttempt = false;
    bool bAltFirePendingInitialAttempt = false;
    double NextHeldPrimaryFireAttemptTimeSeconds = 0.0;
    double NextHeldAltFireAttemptTimeSeconds = 0.0;
    double WeaponSelectorInputGateExpirationTimeSeconds = 0.0;
    bool bWeaponAltLockActive = false;
    bool bWeaponAltLockReady = false;
    uint32 WeaponAltLockRequestId = 0;
    TWeakObjectPtr<ARedFactionImportedLevelActor> WeaponAltLockLevelActor;
    int64 WeaponAltLockLevelGeneration = 0;
    TWeakObjectPtr<AActor> ConfirmedWeaponAltLockTarget;
    double WeaponAltLockTargetStartTimeSeconds = -1.0;
    double NextWeaponAltLockScanTimeSeconds = 0.0;
    double NextWeaponAltLockBeepTimeSeconds = 0.0;
    FString WeaponAltLockWeaponName;
    TWeakObjectPtr<AActor> WeaponAltLockTarget;
    bool bWeaponBurstActive = false;
    bool bWeaponBurstAltMode = false;
    int32 WeaponBurstRoundsRemaining = 0;
    float WeaponBurstDelaySeconds = 0.0f;
    double NextWeaponBurstRoundTimeSeconds = 0.0;
    FString ActiveWeaponBurstName;
    TWeakObjectPtr<ARedFactionImportedLevelActor> ActiveWeaponBurstLevelActor;
    int64 ActiveWeaponBurstLevelGeneration = 0;
    TWeakObjectPtr<AActor> ActiveWeaponBurstHomingTarget;
    bool bPredictedWeaponBurstActive = false;
    bool bPredictedWeaponBurstAltMode = false;
    int32 PredictedWeaponBurstRoundsRemaining = 0;
    float PredictedWeaponBurstDelaySeconds = 0.0f;
    double NextPredictedWeaponBurstRoundTimeSeconds = 0.0;
    FString PredictedWeaponBurstName;
    bool bAuthoritativeWeaponAltLockActive = false;
    bool bAuthoritativeWeaponAltLockReady = false;
    uint32 AuthoritativeWeaponAltLockRequestId = 0;
    TWeakObjectPtr<ARedFactionImportedLevelActor> AuthoritativeWeaponAltLockLevelActor;
    int64 AuthoritativeWeaponAltLockLevelGeneration = 0;
    double AuthoritativeWeaponAltLockTargetStartTimeSeconds = -1.0;
    double NextAuthoritativeWeaponAltLockScanTimeSeconds = 0.0;
    FString AuthoritativeWeaponAltLockWeaponName;
    TWeakObjectPtr<AActor> AuthoritativeWeaponAltLockTarget;
    void SynchronizeRespawnLifecycleWithPawn(APawn* InPawn);
    bool bPlayerDeathObserved = false;
    bool bPlayerRespawnRequestPending = false;
    double PlayerRespawnAllowedTimeSeconds = 0.0;
    int64 LastObservedMultiplayerSessionRevision = 0;
    TWeakObjectPtr<ARedFactionBrowserCharacter> MatchPresentationPawn;
    bool bMatchPresentationSuppressed = false;
    int64 InitializedLocalMultiplayerSessionRevision = 0;
    int64 PresentedLocalMultiplayerSessionRevision = 0;
    int64 PresentedLocalIntermissionSessionRevision = 0;
    double NextMultiplayerReadyAcknowledgementTimeSeconds = 0.0;
};
