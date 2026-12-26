#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionImportTypes.h"
#include "RedFactionWeaponPickupActor.generated.h"

struct FRedFactionOriginalItemResourceSnapshot;
struct FRedFactionNativeItemPickupRequest;
struct FRedFactionNativeItemReceiptContinuation;
using FRedFactionOriginalItemSnapshot = TSharedPtr<const FRedFactionOriginalItemResourceSnapshot, ESPMode::ThreadSafe>;

class UProceduralMeshComponent;
class USphereComponent;
class ARedFactionBrowserCharacter;
class ARedFactionImportedLevelActor;
struct FRedFactionDroppedWeaponPickup;
struct FRedFactionVirtualFileSourceIdentity;
enum class ERedFactionGraphicsPipeline : uint8;

UCLASS()
class UNREALRED_API ARedFactionWeaponPickupActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionWeaponPickupActor();

    static int32 ResolveRetailRespawnTimeSeconds(
        int32 LevelRespawnTimeSeconds,
        int32 ItemClassRespawnTimeSeconds,
        bool bMultiplayerLevel);

    void ForgetWeaponsStayConsumer(ARedFactionBrowserCharacter* BrowserCharacter);

    void ConfigureImportedPickup(int32 InSourceItemIndex, int64 InSourceItemUid);

    void ConfigureDroppedWeaponPickup(
        const FString& InWeaponName,
        const FString& InItemClassName,
        const FString& InMeshFileName,
        int32 InPickupCount,
        bool bInMultiplayerRules);

    bool ConfigureDecodedSelectedWeaponPickup(
        const FRedFactionDroppedWeaponPickup& Descriptor,
        TSharedPtr<const FRedFactionMeshAsset, ESPMode::ThreadSafe> LogicalModel,
        FString& OutError);
    bool ConfigureDecodedNativeItemPickup(const FRedFactionOriginalItemSnapshot& Snapshot,
        int32 DefinitionIndex, int32 RawQuantity, int32 RespawnMilliseconds,
        bool bMultiplayerTableRules, bool bInWeaponsStay, FString& OutError);
    bool CaptureDecodedNativeItemPickup(FRedFactionNativeItemPickupRequest& OutRequest, FString& OutError) const;
    //Host instance lease only; no VFS/cache query. Retains committed prefixes during provider loss.
    bool IsDecodedNativeItemPickupInstanceCurrent(const FRedFactionNativeItemPickupRequest& Request) const;
    bool IsDecodedNativeItemPickupCurrent(const FRedFactionNativeItemPickupRequest& Request) const;
    void ConfigureDecodedNativeAuthoredItem(int32 SourceIndex, int64 SourceUid,
        const FString& ScriptName, int32 RawTeamId);
    bool IsDecodedNativeImportedPickupForLifetime(int64 Generation, uint64 Epoch) const
    {
        return NativeItemSnapshot.IsValid() && !bDecodedSelectedWeaponDrop &&
            DecodedDropLevelGeneration == Generation && DecodedDropPublicationEpoch == Epoch;
    }
    TSharedPtr<FRedFactionNativeItemReceiptContinuation> GetDecodedNativeReceiptContinuation() const { return NativeReceiptContinuation; }
    void SetDecodedNativeReceiptContinuation(const TSharedPtr<FRedFactionNativeItemReceiptContinuation>& Continuation) { NativeReceiptContinuation = Continuation; }
    bool MarkDecodedDropFlag8();
    bool GetDecodedDropModelMaximumX(float& OutMaximumXRF) const;
    bool FinalizeDecodedDropPosition(const FVector& WorldPoint);
    bool IsDecodedSelectedWeaponDrop() const { return bDecodedSelectedWeaponDrop; }
    bool IsDecodedDropSourceCurrent() const;
    uint64 GetDecodedNativeItemInstanceRevision() const { return NativeItemInstanceRevision; }
    bool IsUnpublishedDecodedDropForLifetime(int64 Generation, uint64 Epoch, uint64 ExpectedRevision = 0) const
    {
        return bDecodedSelectedWeaponDrop && bDecodedDropPublicationPending &&
            (ExpectedRevision == 0 || NativeItemInstanceRevision == ExpectedRevision) &&
            DecodedDropLevelGeneration == Generation && DecodedDropPublicationEpoch == Epoch;
    }

    void ApplyReplicatedPickupState(
        bool bInActive,
        bool bInRespawnPending,
        bool bInRespawnTimerPaused,
        float InRespawnRemainingSeconds,
        double InStateServerWorldTimeSeconds,
        int64 InStateRevision);

    bool GetAuthoritativeRuntimePickupState(
        bool& bOutActive,
        bool& bOutRespawnPending,
        bool& bOutRespawnTimerPaused,
        float& OutRespawnRemainingSeconds) const;

    int32 GetSourceItemIndex() const
    {
        return SourceItemIndex;
    }

    int64 GetSourceItemUid() const
    {
        return SourceItemUid;
    }

    int32 GetWeaponsStayConsumerCount() const
    {
        return WeaponsStayConsumers.Num();
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Weapon")
    void SetPickupPaused(bool bPaused);

    // RF item+0x2BC bit1: collection eligibility, independent of activity/pause.
    void SetMoverPickupEnabled(bool bEnabled);
    void SetMissionInactive(bool bInactive);
    bool IsMissionInactive() const { return !bPickupActive; }
    bool IsMoverPickupEnabled() const
    {
        return (bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid()) ? (DecodedItemFlags & 1u) == 0 : bMoverPickupEnabled;
    }

    UFUNCTION(BlueprintCallable, Category="Red Faction|Graphics")
    // Null restores the source vertex colours.
    void ApplyNonWorldLighting(const class ARedFactionImportedLevelActor* OriginalLighting);
    void RefreshGraphicsPipelineVisual();
    void RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline GraphicsPipeline);

    UFUNCTION(BlueprintPure, Category="Red Faction|Weapon")
    bool IsPickupPaused() const
    {
        return bPickupPaused;
    }

    UFUNCTION(BlueprintPure, Category="Red Faction|Weapon")
    bool IsPickupActive() const
    {
        return bPickupActive && !bDecodedDropPublicationPending;
    }

    bool IsDynamicDroppedPickup() const
    {
        return bDecodedSelectedWeaponDrop
            ? ((DecodedItemFlags & 8u) != 0 && !bDecodedDropPublicationPending)
            : bDynamicDroppedPickup;
    }

    bool TryEvaluateAltAIRecovery(const ARedFactionBrowserCharacter* Character, float& OutUpgradeUtilityGain) const;
    // Contact/visibility query only; acquisition and collection still validate source and authority.
    // An item placed in the map that this LAN bot may use.
    bool SharesItemRules(const ARedFactionBrowserCharacter& Character) const;
    bool IsMapItemForAltAIBot(const ARedFactionBrowserCharacter* Character) const;
    bool HasPhysicalAltAICollectionContact(const ARedFactionBrowserCharacter* Character) const;
    bool TryReserveForAltAI(ARedFactionBrowserCharacter* Character, float LeaseSeconds, uint32& OutGeneration);
    bool IsReservedByAltAI(const ARedFactionBrowserCharacter* Character, uint32 Generation) const;
    void ReleaseAltAIReservation(const ARedFactionBrowserCharacter* Character, uint32 Generation);
    bool TryCollectByAltAI(ARedFactionBrowserCharacter* Character, uint32 Generation, FString& OutError);

