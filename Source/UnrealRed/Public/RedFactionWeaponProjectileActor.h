#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionImportTypes.h"
#include "RedFactionWeaponProjectileActor.generated.h"

class ARedFactionImportedLevelActor;
class ARedFactionBrowserCharacter;
class ARedFactionWeaponParticleFxActor;
class FLifetimeProperty;
class UAudioComponent;
class UPointLightComponent;
class UProceduralMeshComponent;
class UProjectileMovementComponent;
class USoundWaveProcedural;
class USphereComponent;
class UWorld;
enum class ERedFactionGraphicsPipeline : uint8;
enum class ERedFactionWeaponGeomodMode : uint8;
struct FRedFactionWeaponRuntimeProfile;

USTRUCT()
struct FRedFactionProjectilePresentationSnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<ARedFactionImportedLevelActor> LevelActor = nullptr;

    UPROPERTY()
    int64 LevelGeneration = 0;

    UPROPERTY()
    FString WeaponName;

    UPROPERTY()
    FString ProjectileMeshFileName;

    UPROPERTY()
    FString TrailEmitterName;

    UPROPERTY()
    FString FlySoundFileName;

    UPROPERTY()
    float FlySoundMinimumDistance = 0.0f;

    UPROPERTY()
    float FlySoundVolume = 1.0f;

    UPROPERTY()
    float GlowInnerRadius = 0.0f;

    UPROPERTY()
    float GlowOuterRadius = 0.0f;

    UPROPERTY()
    float GlowBrightness = 0.0f;

    UPROPERTY()
    FLinearColor GlowColor = FLinearColor::White;

    // Server-authored creation order for RF's category-1 renderer list. The
    // local level registry uses this instead of replication arrival order.
    UPROPERTY()
    uint64 OriginalWorldLightSequence = 0;

    UPROPERTY()
    TArray<FString> ImpactSoundMaterialNames;

    UPROPERTY()
    TArray<FString> ImpactSoundSetNames;

    UPROPERTY()
    TArray<FString> ImpactVclipNames;

    UPROPERTY()
    TArray<float> ImpactVclipRadii;

    UPROPERTY()
    FString ScorchBitmapName;

    UPROPERTY()
    FVector ScorchSize = FVector::ZeroVector;

    UPROPERTY()
    FString GlassDecalBitmapName;

    UPROPERTY()
    FVector GlassDecalSize = FVector::ZeroVector;

    UPROPERTY()
    FString RicochetBitmapName;

    UPROPERTY()
    FVector RicochetSize = FVector::ZeroVector;

    UPROPERTY()
    float ProjectileCollisionRadius = 0.0f;

    UPROPERTY()
    bool bGlow = false;

    UPROPERTY()
    bool bGlowFlickers = false;

    UPROPERTY()
    bool bGlowUsesThrusterCurve = false;

    UPROPERTY()
    bool bConfigured = false;
};

USTRUCT()
struct FRedFactionProjectileImpactPresentationSnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    FVector ImpactLocation = FVector::ZeroVector;

    UPROPERTY()
    FVector SurfaceNormal = FVector::UpVector;

    UPROPERTY()
    FVector ForwardDirection = FVector::ForwardVector;

    UPROPERTY()
    FString SurfaceTextureName;

    UPROPERTY()
    FVector ContactLocation = FVector::ZeroVector;

    UPROPERTY()
    FVector ContactSurfaceNormal = FVector::UpVector;

    UPROPERTY()
    FVector ContactForwardDirection = FVector::ForwardVector;

    UPROPERTY()
    FString ContactSurfaceTextureName;

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    uint32 ContactSequence = 0;

    // Server-synchronized publication time for the sticky contact subevent.
    // Nonterminal snapshots use it to reject late-relevance replay, while a
    // terminal snapshot only carries a contact the server found still fresh.
    UPROPERTY()
    double ContactServerWorldTimeSeconds = 0.0;

    UPROPERTY()
    bool bHasWorldImpact = false;

    UPROPERTY()
    bool bLiquidWorldImpact = false;

    UPROPERTY()
    bool bContactHasWorldImpact = false;

    UPROPERTY()
    bool bContactLiquidWorldImpact = false;

    UPROPERTY()
    bool bPresentContact = false;

    UPROPERTY()
    bool bPresentLiquidContact = false;

    UPROPERTY()
    bool bPresentExplosion = false;

    // RF marks a physics-contact projectile for deletion after the current
    // delete scan, so its category-1 glow survives one final world projection.
    UPROPERTY()
    bool bPreserveOriginalWorldGlowThroughContactFrame = false;

    UPROPERTY()
    bool bTerminal = false;

    UPROPERTY()
    bool bTriggered = false;
};

