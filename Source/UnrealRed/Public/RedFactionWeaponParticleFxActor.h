#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RedFactionImportTypes.h"
#include "Templates/Function.h"
#include "RedFactionWeaponParticleFxActor.generated.h"

class ARedFactionImportedLevelActor;
class APawn;
class UProceduralMeshComponent;
struct FRedFactionNativeEmitterClockSample;
enum class ERedFactionGraphicsPipeline : uint8;

struct FRedFactionWeaponParticleEmitterDefinition
{
    FString Name;
    FVector SourcePosition = FVector::ZeroVector;
    FVector SourceDirection = FVector(0.0, 0.0, 1.0);
    float DirectionRandomness = 1.0f;
    float MinimumVelocity = 0.0f;
    float MaximumVelocity = 0.0f;
    float SpawnRadius = 0.0f;
    float MinimumSpawnDelay = 0.0f;
    float MaximumSpawnDelay = 0.0f;
    float MinimumLifeSeconds = 0.1f;
    float MaximumLifeSeconds = 0.1f;
    float MinimumParticleRadius = 0.1f;
    float MaximumParticleRadius = 0.1f;
    float GrowthRate = 0.0f;
    float Acceleration = 0.0f;
    float GravityScale = 0.0f;
    float AgePercentToFinishVbm = 1.0f;
    FString BitmapName;
    FLinearColor StartColor = FLinearColor::White;
    FLinearColor DestinationColor = FLinearColor::White;
    float OnTimeSeconds = 1.0f;
    float OnTimeVarianceSeconds = 0.0f;
    float OffTimeSeconds = 1.0f;
    float OffTimeVarianceSeconds = 0.0f;
    uint8 Bounciness = 0;
    uint8 Stickiness = 0;
    uint8 Swirliness = 0;
    bool bImmediate = false;
    bool bContinuous = false;
    bool bDirectionDependent = false;
    bool bInitiallyOn = false;
    bool bAlternateStates = false;
    bool bDontMoveWithParent = false;
    bool bAccelerateWithParent = false;
    bool bColorChange = false;
    bool bGravity = false;
    bool bAccelerate = false;
    bool bCollide = false;
    bool bCollideLiquid = false;
    bool bCollideAndDie = false;
    bool bExplodeOnCollision = false;
    bool bGlow = false;
    bool bLoopBitmap = false;
    bool bHoldLastBitmapFrame = false;
    bool bNoDepthCheck = false;
    bool bRandomOrientation = false;
    bool bVelocityStretch = false;
    bool bWind = false;
};

enum class ERedFactionWeaponParticleEmissionMode : uint8
{
    Emitter,
    InlineVclip,
    ExplosionSparks
};

enum class ERedFactionEmitterInitializationStatus : uint8
{
    Ready,
    Unavailable,
    OwnerChanged
};

struct FRedFactionEmitterInitializationResult
{
    ERedFactionEmitterInitializationStatus Status = ERedFactionEmitterInitializationStatus::Unavailable;
    // A completed control phase must never be replayed after a late provider failure.
    bool bPhaseCompleted = false;
    FString Diagnostic;
};

struct FRedFactionWeaponParticleBitmapMetadata
{
    float FramesPerSecond = 0.0f;
    float AspectRatio = 1.0f;
    bool bDecoded = false;
};