protected:
    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void GetLifetimeReplicatedProps(
        TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionPickupMaterialOnlyPipelineTransitionTest;
    friend class FRedFactionAltAIDroppedPickupTransactionTest;
    friend class FRedFactionPickupReentryRuntimeTest;
    friend class FRedFactionAIMapItemRuntimeTest;
    friend class FRedFactionSoundCorrectnessTest;
    friend class FRedFactionMoverEffectDeliveryTest;
    friend class FRedFactionMissionUnHideTest;
#endif

    UFUNCTION()
    void HandlePickupOverlap(
        UPrimitiveComponent* OverlappedComponent,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComp,
        int32 OtherBodyIndex,
        bool bFromSweep,
        const FHitResult& SweepResult);

    void RefreshVisual(TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {});
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);
    void SetPickupPresentationActive(bool bActive);
    void DeactivatePickup(bool bScheduleRespawn);
    void ReactivatePickup();
    void ReactivateReplicatedPickupPresentation();
    void PresentPickupRespawnSound();
    void PresentPickupSound(UObject* SoundOwner);
    int32 ResolveDefaultPickupSoundEvent() const;
    void InvalidateAltAIReservation();
    void QueueMoverCollectionCheck();
    void QueueDecodedDropPublication();
    void AdvanceNativeItemInstanceRevision();
    bool TryCollectByDecodedNativeAI(ARedFactionBrowserCharacter* Character, FString& OutError);
    void FinishDecodedNativeItemPickup(const FRedFactionNativeItemPickupRequest& Request, FString& OutError);
    void UpdateDecodedNativeItemRespawn();
    void RefreshDecodedDropVisual(TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride);
    bool HasCurrentAltAIReservation() const;
    bool CollectMapItemByAltAIBot(ARedFactionBrowserCharacter* Character, FString& OutError);
    void FinishCompatibilityPickup(ARedFactionBrowserCharacter* Character);

    UFUNCTION()
    void OnRep_DroppedPickupConfiguration();

