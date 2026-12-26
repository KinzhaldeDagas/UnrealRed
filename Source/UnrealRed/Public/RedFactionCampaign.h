#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RedFactionCampaign.generated.h"

// What a level remembers while the player is somewhere else, and what a saved
// game keeps. Everything is found again by the UID the level's author gave it.
USTRUCT()
struct FRedFactionEntityMemory
{
    GENERATED_BODY()

    UPROPERTY() int64 Uid = 0;
    UPROPERTY() bool bGone = false;
    UPROPERTY() FVector Location = FVector::ZeroVector;
    UPROPERTY() float Yaw = 0.0f;
    UPROPERTY() float Life = 0.0f;
    UPROPERTY() float Armor = 0.0f;
    UPROPERTY() int32 Friendliness = INDEX_NONE;
};

USTRUCT()
struct FRedFactionVehicleMemory
{
    GENERATED_BODY()

    UPROPERTY() int64 Uid = 0;
    UPROPERTY() bool bGone = false;
    UPROPERTY() FVector Location = FVector::ZeroVector;
    UPROPERTY() FQuat Rotation = FQuat::Identity;
    UPROPERTY() float Life = 0.0f;
    UPROPERTY() int32 Friendliness = 1;
    // The player sits in it. It leaves with them, or waits for them in a saved game.
    UPROPERTY() bool bRidden = false;
    UPROPERTY() bool bPhysicsOff = false;
    UPROPERTY() bool bHeadlamps = false;
    UPROPERTY() bool bDriverLeft = false;
    // Where it was going.
    UPROPERTY() TArray<FVector> RoutePoints;
    UPROPERTY() int32 RouteIndex = 0;
    UPROPERTY() int32 RouteStep = 1;
    UPROPERTY() uint8 RouteMethod = 0;
    UPROPERTY() bool bRouteRun = true;
    // Creatures only: their mode, and whether they lie dead where they are.
    UPROPERTY() int32 Mode = 1;
    UPROPERTY() bool bBody = false;
};

USTRUCT()
struct FRedFactionMoverMemory
{
    GENERATED_BODY()

    UPROPERTY() int64 Uid = 0;
    UPROPERTY() int32 CurrentKey = 0;
    UPROPERTY() int32 TargetKey = INDEX_NONE;
    UPROPERTY() int32 TerminalKey = INDEX_NONE;
    UPROPERTY() uint32 Flags = 0;
    UPROPERTY() FVector3f RawPosition = FVector3f::ZeroVector;
    UPROPERTY() float AngleRadians = 0.0f;
    UPROPERTY() float Speed = 0.0f;
    UPROPERTY() float ElapsedSeconds = 0.0f;
    UPROPERTY() float TravelledDistance = 0.0f;
    UPROPERTY() float RampSeconds = 0.0f;
    UPROPERTY() int64 WaitDeadlineMilliseconds = 0;
    UPROPERTY() int64 TriggerUid = -1;
};

USTRUCT()
struct FRedFactionPendingEventMemory
{
    GENERATED_BODY()

    UPROPERTY() int64 EventUid = 0;
    UPROPERTY() float RemainingSeconds = 0.0f;
    UPROPERTY() bool bMissionGraph = false;
    UPROPERTY() int64 TriggerUid = -1;
    UPROPERTY() bool bForward = true;
};

USTRUCT()
struct FRedFactionTimerMemory
{
    GENERATED_BODY()

    UPROPERTY() bool bEnabled = false;
    UPROPERTY() int32 FiredCount = 0;
    UPROPERTY() float RemainingSeconds = 0.0f;
};

USTRUCT()
struct FRedFactionLevelMemory
{
    GENERATED_BODY()

    // The level file this was taken from; another version is not mixed in.
    UPROPERTY() FString LevelFile;
    UPROPERTY() int32 EventCount = 0;
    UPROPERTY() int32 TriggerCount = 0;
    UPROPERTY() int32 EntityCount = 0;

    UPROPERTY() TArray<FUnrealGeoOperationRecord> GeoOperations;
    UPROPERTY() TArray<FRedFactionGlassBreakRecord> GlassBreaks;
    UPROPERTY() TArray<FRedFactionRuntimeLightState> Lights;
    UPROPERTY() TArray<FRedFactionRuntimeClutterState> Clutter;
    UPROPERTY() TArray<FRedFactionRuntimePickupState> Pickups;
    UPROPERTY() TArray<FRedFactionRuntimeTriggerState> Triggers;
    UPROPERTY() FRedFactionRuntimeMissionStatePayload Mission;
    UPROPERTY() int32 MusicEventIndex = INDEX_NONE;

    UPROPERTY() TArray<FRedFactionEntityMemory> Entities;
    UPROPERTY() TArray<FRedFactionVehicleMemory> Vehicles;
    UPROPERTY() TArray<FRedFactionVehicleMemory> Creatures;
    UPROPERTY() TArray<FRedFactionMoverMemory> Movers;
    UPROPERTY() TSet<int64> DetachedRiders;
    UPROPERTY() double MoverSeconds = 0.0;
    UPROPERTY() TMap<int64, bool> MoverPickups;

