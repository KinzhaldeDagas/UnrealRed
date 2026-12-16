#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionBurnRuntime.h"
#include "RedFactionBurnWorldSubsystem.generated.h"

class ARedFactionBrowserCharacter;
class ARedFactionImportedLevelActor;
class UAudioComponent;
class USoundWaveProcedural;
class UWorld;
class URedFactionBurnWorldSubsystem;
class URedFactionInstallSubsystem;
struct FRedFactionNativeMissionImportLease;

// Same common registry, explicit entity-list publication. This is a represented
// host constructor-phase adapter, not a claim that BeginPlay is native42EE37.
enum class ERedFactionNativeEntityRosterStatus : uint8 { Ready, Unavailable, OwnerChanged, Unsupported };
struct FRedFactionNativeEntityRosterLease
{
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TSharedPtr<const FRedFactionNativeMissionImportLease> ImportLease;
    TWeakObjectPtr<URedFactionInstallSubsystem> Install;
    uint64 RegistryIdentity = 0, Publication = 0;
    int64 Generation = 0;
};

USTRUCT()
struct FRedFactionBurnEmitterPresentation
{
    GENERATED_BODY()
    UPROPERTY() float MinimumRadius = 0;
    UPROPERTY() float MaximumRadius = 0;
    UPROPERTY() float MinimumVelocity = 0;
    UPROPERTY() float MaximumVelocity = 0;
    UPROPERTY() float MinimumDelay = 0;
    UPROPERTY() float MaximumDelay = 0;
    UPROPERTY() uint8 StartAlpha = 0;
    UPROPERTY() bool bEnabled = false;
    bool operator==(const FRedFactionBurnEmitterPresentation&) const;
};

USTRUCT()
struct FRedFactionBurnPresentationRecord
{
    GENERATED_BODY()
    UPROPERTY() int32 Slot = INDEX_NONE;
    UPROPERTY() uint64 Serial = 0;
    UPROPERTY() TObjectPtr<ARedFactionBrowserCharacter> Body;
    UPROPERTY() TObjectPtr<ARedFactionImportedLevelActor> LevelActor;
    UPROPERTY() int64 LevelGeneration = 0;
    UPROPERTY() bool bFading = false;
    UPROPERTY() float FadeAge = 0;
    UPROPERTY() float VoiceGain = 1;
    UPROPERTY() TArray<int32> Bones;
    UPROPERTY() TArray<FRedFactionBurnEmitterPresentation> Emitters;
    bool operator==(const FRedFactionBurnPresentationRecord&) const;
};

USTRUCT()
struct FRedFactionBurnPresentationState
{
    GENERATED_BODY()
    UPROPERTY() int64 Revision = 0;
    UPROPERTY() TArray<FRedFactionBurnPresentationRecord> Records;
};

// One authority owner per world. Gameplay/control state never depends on
// material, audio or transient presentation-actor allocation.
UCLASS()
class UNREALRED_API URedFactionBurnWorldSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()
public:
    URedFactionBurnWorldSubsystem();
    URedFactionBurnWorldSubsystem(FVTableHelper& Helper);
    virtual ~URedFactionBurnWorldSubsystem() override;
    virtual void Initialize(FSubsystemCollectionBase&) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual TStatId GetStatId() const override;
    virtual bool DoesSupportWorldType(EWorldType::Type) const override;
    static URedFactionBurnWorldSubsystem* Find(const UObject*);

    void RegisterBody(ARedFactionBrowserCharacter*);
    void RemoveBody(ARedFactionBrowserCharacter*, bool bRetireIdentity = true);
    void ResetLevel(ARedFactionImportedLevelActor*);
    bool IgniteExplicit(ARedFactionBrowserCharacter*, AActor*, FString&);
    void OnFireDamage(ARedFactionBrowserCharacter*, AActor*, bool bSpread, bool bForced);
    void TransferAtDeath(ARedFactionBrowserCharacter*, ARedFactionBrowserCharacter*);
    AActor* GetIgnitionSource(ARedFactionBrowserCharacter*) const;
    bool IsBurning(ARedFactionBrowserCharacter*) const;
    // Shared pause-aware simulation clock, also used by the RF AI deadline
    // predicates. Fresh AI state owns its raw deadline initialization.
    bool GetNativeSimulationMilliseconds(int32& OutMilliseconds) const;
    bool GetOriginalAILateralOffset(ARedFactionBrowserCharacter* Body, float& OutOffset);
    // Query-only host common-object lifetime adapter. IDs are world-local,
    // never reused, and must be captured when a stored target changes.
    // A successful resolution may return null for a retired identity.
    bool CaptureCommonBodyIdentity(const ARedFactionBrowserCharacter* Body, uint64& OutIdentity) const;
    //Pure final fences after callback-capable providers. These query the same
    //registry incarnation/mapping and never call Actor/GetWorld/source APIs.
    uint64 GetCommonBodyRegistryIdentity() const;
    bool IsCommonBodyIdentityCurrent(const ARedFactionBrowserCharacter* Body, uint64 Identity) const;
    bool ResolveCommonBodyIdentity(uint64 Identity, ARedFactionBrowserCharacter*& OutBody,
        int32& OutNativeType) const;
    // ExpectedCommonIdentity must already belong to this exact body. Mark
    // starts an ordered append request; Complete records completion. A later
    // completed request waits behind an earlier pending request. Ready from
    // Complete means the request is retained, not necessarily linked yet.
    ERedFactionNativeEntityRosterStatus MarkNativeEntityConstructionPending(
        ARedFactionBrowserCharacter*, uint64 ExpectedCommonIdentity, FString& OutError);
    ERedFactionNativeEntityRosterStatus CompleteNativeEntityConstruction(
        ARedFactionBrowserCharacter*, uint64 ExpectedCommonIdentity, FString& OutError);
    ERedFactionNativeEntityRosterStatus CaptureNativeEntityRoster(
        ARedFactionImportedLevelActor*, FRedFactionNativeEntityRosterLease& OutLease,
        uint64& OutFirstKey, FString& OutError) const;
    ERedFactionNativeEntityRosterStatus GetNativeEntityNext(
        const FRedFactionNativeEntityRosterLease&, uint64 CurrentKey,
        uint64& OutNextKey, FString& OutError) const;
    ERedFactionNativeEntityRosterStatus ResolveNativeEntity(
        const FRedFactionNativeEntityRosterLease&, uint64 Key,
        TWeakObjectPtr<ARedFactionBrowserCharacter>& OutActor, FString& OutError) const;
    void ReceivePresentation(const FRedFactionBurnPresentationState&);

private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
    UPROPERTY(Transient) TArray<TObjectPtr<UAudioComponent>> VoiceComponents;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundWaveProcedural>> VoiceStreams;
};