public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<USphereComponent> PickupSphereComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> PickupMeshComponent;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    FString ItemClassName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    FString WeaponName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    FString MeshFileName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    int32 PickupCount = 1;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    int32 RespawnTimeSeconds = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    bool bRespawns = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    bool bSpinAndHover = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    bool bRestoresLife = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    bool bRepairsArmor = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    bool bWeaponPickup = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Replicated, Category="Red Faction|Weapon")
    bool bMultiplayerRules = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    bool bWeaponsStay = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    float SpinRateDegreesPerSecond = 65.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    float HoverAmplitude = 10.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon")
    float HoverSpeed = 1.8f;

private:
    UPROPERTY(ReplicatedUsing=OnRep_DroppedPickupConfiguration)
    bool bDynamicDroppedPickup = false;

    UPROPERTY(ReplicatedUsing=OnRep_DroppedPickupConfiguration)
    bool bDecodedSelectedWeaponDrop = false;
    FRedFactionOriginalItemSnapshot NativeItemSnapshot;
    int32 NativeItemDefinitionIndex = INDEX_NONE;
    int32 NativeItemQuantity = 0;
    int32 NativeItemRespawnMilliseconds = 0;
    FString NativeItemScriptName;
    uint8 NativeItemTeam = 0;
    uint64 NativeItemInstanceRevision = 1;
    int32 NativeRespawnDeadline = -1;
    TSharedPtr<FRedFactionNativeItemReceiptContinuation> NativeReceiptContinuation;
    FString LastNativePickupDiagnostic;
    UPROPERTY(ReplicatedUsing=OnRep_DroppedPickupConfiguration)
    uint32 DecodedItemFlags = 0;
    // Logical model ownership is independent of optional procedural rendering.
    TSharedPtr<const FRedFactionMeshAsset, ESPMode::ThreadSafe> DecodedDropLogicalModel;
    TSharedPtr<const FRedFactionVirtualFileSourceIdentity> DecodedDropExpectedSource;
    bool bDecodedDropPublicationPending = false;
    bool bDecodedDropPositionFinalized = false;
    int64 DecodedDropLevelGeneration = INDEX_NONE;
    uint64 DecodedDropPublicationEpoch = 0;
    FTimerHandle DecodedDropPublicationTimerHandle;

    FVector MeshBaseRelativeLocation = FVector::ZeroVector;
    float RunningTimeSeconds = 0.0f;
    bool bPickupActive = true;
    bool bPickupPaused = false;

    bool bMoverPickupEnabled = true;
    bool bRespawnPending = false;
    bool bRespawnTimerPaused = false;
    int32 SourceItemIndex = INDEX_NONE;
    int64 SourceItemUid = 0;
    int64 LastAppliedPickupStateRevision = INDEX_NONE;
    int64 LastPresentedPickupRespawnSoundRevision = INDEX_NONE;
    bool bHasAppliedAuthoritativePickupState = false;
    bool bLastAppliedAuthoritativePickupActive = true;
    FDelegateHandle GraphicsPipelineChangedHandle;
    FTimerHandle RespawnTimerHandle;
    TSet<FString> WeaponsStayConsumers;
    TArray<FRedFactionMeshSection> PickupVisualSections;
    TWeakObjectPtr<ARedFactionBrowserCharacter> AltAIReservationOwner;
    TWeakObjectPtr<ARedFactionImportedLevelActor> AltAIReservationLevel;
    uint32 AltAIReservationGeneration = 0;
    int64 AltAIReservationLevelGeneration = INDEX_NONE;
    double AltAIReservationDeadline = 0.0;
    FString AltAIReservedWeaponName;
    FString AltAIReservedItemClass;
    FString AltAIReservedMesh;
    int32 AltAIReservedPickupCount = 0;
    bool bAltAIReservedMultiplayerRules = false;
    bool bPickupReceiptInProgress = false;
    bool bPickupRuntimeEndedPlay = false;
    bool bPickupPendingWorldReentry = false;
    bool bRetainedRespawnTimerScheduled = false;
    bool bRetainedRespawnTimerPaused = false;
    float RetainedRespawnRemainingSeconds = 0.0f;
};
