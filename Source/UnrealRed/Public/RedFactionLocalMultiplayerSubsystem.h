#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionMultiplayerBotSkill.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionRetailPlayerLimits.h"
#include "RedFactionLocalMultiplayerSubsystem.generated.h"

class UNetDriver;

USTRUCT(BlueprintType)
struct FRedFactionLocalMultiplayerHostOptions
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    ERedFactionMultiplayerHUDMode MatchMode = ERedFactionMultiplayerHUDMode::Deathmatch;

    // Runs the same match lifecycle in this process without opening a LAN port.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    bool bOfflinePractice = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    FString LogicalLevelFileName = TEXT("dm01.rfl");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    FString PlayerName = TEXT("Player");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    int32 Port = 7755;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    int32 MaxPlayers = 8;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    int32 BotCount = RedFactionRetailPlayerLimits::DefaultBots;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    int32 FragLimit = 30;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    int32 TimeLimitMinutes = 30;

    // Ends a Capture the Flag round.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    int32 CaptureLimit = 5;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Multiplayer")
    ERedFactionMultiplayerBotSkill BotSkill = ERedFactionMultiplayerBotSkill::Normal;
};

// Owns the LAN request across UE world travel. RF content remains external and
// is reconstructed by each peer through the existing exact-identity descriptor.
UCLASS()
class UNREALRED_API URedFactionLocalMultiplayerSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    bool HostGame(const FRedFactionLocalMultiplayerHostOptions& Options, FString& OutError);
    bool JoinGame(const FString& Address, const FString& PlayerName, FString& OutError);
    bool LeaveGame(FString& OutError);

    bool IsSessionActive() const;
    bool IsHosting() const;
    bool IsBusy() const;
    FString GetStatusText() const { return StatusText; }
    FString GetLastError() const { return LastError; }
    const FRedFactionLocalMultiplayerHostOptions& GetHostOptions() const { return HostOptions; }
    void MarkPlaying();
    bool ConsumeReturnToMenuRequest();
    void ReportFailure(const FString& Error);
    bool IsHostInstallSourceCurrent() const;
    bool SetHostBotCount(int32 Count, FString& OutError);
    bool SetHostMatchMode(ERedFactionMultiplayerHUDMode Mode, FString& OutError);
    bool SetHostLevel(const FString& LogicalLevelFileName, FString& OutError);
    // Ends the session and opens a campaign level after the travel.
    bool LeaveGameForLevel(const FString& LogicalLevelFileName, FString& OutError);
    FString ConsumePendingSoloLevel();
    static bool IsSupportedMatchMode(ERedFactionMultiplayerHUDMode Mode);

    static bool IsSupportedPlayerCount(int32 Count);
    static constexpr int32 MaximumCaptureLimit = 100;
    bool SetHostCaptureLimit(int32 Captures);
    static TConstArrayView<int32> GetSupportedFragLimits();
    static TConstArrayView<int32> GetSupportedTimeLimitsMinutes();
    static bool IsSupportedMatchLimits(int32 FragLimit, int32 TimeLimitMinutes);

    static bool NormalizeJoinAddress(const FString& Address, FString& OutAddress, FString& OutError);
    static bool NormalizePlayerName(const FString& Name, FString& OutName, FString& OutError);

private:
    enum class ESessionPhase : uint8
    {
        Inactive,
        Hosting,
        Joining,
        Playing,
        Leaving,
    };

    bool CanStartRequest(FString& OutError) const;
    void QueueReturnToMenu(const FString& Error);
    void HandleNetworkFailure(UWorld* World, UNetDriver* Driver,
        ENetworkFailure::Type FailureType, const FString& Error);
    void HandleTravelFailure(UWorld* World, ETravelFailure::Type FailureType, const FString& Error);
    bool IsFailureForThisInstance(UWorld* World, const UNetDriver* Driver) const;

    FRedFactionLocalMultiplayerHostOptions HostOptions;
    ESessionPhase Phase = ESessionPhase::Inactive;
    bool bHosting = false;
    bool bReturnToMenuRequested = false;
    uint64 HostInstallSourceGeneration = 0;
    uint64 RequestSerial = 0;
    FString StatusText;
    FString PendingSoloLevel;
    FString LastError;
    FDelegateHandle NetworkFailureHandle;
    FDelegateHandle TravelFailureHandle;
    FTSTicker::FDelegateHandle ReturnToMenuHandle;
};