struct FRedFactionWeaponParticleEmitterState
{
    FRedFactionWeaponParticleEmitterDefinition Definition;
    FRedFactionWeaponParticleBitmapMetadata BitmapMetadata;
    ERedFactionWeaponParticleEmissionMode EmissionMode = ERedFactionWeaponParticleEmissionMode::Emitter;
    FVector WorldSourceOffset = FVector::ZeroVector;
    FVector WorldSourceDirection = FVector::ZeroVector;
    // Dedicated emitters copy their authored RF frame at initialization.
    // Central/one-shot world snapshots are encoded by inverse C(X,-Z,Y),
    // with positions divided by 100; their global-space marker prevents a
    // second imported-level transform during initial room admission.
    // Direction is normalized there, before any immediate particle is made.
    FVector RuntimeSourcePosition = FVector::ZeroVector;
    FVector RuntimeSourceDirection = FVector::ZeroVector;
    // External owners retain controls independently of optional GPU actors.
    // The override maps converted RF model vectors (X,-Z,Y) into world space.
    FTransform ExternalParentFrame = FTransform::Identity;
    FVector ExternalParentVelocity = FVector::ZeroVector;
    int64 RuntimeLevelGeneration = -1;
    uint64 RuntimeLevelPublicationEpoch = 0;
    float Scale = 1.0f;
    float PrototypeParticleRadius = 0.0f;
    float PrototypeLifeSeconds = 0.0f;
    int32 SpawnDeadlineMilliseconds = -1;
    uint64 SpawnClockDomain = 0;
    float ProcessUntilAgeSeconds = TNumericLimits<float>::Max();
    float AlternateStateElapsedSeconds = 0.0f;
    float AlternateStateDurationSeconds = 1.0f;
    int32 SectionIndex = INDEX_NONE;
    int32 BitmapFrameCount = 1;
    int32 RoomIndex = INDEX_NONE;
    bool bRuntimeSourceFrameInitialized = false;
    bool bRuntimeSourcePositionIsWorldSpace = false;
    bool bOverrideParentFrame = false;
    bool bFollowSourceActor = false;
    bool bWorldAligned = false;
    bool bOverrideWorldSourcePosition = false;
    bool bOverrideWorldSourceDirection = false;
    bool bScaleSourcePosition = true;
    bool bScaleSpawnRadius = true;
    bool bScaleVelocity = true;
    bool bScaleLife = true;
    bool bScaleParticleRadius = true;
    bool bProcessPerFrame = true;
    bool bCanEmit = true;
};

struct FRedFactionWeaponParticle
{
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    FLinearColor StartColor = FLinearColor::White;
    FLinearColor DestinationColor = FLinearColor::White;
    FLinearColor CurrentColor = FLinearColor::White;
    float AgeSeconds = 0.0f;
    float LifeSeconds = 0.1f;
    float Radius = 10.0f;
    float BitmapAspectRatio = 1.0f;
    float GrowthRate = 0.0f;
    float Acceleration = 0.0f;
    float GravityScale = 0.0f;
    float RotationRadians = 0.0f;
    float Bounciness = 0.0f;
    float Stickiness = 0.0f;
    uint8 Swirliness = 0;
    int32 SectionIndex = INDEX_NONE;
    int32 BitmapFrameCount = 1;
    int32 RoomIndex = INDEX_NONE;
    float AgePercentToFinishVbm = 1.0f;
    bool bColorChange = false;
    bool bGravity = false;
    bool bAccelerate = false;
    bool bCollide = false;
    bool bLiquidEligible = false;
    bool bCollideAndDie = false;
    bool bExplodeOnCollision = false;
    bool bLoopBitmap = false;
    bool bHoldLastBitmapFrame = false;
    bool bVelocityStretch = false;
    bool bWind = false;
};

UCLASS(NotPlaceable, Transient)
class UNREALRED_API ARedFactionWeaponParticleFxActor : public AActor
{
    GENERATED_BODY()

public:
    ARedFactionWeaponParticleFxActor();

    virtual void Tick(float DeltaSeconds) override;

    bool ConfigureTrail(
        AActor* InSourceActor,
        ARedFactionImportedLevelActor* InLevelActor,
        const FString& EmitterName,
        FString& OutError);

    // An emitter that stands in the level. It lives as long as the level does.
    bool ConfigureLevelEmitter(
        ARedFactionImportedLevelActor* InLevelActor,
        const struct FRedFactionLevelParticleEmitter& Emitter,
        bool bEnabled,
        FString& OutError);
    bool SetLevelEmitterEnabled(bool bEnabled);
    static FRedFactionWeaponParticleEmitterDefinition MakeLevelEmitterDefinition(
        const struct FRedFactionLevelParticleEmitter& Emitter);

    bool ConfigureImpact(
        ARedFactionImportedLevelActor* InLevelActor,
        const TArray<FString>& ImpactVclipNames,
        const TArray<float>& ImpactVclipRadii,
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection,
        FString& OutError,
        bool bUseAuthoredInlineDirection = false,
        APawn* NativeSourceEntity = nullptr,
        int32 NativeSourceRoomIndex = INDEX_NONE);