UCLASS()
class UNREALRED_API ARedFactionWeaponProjectileActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionWeaponProjectileActor();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    bool ConfigureProjectile(
        const FRedFactionWeaponRuntimeProfile& WeaponProfile,
        ARedFactionImportedLevelActor* InLevelActor,
        const FVector& InLaunchDirection,
        AActor* InHomingTarget,
        FString& OutError);

    bool IsLiveRemoteChargeOwnedBy(const AActor* CandidateOwner) const;
    bool DetonateRemoteCharge(const AActor* RequestingOwner);
    bool DiscardRemoteCharge(const AActor* RequestingOwner);

    // Maps already RF-to-UE converted vectors (x,-z,y) into the projectile's
    // current world frame. RF Right/Up/Forward are actor +Y/+Z/+X; scale is one.
    // Room ownership is a separate retained-query cache of UE movement, not
    // GeoMod impact ownership or a claim of native RF physics parity. A valid
    // frame can have no room. This getter never performs a geometry query.
    // A live explosive with a fuse or detonator, as opposed to one that goes
    // off on contact. Reports where and how far its blast would reach now.
    bool GetPendingTimedBlast(FVector& OutOrigin, float& OutRadius) const;
    static bool IsBlastOccluded(UWorld* World, const FVector& Origin,
        const FVector& TargetLocation, const struct FCollisionQueryParams& Query);

    bool GetParticleEmitterParentFrame(
        FTransform& OutNativeFrame, int32& OutRoomIndex) const;

    static void ApplyDecodedRadialDamage(
        UWorld* World,
        AActor* DamageEmitter,
        AActor* DamageSource,
        const FVector& ExplosionOrigin,
        float DamageRadius,
        float BaseDamage,
        const FString& DamageTypeName,
        float InAIDamageScale = 1.0f,
        float InImpulseStrength = 2200.0f);

protected:
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void OnRep_Owner() override;

public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<USphereComponent> CollisionSphereComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> ProjectileMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProjectileMovementComponent> ProjectileMovementComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TObjectPtr<UAudioComponent> ProjectileFlightAudioComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UPointLightComponent> ProjectileGlowComponent;

private:
    friend class FRedFactionLevelCombatProbeAccess;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionProjectileMaterialOnlyPipelineTransitionTest;
    friend class FRedFactionRadialEntryRuntimeTest;
