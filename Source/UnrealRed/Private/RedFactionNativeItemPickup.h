#pragma once

#include "CoreMinimal.h"
#include "RedFactionOriginalItemResources.h"

class ARedFactionImportedLevelActor;
class ARedFactionBrowserCharacter;

//Immutable call lease for an existing item instance. Quantities/flags belong
//to this instance; the snapshot retains definition ordinals and raw resources.
struct FRedFactionNativeItemPickupRequest
{
    FRedFactionOriginalItemSnapshot Resources;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    int32 DefinitionIndex = INDEX_NONE;
    int32 Quantity = 0;
    int32 RespawnMilliseconds = 0;
    uint32 Flags = 0;
    uint64 InstanceRevision = 0;
    uint32 ObjectToken = 0;
    int64 LevelGeneration = INDEX_NONE;
    uint64 PublicationEpoch = 0;
    FVector WorldPosition = FVector::ZeroVector;
    FString ScriptName;
    uint8 Team = 0;
    bool bMultiplayerTableRules = false;
    bool bWeaponsStay = false;
};

//A committed native prefix waits at this exact frontier. It never re-enters
//the already-owned pickup branch merely because a later provider is missing.
struct FRedFactionNativeItemReceiptContinuation
{
    enum class EStage { AwaitRailgunRandom, TerminalPrefix };
    EStage Stage = EStage::AwaitRailgunRandom;
    FRedFactionNativeItemPickupRequest Item;
    TWeakObjectPtr<ARedFactionBrowserCharacter> Recipient;
    const void* InventoryOwnerToken = nullptr;
    uint64 LifeSerial = 0;
    uint64 SelectionMutation = 0;
    uint64 CounterRevision = 0;
    int32 WeaponIndex = INDEX_NONE;
    FString Diagnostic;
};

struct FRedFactionNativeItemPickupResult
{
    enum class EOutcome { Unavailable, NativeRejected, Applied, OwnerChanged };
    EOutcome Outcome = EOutcome::Unavailable;
    FRedFactionNativeItemPickupRequest ReceiptItem;
    //Native473940 is void. Only a completed inner callback/default return0
    //admits retirement. Missing providers never manufacture that return.
    bool bNativeReturnKnown = false;
    int32 NativeReturn = -1;
    bool bCounterPrefixCommitted = false;
    bool bRecoveryAvailable = true;
    int32 OutputWeaponIndex = INDEX_NONE;
    int32 OutputLoadedAmmo = -1;
    int32 OutputRawReserve = -1;
    FString Diagnostic;
};