    static bool SpawnImpact(
        UObject* WorldContextObject,
        AActor* Owner,
        APawn* Instigator,
        ARedFactionImportedLevelActor* InLevelActor,
        const FVector& ImpactLocation,
        const TArray<FString>& ImpactVclipNames,
        const TArray<float>& ImpactVclipRadii,
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection,
        FString& OutError,
        bool bUseAuthoredInlineDirection = false,
        APawn* NativeSourceEntity = nullptr,
        int32 NativeSourceRoomIndex = INDEX_NONE);

    static bool SpawnOneShotParticle(
        UObject* WorldContextObject,
        AActor* Owner,
        APawn* Instigator,
        ARedFactionImportedLevelActor* InLevelActor,
        const FVector& WorldLocation,
        const FString& BitmapName,
        float RadiusCentimeters,
        float LifeSeconds,
        const FLinearColor& Color,
        FString& OutError,
        bool bGlow = false);

    static bool ResolveImpactFoleySoundSets(
        UObject* WorldContextObject,
        const TArray<FString>& ImpactVclipNames,
        TArray<FString>& OutFoleySoundSetNames,
        FString& OutError);

    static bool ResolveImpactVclipDamagePerMeter(
        UObject* WorldContextObject,
        const FString& ImpactVclipName,
        float& OutDamagePerMeterRadius,
        FString& OutError);

    static bool ResolveImpactVclipParticleCount(
        UObject* WorldContextObject,
        const FString& ImpactVclipName,
        int32& OutParticleCount,
        FString& OutError);

    static void DestroyOwnedEffects(ARedFactionImportedLevelActor* InLevelActor);

    static bool LoadEmitterDefinition(
        UObject* WorldContextObject,
        const FString& EmitterName,
        FRedFactionWeaponParticleEmitterDefinition& OutDefinition,
        FString& OutError);
    static void InitializeExternalEmitterControl(
        FRedFactionWeaponParticleEmitterState& State,
        ARedFactionImportedLevelActor* InLevelActor,
        bool bEnabled,
        int32 SuppliedRoomIndex,
        const FVector* PreviousWorldPosition,
        FRandomStream& Stream,
        TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback);
    static FRedFactionEmitterInitializationResult TryInitializeExternalEmitterControl(
        FRedFactionWeaponParticleEmitterState& State,
        ARedFactionImportedLevelActor* InLevelActor,
        bool bEnabled,
        int32 SuppliedRoomIndex,
        const FVector* PreviousWorldPosition,
        FRandomStream& Stream,
        TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback,
        const TFunction<bool()>& IsCurrent = {},
        const FRedFactionNativeEmitterClockSample* PreparedClock = nullptr);
    static FRedFactionEmitterInitializationResult ProcessExternalEmitterControl(
        FRedFactionWeaponParticleEmitterState& State,
        bool bGloballyEnabled,
        float AgeSeconds,
        FRandomStream& Stream,
        int32 ParentRoomIndex,
        TFunctionRef<void(const FRedFactionWeaponParticleEmitterState&)> SpawnCallback,
        const UObject* ClockContext,
        const TFunction<bool()>& IsCurrent = {});
    // 4CDEE0 stores the supplied direction unchanged and commits a missing
    // spatial owner; unlike initialization it does not fall back to the old room.
    static void SetExternalEmitterFrame(
        FRedFactionWeaponParticleEmitterState& State,
        ARedFactionImportedLevelActor* InLevelActor,
        const FVector& ConvertedModelLocalCentimeters,
        const FVector& RawRFDirection);

    // Four section bindings only: authoritative initialization/processing stays
    // with the burn owner, even when this optional presentation cannot be made.
    bool ConfigureManualBurnPresentation(
        ARedFactionImportedLevelActor* InLevelActor,
        const FRedFactionWeaponParticleEmitterState* FourControls,
        FString& OutError);
    bool EmitManualBurnParticle(
        int32 EmitterIndex,
        const FRedFactionWeaponParticleEmitterState& Control,
        const FTransform& ParentModelToWorld,
        const FVector& ParentVelocity = FVector::ZeroVector);
    void AdvanceManualBurnParticles(float DeltaSeconds);
    void DetachManualBurnPresentation();