#endif

    UFUNCTION()
    void OnRep_PresentationSnapshot();

    UFUNCTION()
    void OnRep_ImpactPresentationSnapshot();

    UFUNCTION()
    void HandleProjectileStop(const FHitResult& ImpactResult);

    ARedFactionBrowserCharacter* FindAutonomousHomingTarget() const;
    void ApplyDirectImpactDamage(const FHitResult& ImpactResult);
    void StickToImpact(const FHitResult& ImpactResult);
    void Explode(bool bPhysicsContactTerminal = false);
    void StopProjectileFlightSound();
    void RefreshProjectileFlightSound();
    void RetryPendingPresentationAudio();
    void AdvanceOriginalProjectileGlowFlicker(float DeltaSeconds);
    void RefreshProjectileGlowRadiusPresentation();
    void ApplyPresentationSnapshot();
    void PublishImpactPresentationSnapshot(
        bool bIncludeContact,
        bool bIncludeExplosion,
        bool bPreserveOriginalWorldGlowThroughContactFrame = false);
    void ApplyImpactPresentationSnapshot();
    void EnterTerminalImpactPresentationState();
    void BindParticleEmitterParentMovement();
    void RefreshParticleEmitterParentRoom();
    void ResetParticleEmitterParentRoom();
    bool RefreshGeomodSpatialIdentity(const FVector& WorldPosition);
    bool IsBoundLevelGenerationCurrent() const;
    bool HasResolvedLevelGenerationMismatch() const;
    TMap<FString, FString> RebuildImpactSoundSetMap() const;
    bool RebuildProjectileVisual(
        FString& OutError,
        TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {});
    void RefreshOriginalProjectedWorldLightRegistration();
    void ClearOriginalProjectedWorldLightRegistration();
    void ReleaseDeferredOriginalContactGlowComponent();
    void RefreshGraphicsPipelineVisual();
    void RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline GraphicsPipeline);
    void ApplyGraphicsPipelinePresentation(ERedFactionGraphicsPipeline GraphicsPipeline);
    void RefreshProjectileGlowRadiusPresentation(ERedFactionGraphicsPipeline GraphicsPipeline);
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);

    UPROPERTY(Transient)
    TObjectPtr<USoundWaveProcedural> ActiveProjectileFlightSoundWave;

    UPROPERTY(ReplicatedUsing=OnRep_PresentationSnapshot)
    FRedFactionProjectilePresentationSnapshot PresentationSnapshot;

    UPROPERTY(ReplicatedUsing=OnRep_ImpactPresentationSnapshot)
    FRedFactionProjectileImpactPresentationSnapshot ImpactPresentationSnapshot;

    TWeakObjectPtr<ARedFactionImportedLevelActor> LevelActor;
    TWeakObjectPtr<ARedFactionImportedLevelActor>
        OriginalProjectedWorldLightLevelActor;
    int64 BoundLevelGeneration = 0;
    int64 OriginalProjectedWorldLightLevelGeneration = 0;
    int32 OriginalProjectedWorldLightRegistrationHandle = INDEX_NONE;
    TWeakObjectPtr<ARedFactionWeaponParticleFxActor> TrailParticleFxActor;
    TWeakObjectPtr<ARedFactionImportedLevelActor> ParticleEmitterParentLevelActor;
    int64 ParticleEmitterParentLevelGeneration = 0;
    uint64 ParticleEmitterParentPublicationEpoch = 0;
    int32 ParticleEmitterParentRoomIndex = INDEX_NONE;
    FVector ParticleEmitterParentPreviousWorldPosition = FVector::ZeroVector;
    FDelegateHandle ParticleEmitterParentTransformUpdatedHandle;
    bool bHasParticleEmitterParentPreviousPosition = false;
    bool bRefreshingParticleEmitterParentRoom = false;
    TWeakObjectPtr<AActor> HomingTarget;
    FDelegateHandle GraphicsPipelineChangedHandle;
    FString ConfiguredProjectileMeshFileName;
    TArray<FRedFactionMeshSection> ProjectileVisualSections;
    FString ImpactSurfaceTextureName;
    FString GeomodImpactSurfaceTextureName;
    int32 GeomodImpactSourceRoomId = INDEX_NONE;
    int32 GeomodImpactSourceRoomIndex = INDEX_NONE;
    float RemainingLifetimeSeconds = 0.0f;
    float DamageRadius = 0.0f;
    float GeomodRadius = 0.0f;
    float GeomodTunnelStepDistance = 0.0f;
    float BaseDamage = 0.0f;
    float CurrentLife = 0.0f;
    float AIDamageScale = 1.0f;
    float ImpulseStrength = 0.0f;
    float HomingElapsedSeconds = 0.0f;
    float HomingTurnTime = 0.0f;
    float HomingViewConeDegrees = 0.0f;
    float HomingScanRange = 0.0f;
    float HomingWakeupTimeSeconds = 0.0f;
    float NextHomingScanTimeSeconds = 0.0f;
    float OriginalProjectileGlowFlickerPhase = 0.0f;
    FVector LaunchDirection = FVector::ForwardVector;
    FVector ImpactSurfaceNormal = FVector::UpVector;
    FString DamageTypeName;
    ERedFactionWeaponGeomodMode GeomodMode{};
    int32 GeomodTunnelMaxSteps = 0;
    uint32 LastPresentedImpactSequence = 0;
    uint32 LastPresentedContactSequence = 0;
    uint32 LastPresentedImpactFoleySequence = 0;
    uint32 LastPresentedContactFoleySequence = 0;
    uint64 OriginalContactGlowPreserveFrame = 0;
    double NextPresentationAudioRetryTimeSeconds = 0.0;
    bool bConfigured = false;
    // Retain the firing body's object serial when Owner/Instigator expires.
    TWeakObjectPtr<AActor> SourceBodyIdentity;
    bool bPresentationWaitingForLevelGeneration = false;
    bool bPresentationSuppressedForLevelGeneration = false;
    bool bExploded = false;
    bool bContactPresentationPublished = false;
    bool bFlightAudioPendingOwnerResolution = false;
    bool bImpactFoleyPendingCharacterResolution = false;
    bool bPendingOriginalContactGlowComponentRelease = false;
    bool bMovementPaused = false;
    FVector LastGlassPosition = FVector::ZeroVector;
    bool bHasLastGlassPosition = false;
    bool bExplodesOnImpact = false;
    bool bRemoteCharge = false;
    bool bSticksOnImpact = false;
    bool bStuck = false;
    bool bHoming = false;
    bool bAutonomousHoming = false;
    bool bHasAssignedHomingTarget = false;
    bool bHomingRequiresUnderwaterTargets = false;
    bool bMultiMeshCollide = false;
    bool bHasWorldImpact = false;
    bool bLiquidWorldImpact = false;
    bool bGlassWorldImpact = false;
    bool bGeomodImpactOriginalWorldSurface = false;
    bool bHasAuthoritativeGeomodImpactIdentity = false;
};