    UPROPERTY() TArray<FRedFactionPendingEventMemory> PendingEvents;
    UPROPERTY() TMap<int64, FRedFactionTimerMemory> Timers;
    UPROPERTY() TSet<int64> FiredMonitors;
    UPROPERTY() TSet<int64> FiredWhenDead;
    UPROPERTY() TSet<int64> RemovedEvents;
    UPROPERTY() TSet<int32> RetiredTriggers;
    UPROPERTY() TMap<int64, float> WatchedHealth;
    UPROPERTY() TMap<FString, int32> Goals;
    UPROPERTY() TMap<int64, bool> Switches;
    UPROPERTY() TMap<int32, float> NavigationRadii;
    UPROPERTY() TMap<int32, float> LiquidDepths;
    UPROPERTY() TMap<int64, bool> Inactive;
    UPROPERTY() TSet<int64> PendingUnHide;
    UPROPERTY() TMap<int64, bool> Protected;
    UPROPERTY() TMap<int64, int64> ProtectionDeadlines;
    UPROPERTY() double ProtectionClock = 0.0;
    UPROPERTY() float CountdownSeconds = 0.0f;
    UPROPERTY() int32 SkyAxis = TEXT('x');
    UPROPERTY() float SkySpeed = 0.0f;
    UPROPERTY() float SkyAngle = 0.0f;
    UPROPERTY() bool bHasGravity = false;
    UPROPERTY() float GravityZ = 0.0f;
};

USTRUCT()
struct FRedFactionPlayerMemory
{
    GENERATED_BODY()

    UPROPERTY() FVector Location = FVector::ZeroVector;
    UPROPERTY() FRotator View = FRotator::ZeroRotator;
    UPROPERTY() bool bCrouched = false;
    UPROPERTY() float Life = 0.0f;
    UPROPERTY() float Armor = 0.0f;
    UPROPERTY() bool bNativeInventory = false;
    UPROPERTY() TArray<int32> NativeReserve;
    UPROPERTY() TArray<FRedFactionReplicatedWeaponInventoryEntry> Weapons;
    UPROPERTY() TArray<FString> Silenced;
    UPROPERTY() FString Equipped;
    // What the player sits in, if anything.
    UPROPERTY() FString Vehicle;
    UPROPERTY() float VehicleLife = 0.0f;
    // Undercover: the clothes, and what waits until they come off.
    UPROPERTY() FString UndercoverClass;
    UPROPERTY() float StashArmor = 0.0f;
    UPROPERTY() TArray<int32> StashNativeReserve;
    UPROPERTY() TArray<FRedFactionReplicatedWeaponInventoryEntry> StashWeapons;
    UPROPERTY() TArray<FString> StashSilenced;
    UPROPERTY() FString StashEquipped;
};

UCLASS()
class UNREALRED_API URedFactionCampaignSaveGame : public USaveGame
{
    GENERATED_BODY()

public:
    static constexpr int32 CurrentVersion = 1;

    UPROPERTY() int32 Version = 0;
    UPROPERTY() FString Name;
    UPROPERTY() FDateTime SavedAt;
    UPROPERTY() double PlayedSeconds = 0.0;
    UPROPERTY() int32 Difficulty = 1;
    UPROPERTY() FString Level;
    UPROPERTY() FRedFactionPlayerMemory Player;
    UPROPERTY() TMap<FString, int32> SharedGoals;
    UPROPERTY() TMap<FString, FRedFactionLevelMemory> Levels;
};

// The line of a saved game in the list; read without the rest of the file.
struct FRedFactionSaveLine
{
    FString Slot;
    FString Name;
    FDateTime SavedAt;
    double PlayedSeconds = 0.0;
};

// The running campaign and its saved games. The controller moves the player and
// the levels; this remembers.
UCLASS()
class UNREALRED_API URedFactionCampaignSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    static const FString AutoSlot;
    static const FString QuickSlot;

    static URedFactionCampaignSubsystem* Get(const UObject* WorldContext);

    // A campaign starts with a level chosen in the menu and ends with a match.
    void Begin();
    void End();
    bool IsRunning() const { return Running != nullptr; }
    static FString KeyOf(const FString& LevelFile);
    FRedFactionLevelMemory* FindLevel(const FString& LevelFile);
    void Remember(FRedFactionLevelMemory&& Memory);
    double GetPlayedSeconds() const { return Running ? Running->PlayedSeconds : 0.0; }
    void AddPlayedSeconds(double Seconds) { if (Running) Running->PlayedSeconds += Seconds; }

    // Slots are file names below Saved/SaveGames/Campaign.
    bool Save(const FString& Slot, const FString& Name, const FString& Level,
        const FRedFactionPlayerMemory& Player, FString& OutError);
    bool Load(const FString& Slot, FString& OutError);
    bool Delete(const FString& Slot);
    // Newest first.
    TArray<FRedFactionSaveLine> List() const;
    FString MakeFreeSlot() const;
    // What a dead player gets back.
    const FString& GetLastSlot() const { return LastSlot; }
    const URedFactionCampaignSaveGame* GetRunning() const { return Running; }

    // RF.exe 0x661224..0x6612A4; only a single player game is scaled.
    void SetDifficulty(int32 NewDifficulty);
    int32 GetDifficulty() const { return Difficulty; }
    static float ScaleDamage(const UObject* World, float Damage, bool bVictimIsPlayer, bool bAttackerIsPlayer);
    static int32 ScaleVitalPickup(const UObject* World, int32 Count);
    static int32 ScaleAmmoPickup(const UObject* World, const FString& WeaponName, int32 Count);
    static float ScaleEnemyFireWait(const UObject* World, float Seconds);

    // Tests use a folder of their own.
    static FString Folder;

private:
    static FString PathOf(const FString& Slot);
    static bool ReadLine(FArchive& File, FRedFactionSaveLine& OutLine);

    UPROPERTY() TObjectPtr<URedFactionCampaignSaveGame> Running;
    FString LastSlot;
    int32 Difficulty = 1;
};