    void StopEmitting();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> ParticleMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> DirectVfxMeshComponent;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Destroyed() override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionWeaponParticleRuntimeMemoryReleaseTest;
    friend class FRedFactionWeaponParticleMaterialOnlyPipelineTransitionTest;
#endif

    void ReleaseRuntimeMemory();
    bool ConfigureOneShotParticle(
        ARedFactionImportedLevelActor* InLevelActor,
        const FString& BitmapName,
        float RadiusCentimeters,
        float LifeSeconds,
        const FLinearColor& Color,
        FString& OutError,
        bool bGlow = false);
    bool ApplyDirectVfxFrame(
        FString LogicalFileName,
        int32 FrameIndex,
        FString& OutError,
        TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride = {});
    void RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline GraphicsPipeline);
    int32 EnsureRenderSection(
        const FRedFactionWeaponParticleEmitterDefinition& Definition,
        int32& OutBitmapFrameCount,
        FRedFactionWeaponParticleBitmapMetadata* OutBitmapMetadata = nullptr,
        bool bRequireDecodedMetadata = false);
    FRedFactionEmitterInitializationResult InitializeEmitterState(
        int32 StateIndex,
        bool bEnabled,
        int32 SuppliedRoomIndex = INDEX_NONE,
        const FVector* PreviousSourcePosition = nullptr);
    FRedFactionEmitterInitializationResult ProcessEmitterState(int32 StateIndex);
    bool IsEmitterConfigurationCurrent(uint64 ExpectedSerial, const UWorld* ExpectedWorld) const;
    void SpawnParticle(const FRedFactionWeaponParticleEmitterState& State);
    void SpawnCollisionFragments(
        FRedFactionWeaponParticle& Parent,
        float IncomingNormalSpeed,
        const FVector& ResultNormal);
    void ResolveEmitterFrame(
        const FRedFactionWeaponParticleEmitterState& State,
        FVector& OutOrigin,
        FVector& OutForward,
        FVector& OutRight,
        FVector& OutUp) const;
    void UpdateParticles(float DeltaSeconds);
    void UpdateDirectVfx();
    void RebuildParticleMesh();
    // Unreal look: glowing particles light what is around them.
    void RequestGlowLight();
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);
    bool HasPendingEmission() const;
    float RandomRange(float Minimum, float Maximum);

    FString DirectVfxFileName;
    int32 DirectVfxFrameCount = 0;
    int32 DirectVfxCurrentFrameIndex = INDEX_NONE;
    float DirectVfxFramesPerSecond = 0.0f;
    float DirectVfxDurationSeconds = 0.0f;

    TWeakObjectPtr<AActor> SourceActor;
    TWeakObjectPtr<ARedFactionImportedLevelActor> LevelActor;
    int64 WindLevelGeneration = -1;
    TArray<FRedFactionWeaponParticleEmitterState> EmitterStates;
    TArray<FRedFactionWeaponParticle> Particles;
    TArray<FRedFactionMeshSection> RenderSections;
    TArray<FRedFactionMeshSection> DirectVfxVisualSections;
    TMap<FString, int32> SectionIndexByTexture;
    TMap<FString, int32> SectionFrameCountByTexture;
    TMap<FString, FRedFactionWeaponParticleBitmapMetadata> SectionBitmapMetadataByTexture;
    FDelegateHandle GraphicsPipelineChangedHandle;
    FRandomStream RandomStream;
    FVector EffectForward = FVector::ForwardVector;
    FVector EffectRight = FVector::RightVector;
    FVector EffectUp = FVector::UpVector;
    float EffectAgeSeconds = 0.0f;
    uint64 EmitterConfigurationSerial = 0;
    FString EmitterClockDiagnostic;
    bool bConfigured = false;
    bool bEmitterTickInProgress = false;
    bool bTrailEffect = false;
    bool bLevelEmitter = false;
    bool bManualBurnPresentation = false;
    bool bBurnPresentationBound = false;
    uint64 ManualBurnPublicationEpoch = 0;
};
