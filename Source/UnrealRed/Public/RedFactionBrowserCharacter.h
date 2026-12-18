#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "RedFactionAIPipeline.h"
#include "RedFactionOriginalAIGoto.h"
#include "RedFactionMultiplayerBotSkill.h"
#include "RedFactionImportTypes.h"
#include "ProceduralMeshComponent.h"

#include <initializer_list>

#include "RedFactionTriggerGeometry.h"
#include "RedFactionShadowReceiverState.h"
#include "RedFactionBrowserCharacter.generated.h"

class UCameraComponent;
class UAudioComponent;
class UCapsuleComponent;
class UPhysicsConstraintComponent;
class UProceduralMeshComponent;
class USoundWaveProcedural;
class URedFactionBurnWorldSubsystem;
class ARedFactionClutterDebrisActor;
class ARedFactionGlassShardActor;
class ARedFactionImportedLevelActor;
class ARedFactionWeaponProjectileActor;
class ARedFactionWeaponPickupActor;
struct FRedFactionAltAIShotPlan;
struct FRedFactionVirtualFileSourceIdentity;
struct FRedFactionCharacterCollisionSphereBindings;
struct FRedFactionCharacterClassPose;
struct FRedFactionCharacterPhysicalSphereOwner;
namespace RedFactionOriginalPhysicalSpheres { struct FClassInputs; struct FBodySphere; }
struct FRedFactionCharacterNativeFacingOwner;
struct FRedFactionCharacterNativeCommonProtectionOwner;
struct FRedFactionCharacterNativeClassProtectionSeed;
struct FRedFactionNativeConstructorRoomReceipt;
namespace RedFactionOriginalFacing
{
    struct FState; struct FConstructInputs; struct FFrameInputs; struct FViewSnapshot; struct FResult;
    struct FBodySnapshot; struct FContact; struct FEffectResult; struct FMutation;
    enum class EStatus : uint8;
}
struct FRedFactionSelectedWeaponDropSelection;
struct FRedFactionSelectedWeaponDropResources;
struct FRedFactionSelectedWeaponDropResourceSnapshot;
struct FRedFactionOriginalMovementModeSnapshot;
struct FRedFactionNativeWeaponRuntimeDefinition;
struct FRedFactionNativeItemPickupRequest;
struct FRedFactionNativeItemPickupResult;
struct FRedFactionOriginalItemResourceSnapshot;
struct FRedFactionSpeechEntityToken;
struct FRedFactionSpeechCadenceState;
struct FRedFactionSpeechCadenceRequest;
struct FRedFactionSpeechResult;
struct FRedFactionEntitySpeechResourceSnapshot;
struct FRedFactionOriginalAIAlarmResult;
enum class ERedFactionSelectedWeaponDropAccess : uint8;
enum class ERedFactionOriginalAIRouteResult : uint8;
struct FRedFactionBurnSubject;
struct FRedFactionSelectedWeaponDropResult;
enum class ERedFactionGraphicsPipeline : uint8;
namespace RedFactionNativeInventory { struct FState; }

// Host admission status, separate from native clock/value availability.
enum class ERedFactionOriginalAIImportedBirthOutcome : uint8
{
    Prepared,
    Ready,
    ConstructorTimeUnavailable,
    OwnerUnavailable,
    OwnerChanged,
};

// Identifies the exact projected-shadow receiver geometry owned by a character.
// Vertex alpha is intentionally excluded so distance fading can update the
// existing section without repeating UnrealGeo clipping and triangulation.
struct FRedFactionOriginalProjectedShadowGeometryKey
{
    TWeakObjectPtr<ARedFactionImportedLevelActor> LevelActor;
    FVector SourceEntityRoot = FVector::ZeroVector;
    FVector ProjectorAxisX = FVector::ForwardVector;
    FTransform CharacterTransform = FTransform::Identity;
    FTransform ReceiverTransform = FTransform::Identity;
    TArray<FRedFactionShadowReceiverState> MovingReceivers;
    float SourceRadiusCentimeters = 0.0f;
    float UpwardExtentRadii = 0.0f;
    float DownwardExtentRadii = 0.0f;
    int64 TopologyGeneration = 0;
    int64 TopologyHash = 0;
    bool bValid = false;

    void Reset()
    {
        *this = FRedFactionOriginalProjectedShadowGeometryKey();
    }
};

struct FRedFactionMeshSectionMorphBinding
{
    TArray<int32> RepresentativeVertexIndices;
};

using FRedFactionSharedMeshAsset = TSharedPtr<const FRedFactionMeshAsset, ESPMode::ThreadSafe>;
using FRedFactionSharedAnimationAsset = TSharedPtr<const FRedFactionAnimationAsset, ESPMode::ThreadSafe>;
using FRedFactionSharedAnimationMap = TMap<FString, FRedFactionSharedAnimationAsset>;

enum class ERedFactionWeaponImpactMode : uint8
{
    Hitscan = 0,
    ExplosiveSphere = 1,
    MeleeStrike = 2,
    TimedExplosiveProjectile = 3,
};

// Weapon delivery and GeoMod excavation are independent in RF. Most weapons
// hit the world without submitting any terrain operation.
enum class ERedFactionWeaponGeomodMode : uint8
{
    None = 0,
    HoleyCavity,
    DrillerTunnel,
};

enum class ERedFactionDecodedDamageDelivery : uint8
{
    Generic = 0,
    DirectImpact,
    RadialExplosion,
};

enum class ERedFactionDecodedDamageBypassReason : uint8
{
    None = 0,
    CatastrophicPhysicsSpeed,
    ContinuousDamageEvent,
};

struct FRedFactionDecodedDamageContext
{
    // Server-local firing-body identity, preserved through projectile and
    // queued radial damage even after its weak pointer no longer resolves.
    TWeakObjectPtr<AActor> SourceBodyIdentity;
    ERedFactionDecodedDamageDelivery Delivery = ERedFactionDecodedDamageDelivery::Generic;
    FVector WorldPoint = FVector::ZeroVector;
    FVector WorldDirection = FVector::ZeroVector;
    FString WeaponName;
    // RF weapon $Flags2: multi_mesh_collide bypasses the retail multiplayer
    // bounding-box hit-region approximation and uses animated mesh spheres.
    bool bMultiMeshCollide = false;
    // Explicit native fire-dispatch context. Self damage remains anonymous;
    // spread names the burning body and uses the transient0x2000 admission bit.
    bool bNativeBurnSpread = false;
    bool bNativeBurnForced = false;
    bool bNativeBurnSelf = false;

    static FRedFactionDecodedDamageContext DirectImpact(
        const FVector& ImpactPoint,
        const FString& InWeaponName = FString(),
        const FVector& InWorldDirection = FVector::ZeroVector,
        const bool bInMultiMeshCollide = false)
    {
        FRedFactionDecodedDamageContext Context;
        Context.Delivery = ERedFactionDecodedDamageDelivery::DirectImpact;
        Context.WorldPoint = ImpactPoint;
        Context.WorldDirection = InWorldDirection;
        Context.WeaponName = InWeaponName;
        Context.bMultiMeshCollide = bInMultiMeshCollide;
        return Context;
    }

    static FRedFactionDecodedDamageContext RadialExplosion(const FVector& ExplosionOrigin)
    {
        FRedFactionDecodedDamageContext Context;
        Context.Delivery = ERedFactionDecodedDamageDelivery::RadialExplosion;
        Context.WorldPoint = ExplosionOrigin;
        return Context;
    }

    static FRedFactionDecodedDamageContext CatastrophicPhysicsSpeedKill(
        const FVector& DamagePoint = FVector::ZeroVector)
    {
        FRedFactionDecodedDamageContext Context;
        Context.WorldPoint = DamagePoint;
        Context.BypassReason =
            ERedFactionDecodedDamageBypassReason::CatastrophicPhysicsSpeed;
        return Context;
    }

    static FRedFactionDecodedDamageContext ContinuousDamageEvent(
        const FVector& DamagePoint = FVector::ZeroVector)
    {
        FRedFactionDecodedDamageContext Context;
        Context.WorldPoint = DamagePoint;
        Context.BypassReason =
            ERedFactionDecodedDamageBypassReason::ContinuousDamageEvent;
        return Context;
    }

    bool BypassesCommonDamageAdmission() const
    {
        return BypassReason != ERedFactionDecodedDamageBypassReason::None;
    }

    ERedFactionDecodedDamageBypassReason GetBypassReason() const
    {
        return BypassReason;
    }

private:
    // RF's final dispatch flag is not a general weapon option. Keeping it
    // private prevents ordinary damage producers from opting out of protection.
    ERedFactionDecodedDamageBypassReason BypassReason =
        ERedFactionDecodedDamageBypassReason::None;
};

struct FRedFactionOwnedWeapon
{
    //Native mode uses a fixed64-record array; this is the actual weapon ID,
    //not a name lookup or a second ammunition owner.
    int32 NativeWeaponIndex = INDEX_NONE;
    int32 NativeAmmoIndex = INDEX_NONE;
    TSharedPtr<const FRedFactionNativeWeaponRuntimeDefinition> NativeDefinition;
    FString WeaponName;
    FString ItemClassName;
    FString MeshFileName;
    FString FirstPersonMeshFileName;
    FString AmmoFor;
    FString AmmoType;
    int32 AmmoCount = 0;
    int32 LoadedAmmo = 0;
    int32 PickupCount = 0;
    // RF keeps ownership bytes separate from retained clip/reserve slots.
    // Clearing ownership never deletes this record or its loaded ammunition.
    bool bInventoryOwned = true;
    // RF can own internal weapon records that never appear in the player
    // cycle, notably the Machine Pistol's alternate magazine configuration.
    bool bVisibleInWeaponCycle = true;
};

struct FRedFactionDroppedWeaponPickup
{
    FString WeaponName;
    FString ItemClassName;
    FString MeshFileName;
    int32 PickupCount = 0;
    FTransform SpawnTransform = FTransform::Identity;
    bool bMultiplayerRules = false;
    // Consumed by the exact decoded item constructor; compatibility drops
    // retain their existing policy with this default zero value.
    uint32 NativeConstructorFlags = 0;
    TSharedPtr<const FRedFactionVirtualFileSourceIdentity> NativeExpectedSource;
    TSharedPtr<const FRedFactionOriginalItemResourceSnapshot, ESPMode::ThreadSafe> NativeItems;
    int32 NativeItemDefinitionIndex = INDEX_NONE;

    bool IsValid() const
    {
        if (NativeItems.IsValid()) return NativeItemDefinitionIndex >= 0 && PickupCount > 0 && !SpawnTransform.ContainsNaN();
        return !WeaponName.IsEmpty() &&
            !ItemClassName.IsEmpty() &&
            PickupCount > 0 &&
            !SpawnTransform.ContainsNaN();
    }
};

USTRUCT()
struct FRedFactionReplicatedWeaponInventoryEntry
{
    GENERATED_BODY()

    UPROPERTY()
    int32 NativeWeaponIndex = INDEX_NONE;

    UPROPERTY()
    int32 NativeAmmoIndex = INDEX_NONE;

    UPROPERTY()
    FString WeaponName;

    UPROPERTY()
    FString ItemClassName;

    UPROPERTY()
    FString MeshFileName;

    UPROPERTY()
    FString FirstPersonMeshFileName;

    UPROPERTY()
    FString AmmoFor;

    UPROPERTY()
    FString AmmoType;

    UPROPERTY()
    FString AmmoPoolKey;

    UPROPERTY()
    int32 ReserveAmmo = 0;

    UPROPERTY()
    int32 LoadedAmmo = 0;

    UPROPERTY()
    bool bInventoryOwned = true;

    UPROPERTY()
    bool bVisibleInWeaponCycle = true;
};

USTRUCT()
struct FRedFactionWeaponHoldingPresentationState
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    double ServerStartTimeSeconds = -1.0;

    UPROPERTY()
    FString WeaponName;

    UPROPERTY()
    FString BodyActionKey;

    UPROPERTY()
    bool bHoldLastFrame = false;
};

USTRUCT()
struct FRedFactionContinuousWeaponPresentationState
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    double ServerStartTimeSeconds = -1.0;

    UPROPERTY()
    FString WeaponName;

    UPROPERTY()
    bool bActive = false;

    UPROPERTY()
    bool bAltFire = false;
};

USTRUCT()
struct FRedFactionBurstWeaponPresentationState
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    double ServerStartTimeSeconds = -1.0;

    UPROPERTY()
    FString WeaponName;

    UPROPERTY()
    bool bAltFire = false;
};

USTRUCT()
struct FRedFactionCharacterCombatSnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    bool bNativeInventory = false;

    UPROPERTY()
    FString NativeInventoryRegistryFingerprint;

    UPROPERTY()
    TArray<int32> NativeReserveAmmo;

    UPROPERTY()
    uint32 Revision = 0;

    UPROPERTY()
    float CurrentLife = 0.0f;

    UPROPERTY()
    float MaximumLife = 0.0f;

    UPROPERTY()
    float CurrentArmor = 0.0f;

    UPROPERTY()
    float MaximumArmor = 0.0f;

    UPROPERTY()
    double CombatDeathTimeSeconds = -1.0;

    UPROPERTY()
    double DeathFinalizationTimeSeconds = -1.0;

    UPROPERTY()
    double SpawnProtectionEndServerTimeSeconds = 0.0;

    UPROPERTY()
    double NextPrimaryFireAllowedTimeSeconds = 0.0;

    UPROPERTY()
    double NextAltFireAllowedTimeSeconds = 0.0;

    UPROPERTY()
    FString DeathActionKey;

    UPROPERTY()
    FString CorpseActionKey;

    UPROPERTY()
    FString CorpseActionFileName;

    UPROPERTY()
    int32 CorpsePoseClass = 2;

    UPROPERTY()
    FString EquippedWeaponName;

    UPROPERTY()
    int32 EquippedWeaponIndex = INDEX_NONE;

    // Native selected IDs are weapons.tbl ordinals, independent of owned
    // inventory-record indices. A valid selection can refer to an unowned ID.
    UPROPERTY()
    int32 NativeSelectedPrimaryWeaponIndex = INDEX_NONE;

    UPROPERTY()
    bool bNativeSelectedPrimaryWeaponAvailable = false;

    UPROPERTY()
    int32 NativeSelectedSecondaryWeaponIndex = INDEX_NONE;

    UPROPERTY()
    FString NativeSelectedSecondaryWeaponName;

    UPROPERTY()
    bool bNativeSelectedSecondaryWeaponAvailable = false;

    UPROPERTY()
    int32 ReloadWeaponIndex = INDEX_NONE;

    UPROPERTY()
    int32 PendingReloadLoadedAmmo = 0;

    UPROPERTY()
    int32 PendingReloadReserveAmmo = 0;

    UPROPERTY()
    double WeaponReloadCompletionTimeSeconds = 0.0;

    UPROPERTY()
    double WeaponReloadZeroDrainTimeSeconds = 0.0;

    UPROPERTY()
    TArray<FRedFactionReplicatedWeaponInventoryEntry> OwnedWeapons;

    UPROPERTY()
    bool bLifeInitialized = false;

    UPROPERTY()
    bool bArmorInitialized = false;

    UPROPERTY()
    bool bCombatDead = false;

    UPROPERTY()
    bool bDeathPresentationFinalized = false;

    UPROPERTY()
    bool bDeathPresentationHidden = false;

    UPROPERTY()
    bool bUseMultiplayerWeaponRules = false;

    UPROPERTY()
    bool bMachinePistolSpecialModeActive = false;

    UPROPERTY()
    uint8 SuccessfulDrillerGeomodContactCount = 0;

    UPROPERTY()
    TArray<FString> ActiveSilencedWeaponKeys;

    UPROPERTY()
    FRedFactionWeaponHoldingPresentationState WeaponHoldingPresentation;

    UPROPERTY()
    FRedFactionContinuousWeaponPresentationState ContinuousWeaponPresentation;

    UPROPERTY()
    FRedFactionBurstWeaponPresentationState BurstWeaponPresentation;

    UPROPERTY()
    uint32 HUDScreenTintSequence = 0;

    UPROPERTY()
    FColor HUDScreenTintColor = FColor::Black;

    UPROPERTY()
    uint8 HUDScreenTintInitialAlpha = 0;
};

USTRUCT()
struct FRedFactionRespawnPresentationSnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<ARedFactionImportedLevelActor> LevelActor = nullptr;

    UPROPERTY()
    int64 LevelGeneration = 0;

    UPROPERTY()
    uint32 EntityIdentity = 0;

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    double ServerWorldTimeSeconds = 0.0;

    UPROPERTY()
    bool bTriggered = false;
};

USTRUCT()
struct FRedFactionCorpsePresentationSnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    uint32 Sequence = 0;

    UPROPERTY()
    double ServerDeathTimeSeconds = 0.0;

    UPROPERTY()
    double RetirementStartServerTimeSeconds = -1.0;

    // Unreal-pipeline ragdolls are presentation-only physics, but every peer
    // starts them with the same authoritative death momentum.
    UPROPERTY()
    FVector RagdollInitialLinearVelocity = FVector::ZeroVector;

    // Later impacts are presentation-only for ordinary RF damage types, but
    // Unreal ragdolls still need the same physical shove on every peer.
    UPROPERTY()
    uint32 RagdollImpulseSequence = 0;

    UPROPERTY()
    FVector RagdollImpulseWorldPoint = FVector::ZeroVector;

    UPROPERTY()
    FVector RagdollImpulseWorldDirection = FVector::ZeroVector;

    UPROPERTY()
    float RagdollImpulseStrength = 0.0f;

    UPROPERTY()
    bool bRagdollImpulseRadial = false;

    UPROPERTY()
    FString DeathActionKey;

    UPROPERTY()
    FString CorpseActionKey;

    UPROPERTY()
    FString CorpseActionFileName;

    UPROPERTY()
    FString CorpseDropActionFileName;

    UPROPERTY()
    FString CorpseMeshFileName;

    UPROPERTY()
    FString CorpseCarryActionFileName;

    UPROPERTY()
    TObjectPtr<ARedFactionImportedLevelActor> DeathEffectLevelActor = nullptr;

    UPROPERTY()
    FString DeathExplosionVclipName;

    UPROPERTY()
    float DeathExplosionRadiusCentimeters = 0.0f;

    UPROPERTY()
    FVector DeathExplosionWorldLocation = FVector::ZeroVector;

    UPROPERTY()
    FString DeathDebrisFilename;

    UPROPERTY()
    int64 DeathDebrisSeed = 0;

    UPROPERTY()
    int32 CorpsePoseClass = 2;

    UPROPERTY()
    int32 CharacterIndex = INDEX_NONE;

    UPROPERTY()
    bool bRetained = false;

    // Host receipt of native deferred removal; independent of the fade clock.
    UPROPERTY()
    bool bLogicalRemovalCommitted = false;

    // Exact source prefix observation, independent of early visual ragdolls.
    UPROPERTY()
    bool bSourceDeathFinalizedAtHandoff = false;

    UPROPERTY()
    bool bSourceHiddenAtHandoff = false;

    UPROPERTY()
    bool bDedicatedType7 = false;

    UPROPERTY()
    bool bDeathExplosionTriggered = false;
};

enum class ERedFactionFpgunActionRoute : uint8
{
    DirectV3m,
    Type2CharacterInstance,
};

struct FRedFactionFpgunActionRecord
{
    FString ActionKey;
    int32 StartTimeTicks = 0;
    int32 EndTimeTicks = 0;
    int32 CurrentTimeTicks = 0;
    float MixPercent = 0.0f;
    ERedFactionFpgunActionRoute Route = ERedFactionFpgunActionRoute::DirectV3m;
    bool bFrozenAtEnd = false;
};

struct FRedFactionWeaponRuntimeProfile
{
    FString WeaponName;
    FString ItemClassName;
    FString AmmoFor;
    FString AmmoType;
    FString DamageTypeName;
    FString MeshFileName;
    FString ProjectileMeshFileName;
    ERedFactionWeaponImpactMode ImpactMode = ERedFactionWeaponImpactMode::Hitscan;
    ERedFactionWeaponGeomodMode GeomodMode = ERedFactionWeaponGeomodMode::None;
    float Radius = 280.0f;
    // RF keeps blast damage and GeoMod excavation as independent radii.
    float GeomodRadius = 0.0f;
    float StepDistance = 145.0f;
    int32 MaxSteps = 4;
    float ImpulseStrength = 2200.0f;
    bool bConsumesAmmo = true;
    // RF.exe gates alternate launch through the authored alt_fire flag. Other
    // alternate modes (zoom/custom/detonator) are not projectile launches.
    bool bSupportsAltFire = true;
    bool bAltZoom = false;
    // RF's Rocket Launcher uses alt_lock rather than the generic $Homing path.
    bool bAltLock = false;
    bool bInfrared = false;
    // Rail Driver's has_scanner flag is authored in $Flags2 and owns the
    // alternate press instead of launching an alternate projectile.
    bool bHasScanner = false;
    bool bAltCustomMode = false;
    bool bCustomModeActive = false;
    bool bRemoteCharge = false;
    bool bRemoteChargeDetonator = false;
    bool bPrimaryContinuousFire = false;
    bool bAltContinuousFire = false;
    bool bPrimaryBurstFire = false;
    bool bAltBurstFire = false;
    bool bSemiAutomatic = false;
    int32 PrimaryAmmoCost = 1;
    int32 AltAmmoCost = 1;
    int32 ClipSize = 0;
    float ClipDrainTimeSeconds = 0.0f;
    float ReloadZeroDrainSeconds = 0.0f;
    bool bUsesRetailTimedClipDrain = false;
    float PrimaryCooldownSeconds = 0.12f;
    float AltCooldownSeconds = 0.20f;
    FString StartSoundSet;
    float StartDelaySeconds = 0.0f;
    FString StopSoundSet;
    // Selected primary/alternate $Launch foley set for this mode.
    FString LaunchSoundSet;
    FString SilentLaunchSoundSet;
    FString SilencerMeshFileName;
    FString CustomStartSoundSet;
    FString CustomLeaveSoundSet;
    int32 BurstCount = 0;
    float BurstDelaySeconds = 0.0f;
    FString BurstLaunchSoundFileName;
    float BurstLaunchSoundMinimumDistance = 0.0f;
    float BurstLaunchSoundVolume = 1.0f;
    FString HUDReticleFileName;
    FString HUDZoomedReticleFileName;
    FString HUDLockedReticleFileName;
    FString ZoomSoundFileName;
    float ZoomSoundMinimumDistance = 0.0f;
    float ZoomSoundVolume = 1.0f;
    FString FlySoundFileName;
    float FlySoundMinimumDistance = 0.0f;
    float FlySoundVolume = 1.0f;
    TMap<FString, FString> ImpactSoundSetNamesByMaterial;
    TArray<FString> ImpactVclipNames;
    TArray<float> ImpactVclipRadii;
    FString ScorchBitmapName;
    FVector ScorchSize = FVector::ZeroVector;
    FString GlassDecalBitmapName;
    FVector GlassDecalSize = FVector::ZeroVector;
    bool bPiercing = false;
    bool bPiercesAll = false;
    bool bMultiMeshCollide = false;
    bool bUseMultiplayerRules = false;
    float MultiBoundingBoxSizeFactor = 1.0f;
    float PiercingPower = 0.0f;
    float RicochetAngleDegrees = 180.0f;
    float RicochetCosineThreshold = -1.0f;
    FString RicochetBitmapName;
    FVector RicochetSize = FVector::ZeroVector;
    FString TrailEmitterName;
    bool bProjectileGlow = false;
    // RF weapon $Flags bits 0x8/0x10. The Original projectile-light pass
    // consumes these independently of the Unreal compatibility light.
    bool bProjectileGlowFlickers = false;
    bool bProjectileGlowUsesThrusterCurve = false;
    float ProjectileGlowInnerRadius = 0.0f;
    float ProjectileGlowOuterRadius = 0.0f;
    float ProjectileGlowBrightness = 0.0f;
    FLinearColor ProjectileGlowColor = FLinearColor::White;
    float ProjectileThrustLifetimeSeconds = 0.0f;
    float ProjectileCollisionRadius = 0.0f;
    float ProjectileSpeed = 0.0f;
    float ProjectileLifetimeSeconds = 0.0f;
    float Damage = 0.0f;
    float DrillTimeSeconds = 0.0f;
    float DrillRange = 0.0f;
    float DrillCharge = 0.0f;
    FString GeomodSoundSet;
    float AIDamageScale = 1.0f;
    float AIAttackRange = 0.0f;
    int32 ProjectileCount = 1;
    float SpreadDegrees = 0.0f;
    float AISpreadDegrees = 0.0f;
    bool bProjectileUsesGravity = false;
    bool bProjectileBounces = false;
    bool bProjectileExplodesOnImpact = false;
    bool bProjectileSticks = false;
    bool bSpawnProjectileFromViewpoint = false;
    bool bProjectileCollidesWithWorld = true;
    bool bProjectileHoming = false;
    bool bProjectileHomingRequiresUnderwaterTargets = false;
    float ProjectileHomingTurnTime = 0.0f;
    float ProjectileHomingViewConeDegrees = 0.0f;
    float ProjectileHomingScanRange = 0.0f;
    float ProjectileHomingWakeupTimeSeconds = 0.0f;
};

struct FRedFactionHUDWeaponAmmoSnapshot
{
    bool bNativeAmmoIdentity = false;
    FString AmmoIconFileName;
    FString WeaponName;
    FString AmmoType;
    int32 LoadedAmmo = 0;
    int32 ReserveAmmo = 0;
    int32 MaximumAmmo = 0;
    int32 ClipSize = 0;
    bool bValid = false;
};

struct FRedFactionHUDStatusSnapshot
{
    bool bNativeAmmoIdentity = false;
    FString AmmoIconFileName;
    float CurrentLife = 0.0f;
    float MaximumLife = 0.0f;
    float CurrentArmor = 0.0f;
    float MaximumArmor = 0.0f;
    FString WeaponName;
    FString AmmoType;
    int32 LoadedAmmo = 0;
    int32 ReserveAmmo = 0;
    int32 MaximumAmmo = 0;
    int32 ClipSize = 0;
    bool bConsumesAmmo = false;
    bool bUsesPowerBar = false;
    bool bUseMultiplayerWeaponRules = false;
    bool bHasMachinePistolPair = false;
    FRedFactionHUDWeaponAmmoSnapshot MachinePistolBaseAmmo;
    FRedFactionHUDWeaponAmmoSnapshot MachinePistolSpecialAmmo;
    float DirectionalDamageAlpha[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    FColor ScreenTintColor = FColor::Black;
    int32 ScreenTintAlpha = 0;
};

struct FRedFactionWeaponSelectorEntry
{
    FString WeaponName;
    FString DisplayName;
    FString IconFileName;
    int32 WeaponCategory = INDEX_NONE;
    int32 PreferencePosition = INDEX_NONE;
    int32 CategoryRow = INDEX_NONE;
    bool bUsable = false;
    bool bSelected = false;
};

struct FRedFactionWeaponSelectorSnapshot
{
    TArray<FRedFactionWeaponSelectorEntry> Entries;
    FString SelectedDisplayName;
    int32 SelectedWeaponCategory = INDEX_NONE;
    float RemainingSeconds = 0.0f;
    bool bOpen = false;
};

USTRUCT(BlueprintType)
struct FRedFactionCharacterMetadata
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CharacterName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RequestedCharacterIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 ResolvedCharacterIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FallbackFromCharacterIndex = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bUsedFallbackCharacter = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bPreviewEnemy = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bAmbientEntityClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bWaterOnlyEntityClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bCustomCorpseEntityClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHumanoidEntityClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSentientEntityClass = false;

    // RF EntityInfo+0x94 is selected from the original class filename:
    // .vcm=2, .vfx=3, otherwise1. Loading a decoded format alias cannot change it.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 NativeEntityModelKind = 1;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AuthoredMeshFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString NativeEntityClassName;

    // Exact entity.tbl $Movemode, independent of class/animation aliases.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString NativeMoveModeName;

    //423760 class source value/cosine. Absent in a partial table is unknown;
    //this metadata is not the mutable native Entity+840 runtime field.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeFieldOfViewDegrees = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeFieldOfViewDotThreshold = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeFieldOfView = false;

    // Gameplay class $Persona -> the source-order personas.tbl registry.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString NativePersonaName;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 NativePersonaIndex = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativePersonaResolved = false;

    // RF class +0x50/+0x54/+0x58/+0x5C, without host speed conversion.
    // Partial legacy documents keep mandatory-field presence false so the
    // strict movement owner can decline them without inventing a speed.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeMaximumVelocityRF = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeSlowFactor = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeFastFactor = 1.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeAccelerationRF = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeMaximumVelocity = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeAcceleration = false;

    // Exact class $Flags token "walk", native gameplay class bit1.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativeWalkClass = false;

    // Unscaled table float used by4033C0, before the legacy cm conversion.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float NativeMovementRadiusRF = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativeAIFighterClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativeAIAPCClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativeAIJeepClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativeAILinkedEyeClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CorpseMeshFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNanoShieldEntityClass = false;

    // Native ignore_fire suppresses the successful ignition's AI panic request;
    // it does not make allocation or fire damage immune.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bIgnoreFireEntityClass = false;

    // Exact gameplay class $Flags2 bit0x20, separate from runtime entity+814.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bNativeDroolsSlimeClass = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ClassMaximumLife = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeClassMaximumLife = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ClassMaximumArmor = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeClassMaximumArmor = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CorpseCustomStateActionFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CorpseDropActionFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString CorpseCarryActionFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LastDeathActionSlot = INDEX_NONE;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LastCorpsePoseClass = 2;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LastDeathActionKey;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LastDeathActionFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bLastDeathActionUsedCustomCorpse = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LastCorpseActionKey;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LastCorpseActionFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString EntityType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString WeaponArchetypeEntityType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString DefaultPrimaryWeaponName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimEntityType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString MeshEntityType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimationSourceEntityType;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString MeshFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float CollisionRadius = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float MovementRadius = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float MaximumRotationalVelocityRadiansPerSecond = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float RotationalAccelerationRadiansPerSecondSquared = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeMaximumRotationalVelocity = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasNativeRotationalAcceleration = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MeshBoneCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MeshCollisionSphereCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MeshPropPointCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MeshSectionCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 DeclaredSubmeshCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LoadedStateAnimationCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LoadedActionAnimationCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 WeaponStateOverrideCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 WeaponActionOverrideCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AuthoredWeaponSpecificSpineAdjustmentCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bHasAuthoredWeaponSpecificSpineAdjustment = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float AuthoredWeaponSpecificSpineAdjustment = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString WeaponSpecificSpineAdjustmentSourceEntity;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBindPoseUsesLocalSpace = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float BindPoseModelSpaceScore = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float BindPoseLocalSpaceScore = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bBindPoseUsesInvertedRotations = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float BindPoseNormalRotationScore = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float BindPoseInvertedRotationScore = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimationPlaybackProfile;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimationPositionInterpretation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AnimationPositionPerBoneOverrideCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimationPositionPerBoneOverrides;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimationRotationInterpretation;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AnimationRotationPerBoneOverrideCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString AnimationRotationPerBoneOverrides;
};

UCLASS()
class UNREALRED_API ARedFactionBrowserCharacter : public ACharacter
{
    GENERATED_BODY()

public:
    ARedFactionBrowserCharacter();

    UFUNCTION(BlueprintCallable, Category="Red Faction|Weapon")
    bool AcquireWeaponPickup(const FString& WeaponName, const FString& ItemClassName, const FString& MeshFileName, int32 PickupCount, FString& OutError);
    bool UsesDecodedNativeWeaponInventory() const { return bNativeInventoryMode; }
    FRedFactionNativeItemPickupResult ApplyDecodedNativeItemPickup(ARedFactionWeaponPickupActor* Pickup);
    bool ApplyDecodedOriginalAIAlarmActivation(FString& OutError);

    bool IsEligibleForAltAIWeaponRecovery() const;
    ARedFactionImportedLevelActor* GetAltAIWeaponRecoveryLevel() const;
    bool TryEvaluateAltAIWeaponRecovery(const FString& WeaponName, const FString& ItemClassName,
        int32 PickupCount, float& OutUtilityGain) const;
    bool AcquireAltAIRecoveredWeapon(const FString& WeaponName, const FString& ItemClassName,
        const FString& MeshFileName, int32 PickupCount, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Player")
    bool AcquireLifePickup(int32 PickupCount, FString& OutError);

    UFUNCTION(BlueprintCallable, Category="Red Faction|Player")
    bool AcquireArmorRepairPickup(int32 PickupCount, FString& OutError);

    bool ApplyWeaponLoadout(
        const FString& PrimaryWeapon,
        const FString& SecondaryWeapon,
        const FString& ItemDrop,
        FString& OutError,
        const FString& WeaponArchetypeEntityType = FString(),
        int32 SerializedEntityOrdinal = INDEX_NONE);
    void SetMultiplayerRules(bool bUseMultiplayerRules);
    void SetMultiplayerFallDamageEnabled(bool bEnabled);
    void SetWeaponMultiplayerRules(bool bUseMultiplayerRules);
    bool IsCombatDead() const
    {
        return bCombatDead || (!bNativeInventoryMode && bLifeInitialized && CurrentLife <= 0.0f);
    }
    float GetCombatHealthFraction() const
    {
        return bLifeInitialized && MaximumLife > KINDA_SMALL_NUMBER
            ? FMath::Clamp(CurrentLife / MaximumLife, 0.0f, 1.0f)
            : 1.0f;
    }
    bool IsEligibleRetailHomingTarget(bool bRequireUnderwater) const;
    bool GetDecodedBurnSubject(FRedFactionBurnSubject& OutSubject) const;
    void SetDecodedBurnPlayerBodyRegistration(bool bPlayerFlag, bool bPlayerRecord);
    void SetDecodedBurnPostDamageDeathSlot(int32 DeathSlot);
    bool ApplyDecodedBurnIgnition(bool bRunPanic, float NativeDurationSeconds);
    bool ApplyDecodedBurnSpreadArmorReaction(AActor* Source, float NativeDurationSeconds);
    ARedFactionImportedLevelActor* GetDecodedBurnLevelActor() const;
    static bool ResolveDecodedBurnFoley(UObject* WorldContextObject,
        FRandomStream& Random, FString& OutFileName, float& OutMinimumDistance,
        float& OutVolume, bool& bOutLooping, FString& OutError);
    TWeakObjectPtr<AActor> GetDecodedDeathSourceIdentity() const
    {
        return DecodedDeathSourceIdentity;
    }
    bool FindDecodedBurnPrimaryBone(const FString& CaseSensitiveSubstring, int32& OutBoneIndex) const;
    // Current evaluated pose in RF-converted UE model centimeters, shared by
    // live and corpse models. Negative tag-2 nodes have identity translation.
    bool GetDecodedBurnBoneModelPosition(int32 BoneIndex, FVector& OutModelPosition) const;
    bool GetDecodedBurnModelWorldFrame(FTransform& OutModelWorldFrame) const;
    FVector GetRetailHomingAimPoint() const;
    double GetCombatDeathTimeSeconds() const
    {
        return CombatDeathTimeSeconds;
    }
    double GetDeathFinalizationTimeSeconds() const
    {
        return DeathFinalizationTimeSeconds;
    }
    bool IsDeathPresentationFinalized() const
    {
        return bDeathPresentationFinalized;
    }
    bool FinalizeDeathPresentationForRespawn();
    bool ResetForMultiplayerRespawn(FString& OutError);
    ARedFactionBrowserCharacter* SpawnDedicatedMultiplayerCorpse(bool* OutInterrupted = nullptr);
    bool ConvertToMultiplayerCorpse(bool* OutInterrupted = nullptr);
    ARedFactionBrowserCharacter* GetRetainedDeathCorpseActor() const { return RetainedDeathCorpseActor.Get(); }
    uint64 GetCorpsePresentationOperationSerial() const { return CorpsePresentationOperationSerial; }
    bool IsMultiplayerCorpse() const
    {
        return bMultiplayerCorpsePresentation;
    }
    bool BeginDecodedCorpseRetirement();
    bool IsMoverEntityOccupant() const;
    bool IsMoverCorpseOccupant() const;
    bool IsDecodedCorpseRetiring() const
    {
        return bRetainedCorpseRetiring;
    }
    bool ApplyDecodedCorpseDamage(
        float Damage,
        const FString& DamageTypeName,
        AActor* DamageSource,
        FString& OutError);
    bool ApplyDecodedCorpseDamage(
        float Damage,
        const FString& DamageTypeName,
        AActor* DamageSource,
        const FRedFactionDecodedDamageContext& DamageContext,
        FString& OutError);
    bool CycleEquippedWeapon(int32 Direction, FString& OutError);
    bool NavigateWeaponSelector(int32 Direction, FString& OutError);
    bool NavigateWeaponSelectorCategory(int32 WeaponCategory, FString& OutError);
    bool ConfirmWeaponSelector(FString& OutWeaponName, FString& OutError);
    bool EquipWeaponSelectorChoice(const FString& WeaponName, FString& OutError);
    void CancelWeaponSelector();
    bool IsWeaponSelectorOpen() const;
    void GetRetailWeaponSelectorSnapshot(FRedFactionWeaponSelectorSnapshot& OutSnapshot) const;
    void ForceAuthoritativeCombatSnapshotCorrection(bool bCancelPredictedWeaponBurst = false);
    bool EquipRandomKnownWeapon(FString& OutError);
    bool GrantDeveloperAllWeapons(FString& OutError);
    bool SelectRemoteChargeWeaponMode(bool bUseDetonator, FString& OutError);
    bool ConsumeEquippedWeaponFireCost(bool bAltFire, FRedFactionWeaponRuntimeProfile* OutAppliedProfile, FString& OutError, bool bBurstContinuation = false);
    void SetDeveloperInfiniteAmmoEnabled(bool bEnabled);
    bool IsDeveloperInfiniteAmmoEnabled() const
    {
        return bDeveloperInfiniteAmmoEnabled;
    }
    void SetDeveloperNoClipEnabled(bool bEnabled);
    bool IsDeveloperNoClipEnabled() const
    {
        return bDeveloperNoClipEnabled;
    }
    bool CanSubmitDrillerGeomodContact() const;
    bool RecordSuccessfulDrillerGeomodContact();
    uint8 GetSuccessfulDrillerGeomodContactCount() const
    {
        return SuccessfulDrillerGeomodContactCount;
    }
    bool GetEquippedWeaponFireTransform(bool bAltFire, FTransform& OutWorldTransform, FString& OutAnchorName) const;
    void GetEquippedWeaponRuntimeProfile(bool bAltFire, FRedFactionWeaponRuntimeProfile& OutProfile) const;
    void GetRetailHUDStatusSnapshot(FRedFactionHUDStatusSnapshot& OutSnapshot) const;
    bool SetRetailHUDScreenTint(const FColor& NewColor, int32 NewAlpha);
    bool PlayWeaponAltLockSound(bool bLockComplete, FString& OutError);
    bool PlayImportedMessageSound2D(
        const FString& FileName,
        UAudioComponent*& OutAudioComponent,
        float& OutDurationSeconds,
        FString& OutError);
    // General native4376C0 entry for an explicit sounds.tbl source index.
    // Entity speech has an independent world voice, not a HUD/pain channel.
    bool PlayDecodedEntitySpeechEvent(int32 NativeGlobalSoundIndex,
        bool bNativeArg3, FString& OutError);
    FRedFactionSpeechResult StopDecodedEntitySpeechVoice();
    void SetMissionDamageProtected(bool bProtected);
    bool IsMissionDamageProtected() const { return bMissionDamageProtected; }
    bool SetMissionInactive(bool bInactive);
    bool IsMissionInactive() const { return bMissionInactive; }
    virtual void SetActorHiddenInGame(bool bNewHidden) override;
    void SetCharacterCollisionEnabled(bool bEnabled);
    virtual void PossessedBy(AController* NewController) override;
    virtual void OnRep_Controller() override;
    virtual void OnRep_PlayerState() override;
    virtual void PawnClientRestart() override;

    bool ApplyDecodedWeaponDamage(float Damage, AActor* DamageSource, FString& OutError);
    bool ApplyDecodedWeaponDamage(
        float Damage,
        const FString& DamageTypeName,
        AActor* DamageSource,
        FString& OutError);
    bool ApplyDecodedWeaponDamage(
        float Damage,
        const FString& DamageTypeName,
        AActor* DamageSource,
        const FRedFactionDecodedDamageContext& DamageContext,
        FString& OutError);
    float GetRetailCollisionRadiusCentimeters() const;
    void SetDecodedWeaponDamageDisabled(bool bDisabled);

    bool RefreshRedFactionVisual(bool bForceReload = false);
    void RefreshGraphicsPipelineVisual();
    void RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline GraphicsPipeline);
    // Campaign bodies resolve this exact streamed entity.tbl class; they never
    // use multiplayer character selection or its fallback search.
    bool PrepareAuthoredEntity(
        const FRedFactionLevelEntity& SourceEntity,
        ERedFactionAIPipeline NewAIPipeline,
        FString& OutError);
    bool ApplyAuthoredEntityInitialVitals(const FRedFactionLevelEntity& SourceEntity, FString& OutError);
    bool IsAuthoredEntity() const { return !RequestedAuthoredEntityClass.IsEmpty(); }
    struct FOriginalAIImportedBirthContext;
    // Opaque host phase token only; readiness still requires source/lifetime queries.
    TSharedPtr<const FOriginalAIImportedBirthContext> CaptureDecodedOriginalAIImportedBirthContext() const
    { return ImportedOriginalAIBirth; }
    ERedFactionOriginalAIImportedBirthOutcome PrepareDecodedOriginalAIImportedBirth(
        ARedFactionImportedLevelActor* Level, int64 Generation, FString& OutError);
    ERedFactionOriginalAIImportedBirthOutcome FinalizeDecodedOriginalAIImportedBirth(FString& OutError);
    bool IsDecodedOriginalAIImportedBirthReady() const;
    bool IsDecodedOriginalAIImportedBirthLocallyReady(
        const TSharedPtr<const FOriginalAIImportedBirthContext>& Expected) const;
    bool SetDecodedOriginalAIImportedStartupSuppressed(
        const TSharedPtr<const FOriginalAIImportedBirthContext>& Expected, bool bSuppressed, FString& OutError);

    void ConfigureAsPreviewEnemy(
        ERedFactionAIPipeline NewAIPipeline = ERedFactionAIPipeline::Original);
    void ConfigureLocalMultiplayerBotSkill(ERedFactionMultiplayerBotSkill Skill);
    bool IsLocalMultiplayerBot() const { return bLocalMultiplayerBot; }
    ERedFactionMultiplayerBotSkill GetLocalMultiplayerBotSkill() const
    {
        return LocalMultiplayerBotSkill;
    }
    //Explicit represented constructor publication into the native entity list.
    //Visual reloads preserve the existing full common identity/list membership.
    bool BeginDecodedNativeEntityConstruction(FString& OutError);
    bool CompleteDecodedNativeEntityConstruction(FString& OutError);
    bool BindDecodedNativeConstructorRoomReceipt(const TSharedPtr<const FRedFactionNativeConstructorRoomReceipt>& Receipt, FString& OutError);
    TSharedPtr<const FRedFactionNativeConstructorRoomReceipt> CaptureDecodedNativeConstructorRoomReceipt() const
    { return NativeConstructorRoomReceipt; }
    //True means the host teleport completed, even if a subsequent provider
    //became unavailable. Callers fence owner/context before publishing readiness.
    bool ApplyDecodedNativeCommonPositionToHost(const FVector3f& PositionRF, FString& OutError, bool* OutAttempted = nullptr);
    RedFactionOriginalFacing::FResult CompleteDecodedOriginalAIFacingConstructorPosition(FString& OutError);
    RedFactionOriginalFacing::FResult PrepareDecodedOriginalAIFacingBody(FString& OutError);
    RedFactionOriginalFacing::FResult RequestDecodedOriginalAIFacingRF(const FVector3f& DestinationRF);
    RedFactionOriginalFacing::FResult CaptureDecodedOriginalAIFacingView(RedFactionOriginalFacing::FViewSnapshot& OutView) const;
    RedFactionOriginalFacing::EStatus CheckDecodedOriginalAIFacingCell(const RedFactionOriginalFacing::FState& Cell, FString& OutError) const;
    RedFactionOriginalFacing::EStatus CaptureDecodedOriginalAIFacingCell(TSharedPtr<RedFactionOriginalFacing::FState>& OutCell, FString& OutError) const;
    RedFactionOriginalFacing::EStatus CaptureDecodedOriginalAIFacingFrameInputs(RedFactionOriginalFacing::FFrameInputs& OutInputs, FString& OutError) const;
    RedFactionOriginalFacing::FEffectResult DispatchDecodedOriginalAIContact(
        const RedFactionOriginalFacing::FBodySnapshot& Body) const;
    RedFactionOriginalFacing::FEffectResult ApplyDecodedOriginalAIContactResponse(
        const RedFactionOriginalFacing::FBodySnapshot& Body, RedFactionOriginalFacing::FMutation& Out) const;
    RedFactionOriginalFacing::FEffectResult PrepareDecodedOriginalAISpringForces(
        const RedFactionOriginalFacing::FBodySnapshot& Body, RedFactionOriginalFacing::FMutation& Out) const;
    RedFactionOriginalFacing::EStatus SweepDecodedOriginalAIWorldContacts(
        const RedFactionOriginalFacing::FBodySnapshot& Body,
        RedFactionOriginalFacing::FContact& OutContact, FString& OutError) const;
    bool CaptureDecodedOriginalAIFacingSpeed(float& OutSpeed, FString& OutError) const;
    bool CaptureDecodedOriginalAIFacingConstructInputs(RedFactionOriginalFacing::FConstructInputs& OutInputs, FString& OutError) const;
    RedFactionOriginalFacing::FResult CaptureDecodedOriginalAICommonPositionRF(FVector3f& OutPosition,
        uint64* OutPhysicalAttempt = nullptr) const;
    bool CanBeginDecodedOriginalAIFacingFrame(const RedFactionOriginalFacing::FState& Cell,
        uint64 PreviousPhysicalAttempt, FString& OutError) const;
    bool AcknowledgeDecodedOriginalAIFacingFrame(const RedFactionOriginalFacing::FState& Cell, uint64 Attempt);
    bool RefreshDecodedClassDamageProtection(bool bAllowUnregisteredBirth, FString& OutError, bool bRequireCommonOwner = false);
    bool RefreshDecodedCommonDamageAdmission(FString& OutError);
    void RetireDecodedOriginalAIFacingBody();
    bool CaptureDecodedOriginalAITargetMode(int32& OutMode, FString& OutError) const;
    bool CaptureDecodedOriginalAITargetFlags(uint32 RequiredMask, uint32& OutFlags, FString& OutError) const;

    void ConfigurePreviewEnemyExploration(
        const FRedFactionLevelGeometry& ImportedLevel,
        int32 HomeRespawnIndex,
        ARedFactionImportedLevelActor* ImportedLevelActor = nullptr);
    void ConfigureOriginalAIFromSourceEntity(
        const FRedFactionLevelEntity& SourceEntity);
    bool ApplyOriginalAISetFriendliness(int32 NewFriendlinessCode);
    bool ApplyOriginalAISetMode(int32 NewNumericMode, int32 Argument0 = INDEX_NONE, int32 Argument1 = INDEX_NONE);
    FRedFactionOriginalAIAlarmResult ApplyDecodedOriginalAIAlarmActivation();
    // Native event-storage bytes, after the RFL loader's Boolean and integer
    // equality normalization. Destination is raw RF coordinates/metres.
    FRedFactionOriginalAIGotoResult ApplyDecodedOriginalAIGoto(
        const FVector3f& RawDestination, uint8 Boolean0, uint8 Boolean1,
        uint8 Integer0EqualsOne, uint8 Integer1EqualsOne);
    // Compatibility/world-space entry. The Original pipeline converts once to
    // raw RF coordinates; imported events use the explicit raw entry above.
    bool ApplyOriginalAIGoto(
        const FVector& Destination,
        int32 RawBooleanParameter0,
        int32 RawBooleanParameter1,
        int32 RawIntegerParameter0,
        int32 RawIntegerParameter1);
    static bool ResolveRetailScriptedAnimationToken(const FString& Token, FString& OutKey, bool& bOutAction);
    bool ApplyImportedPlayAnimation(const FString& Token, bool bHoldLastFrame,
        const FString& FileName = FString(), bool bFileAction = false);
    bool ApplyOriginalAIHolsterWeapon();
    bool ApplyOriginalAIDropWeapon(
        FRedFactionDroppedWeaponPickup& OutDroppedPickup);
    bool RemoveDecodedSelectedWeaponOwnership(
        int32 ExpectedInventoryIndex, const FString& ExpectedWeaponName);
    bool CaptureDecodedOriginalAISelectedWeapon(bool bSecondary,
        int32& OutNativeWeaponIndex, FString& OutError) const;
    int32 GetOriginalAIFriendlinessCode() const
    {
        return PreviewEnemyOriginalFriendlinessCode;
    }
    int32 GetOriginalAINumericMode() const
    {
        return PreviewEnemyOriginalNumericAIMode;
    }
    int64 GetOriginalAISourceEntityUid() const
    {
        return bPreviewEnemyHasOriginalSourceEntity
            ? PreviewEnemySourceEntityUid
            : 0;
    }
    UFUNCTION(BlueprintCallable, Category="Red Faction|AI")
    void SetAIPipeline(ERedFactionAIPipeline NewAIPipeline);
    UFUNCTION(BlueprintPure, Category="Red Faction|AI")
    ERedFactionAIPipeline GetAIPipeline() const
    {
        return AIPipeline;
    }
    bool IsAltAICombatTargetAvailable() const
    {
        // Target eligibility is independent of the player's selected AI or
        // graphics backend. Runtime release is terminal for this body.
        return bLifeInitialized && FMath::IsFinite(CurrentLife) && (bNativeInventoryMode || CurrentLife > 0.0f) &&
            !bMissionInactive && !IsCombatDead() && !bRuntimeMemoryReleased && !bMultiplayerCorpsePresentation;
    }
    bool IsAltAICombatMovementAvailable() const
    {
        return HasAuthority() && GetWorld() && !IsActorBeingDestroyed() &&
            AIPipeline == ERedFactionAIPipeline::Unreal && bPreviewEnemy &&
            bLifeInitialized && (bNativeInventoryMode || CurrentLife > 0.0f) && !IsCombatDead() &&
            !bPreviewWorldPaused && !bRuntimeMemoryReleased && !bMultiplayerCorpsePresentation;
    }
    bool GetAltAITacticalDestination(FVector& OutDestination) const
    {
        OutDestination = PreviewEnemyAltAITacticalDestination;
        return AIPipeline == ERedFactionAIPipeline::Unreal &&
            bPreviewEnemy &&
            !bRuntimeMemoryReleased &&
            bPreviewEnemyAltAIHasTacticalDestination &&
            !OutDestination.ContainsNaN();
    }
    void NotifyWeaponFireInputStarted(bool bAltFire);
    void NotifyWeaponFireInputReleased(bool bAltFire);
    bool IsContinuousWeaponFireActiveForMode(bool bAltFire) const
    {
        return bContinuousWeaponFireActive &&
            bContinuousWeaponFireAltMode == bAltFire;
    }
    bool TogglePlayerWeaponHolster(FString& OutError);
    bool IsPlayerWeaponHolstered() const
    {
        return bPlayerWeaponHolstered;
    }
    bool TryToggleEquippedWeaponZoom(FString& OutError);
    bool TryToggleEquippedWeaponScanner(FString& OutError);
    bool TryToggleEquippedWeaponCustomMode(FString& OutError);
    void ResetEquippedWeaponZoom();
    void ResetEquippedWeaponScanner();
    bool IsEquippedWeaponScannerActive() const
    {
        return bEquippedWeaponScannerActive;
    }
    float GetEquippedWeaponZoomFactor() const
    {
        return EquippedWeaponZoomFactor;
    }
    bool UsesMultiplayerWeaponRules() const
    {
        return bUseMultiplayerWeaponRules;
    }
    bool ResolveRetailMultiplayerWeaponContact(
        const FVector& TraceStart,
        const FVector& TraceEnd,
        bool bMultiMeshCollide,
        float MultiBoundingBoxSizeFactor,
        float SweptRadius,
        FHitResult& OutHit) const;
    TConstArrayView<FRedFactionTriggerMotionSegment> GetImportedTriggerMotionSegments() const;
    UFUNCTION()
    void CaptureImportedTriggerMovement(float DeltaSeconds, FVector OldLocation, FVector OldVelocity);
    void NotifyPrimaryFire(bool bAltFire = false, bool bBurstContinuation = false);
    void NotifyReload();
    void SetPreviewWorldPaused(bool bPaused);
    void PresentMultiplayerEntityCreate(ARedFactionImportedLevelActor* LevelActor);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Player")
    int32 RequestedCharacterIndex = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Player")
    bool bUseRandomMultiplayerCharacter = false;

    UPROPERTY(ReplicatedUsing=OnRep_AIPipeline, VisibleInstanceOnly, BlueprintReadOnly, Category="Red Faction|AI")
    ERedFactionAIPipeline AIPipeline = ERedFactionAIPipeline::Original;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void UnPossessed() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void Landed(const FHitResult& Hit) override;
    virtual void OnStartCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust) override;
    virtual void OnEndCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust) override;
    virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

private:
    void CaptureDecodedBurnPlayerBodyRegistration();
    void CommitAuthoritativeCombatSnapshot(bool bForceRevision = false);
    void ApplyAuthoritativeCombatSnapshot();
    void RefreshReplicatedEquippedWeaponPresentation(bool bForceRefresh);
    void RefreshEquippedWeaponPresentationRole();
    void ApplyReplicatedWeaponHoldingPresentation();
    void RecordAuthoritativeContinuousWeaponPresentation(bool bActive);
    void ApplyReplicatedContinuousWeaponPresentation();
    void RecordAuthoritativeBurstWeaponPresentation(
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        bool bAltFire);
    void ApplyReplicatedBurstWeaponPresentation();
    void RecordWeaponHoldingBodyAction(const FString& ActionKey, bool bHoldLastFrame);
    void ApplyRespawnPresentationSnapshot();
    void PresentMultiplayerEntityCreateSound(uint32 Sequence, const FVector& WorldLocation);
    void ApplyMultiplayerCorpsePresentationSnapshot();
    void EnsureUnrealDeathRagdollPresentation();
    void UpdateDecodedDeathFinalization();
    void PresentDecodedDeathFinalizationEffects();
    void PresentReplicatedDeathFinalizationEffects();
    void PresentDeathFinalizationEffectSnapshot(
        const FRedFactionCorpsePresentationSnapshot& Snapshot);
    ARedFactionImportedLevelActor* ResolveDeathEffectLevelActor() const;
    void EnforceDecodedCorpseLimit();
    void RefreshUnrealRagdollPresentation(
        ERedFactionGraphicsPipeline GraphicsPipeline);
    bool ActivateUnrealRagdoll();
    void DeactivateUnrealRagdoll(bool bRestoreOriginalAnimation);
    void UpdateUnrealRagdollVisual();
    void ApplyUnrealRagdollPoseToVisualMesh();
    void ApplyUnrealRagdollImpulse(
        const FVector& WorldPoint,
        const FVector& WorldDirection,
        float Strength,
        bool bRadial);
    void ApplyReplicatedUnrealRagdollImpulse();
    bool UpdateDecodedCorpseRetirement();
    bool PrepareDecodedCorpseRetirementVisual();
    void ApplyDecodedCorpseRetirementVisualAlpha(float Alpha);
    void ApplyRetailHUDScreenTintState(const FColor& NewColor, int32 NewAlpha);

    UFUNCTION()
    void OnRep_AIPipeline(ERedFactionAIPipeline PreviousAIPipeline);

    UFUNCTION()
    void OnRep_MultiplayerCharacterIdentity();

    UFUNCTION()
    void OnRep_AuthoritativeCombatSnapshot();

    UFUNCTION()
    void OnRep_RespawnPresentationSnapshot();

    UFUNCTION()
    void OnRep_MultiplayerCorpsePresentationSnapshot();

    UFUNCTION()
    void OnRep_DeveloperInfiniteAmmoEnabled();

    UFUNCTION()
    void OnRep_DeveloperNoClipEnabled();

    UFUNCTION(Client, Reliable)
    void ClientApplyAuthoritativeCombatSnapshotCorrection(
        FRedFactionCharacterCombatSnapshot Snapshot,
        bool bCancelPredictedWeaponBurst);

    bool IsCharacterVisualLoadCurrent(uint64 Request, uint64 Life, int64 Uid,
        const TWeakObjectPtr<UWorld>& World) const;
    bool LoadDefaultRedFactionVisual();
    bool ParsePlayerCharacterTables(FString& OutError);
    void ConfigureOriginalAISourceFieldOfView(const FRedFactionLevelEntity* SourceEntity);
    bool TryGetOriginalAISourceDirectionDotThreshold(float& OutDotThreshold) const;
    bool CaptureDecodedOriginalAIClassMaximumRotationalVelocity(float& OutRadiansPerSecond, FString& OutError) const;
    bool CanRequestPreviewEnemyHostSteering() const;
    bool BuildLoadedCharacterMesh(FString& OutError);
    bool RefreshLoadedAnimationSet(bool bForceReload, FString& OutError);
    enum class EWeaponAcquisitionKind : uint8
    {
        Pickup,
        ArchetypeDefault
    };
    bool AcquireWeaponInternal(const FString& WeaponName, const FString& ItemClassName, const FString& MeshFileName, int32 PickupCount, bool bAutoEquip, bool bPlayUnholster, FString& OutError, EWeaponAcquisitionKind AcquisitionKind = EWeaponAcquisitionKind::Pickup);
    bool EquipWeaponVisual(
        FRedFactionOwnedWeapon& OwnedWeapon,
        FString& OutError,
        bool bPlayDrawAnimation = true,
        bool bResetWeaponActivity = true);
    bool EquipOwnedWeaponByIndex(int32 WeaponIndex, bool bPlayUnholster, FString& OutError, bool bResolvePlayerSelectionAliases = true);
    bool EnsureMachinePistolSpecialWeapon(int32& OutWeaponIndex, FString& OutError);
    bool EnsureRemoteChargeDetonatorWeapon(int32& OutWeaponIndex, FString& OutError);
    bool IsOwnedWeaponUsableForAutoSelection(int32 WeaponIndex) const;
    bool IsOwnedWeaponUsableForCycleSelection(int32 WeaponIndex) const;
    int32 FindPreferredUsableOwnedWeaponIndex() const;
    void UpdateEquippedWeaponAutoSelection();
    void UpdateWeaponSelectorState();
    void ResetWeaponSelectorState();
    void PlayWeaponSelectorFoleySound(const TCHAR* SoundSetName);
    int32 NormalizeVisibleWeaponSelectorIndex(int32 WeaponIndex) const;
    int32 FindOwnedWeaponIndexByName(const FString& WeaponName) const;
    int32 FindWeaponInventoryRecordIndexByName(const FString& WeaponName) const;
    bool IsOwnedWeaponInventoryIndex(int32 WeaponIndex) const;
    void ClearUnequippedWeaponVisualPresentation();
    bool IsWeaponCustomModeActive(const FString& WeaponName) const;
    bool TryPlayFirstAvailableActionAnimation(std::initializer_list<const TCHAR*> CandidateActionKeys);
    bool TryPlayWeaponFireActionAnimation(bool bAltFire);
    bool TryPlayRetailDeathAction(int32 PreselectedActionSlot);
    bool ResolveRetailDirectImpact(
        const FVector& WorldImpactPoint,
        bool bMultiMeshCollide,
        int32& OutCollisionSphereIndex,
        float& OutDamageFactor,
        FString& OutError) const;
    bool BindCharacterCollisionSpheres(FString& OutError);
    bool CaptureDecodedPhysicalSphereClassInputs(RedFactionOriginalPhysicalSpheres::FClassInputs& OutInputs,
        FString& OutError) const;
    TSharedPtr<FRedFactionCharacterClassPose> AcquireDecodedCharacterClassPose(FString& OutError);
    bool PrepareDecodedCharacterClassPoseFrames(const TSharedPtr<FRedFactionCharacterClassPose>& Prepared,
        bool bCrouched, FString& OutError);
    bool IsDecodedCharacterClassPoseCurrent(const TSharedPtr<FRedFactionCharacterClassPose>& Prepared) const;
    bool CaptureDecodedPhysicalSphereBody(TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& OutBody,
        FString& OutError) const;
    bool CaptureDecodedPhysicalSphereBodyFrame(TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& OutBody,
        TSharedPtr<FRedFactionCharacterPhysicalSphereOwner>& OutOwner, uint64& OutRevision, FString& OutError) const;
    //Pure value-lifetime fence; the capture performs the full source checks.
    bool IsDecodedPhysicalSphereBodyValueCurrent(const TSharedPtr<FRedFactionCharacterPhysicalSphereOwner>& Owner,
        uint64 Revision) const;
    bool CaptureDecodedPhysicalSphereConstructorStandingBody(TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& OutBody,
        FString& OutError) const;
    bool IsDecodedPhysicalSphereOwnerCurrent(const TSharedPtr<FRedFactionCharacterPhysicalSphereOwner>& Owner) const;
    void InvalidateDecodedPhysicalSphereStance();
    void ResetDecodedPhysicalSphereOwner();
    bool IsCharacterCollisionSphereBindingCurrent(
        const TSharedPtr<const FRedFactionCharacterCollisionSphereBindings>& Expected) const;
    bool HasDirectionalDeathActionClearance(bool bForward) const;
    bool TryPlayActionAnimation(
        const FString& ActionKey,
        float MixPercent = 1.0f,
        bool bHoldLastFrame = false,
        bool bPlaySound = true);
    bool TryPlayBodyAnimationAsset(const FString& ActionKey,
        const FRedFactionSharedAnimationAsset& AnimationAsset, float MixPercent,
        bool bHoldLastFrame, bool bPlaySound);
    bool HasActiveActionAnimation() const;
    void ClearActiveActionAnimations();
    bool HasRemainingBodyAnimationTime(const FRedFactionAnimationAsset* Asset) const;
    void ClearOriginalAIScriptedAnimationContext();
    void AdvanceActiveActionAnimations(int32 DeltaTicks);
    void SyncActiveActionSelection();
    bool RefreshEquippedWeaponAnimationSet(FString& OutError);
    bool TryPlayEquippedWeaponActionAnimation(
        const FString& ActionKey,
        ERedFactionFpgunActionRoute Route = ERedFactionFpgunActionRoute::DirectV3m);
    bool IsEquippedWeaponActionActive(const FString& ActionKey) const;
    void StopEquippedWeaponActionSound();
    const FRedFactionAnimationAsset* FindStateAnimation(const FString& StateKey) const;
    const FRedFactionAnimationAsset* FindActionAnimation(const FString& ActionKey) const;
    const FRedFactionSharedAnimationAsset* FindActionAnimationAsset(const FString& ActionKey) const;
    enum class EPreviewEnemyCombatTargetObservation : uint8
    {
        Seen,
        Remembered,
        Damage,
        Scripted,
    };
    enum class EPreviewEnemyCombatTargetUpdate : uint8
    {
        Rejected,
        Committed,
        Superseded,
    };
    void UpdatePreviewEnemyWeaponReadiness();
    bool TryStartPreviewEnemyOriginalInitialUnholster();
    void TickPreviewEnemyOriginalInitialHolster(float DeltaSeconds);
    void UpdatePreviewEnemyMovement(float DeltaSeconds);
    void ResetPreviewEnemyAIForPipelineChange();
    void ResetPreviewEnemyOriginalGotoState();
    bool GetDecodedOriginalAIInitializationDimensions(float& OutRadiusRF, float& OutHeightRF) const;
    bool GetDecodedOriginalAICommonModelRadius(float& OutRadiusRF) const;
    bool PrepareDecodedOriginalWeaponResources(FString& OutError);
    bool IsDecodedOriginalDropBodySourceCurrent() const;
    bool CaptureDecodedOriginalMovementModes(
        FRedFactionOriginalMovementModeSnapshot& OutSnapshot, FString& OutError) const;
    bool IsDecodedOriginalMovementSourceCurrent(
        const FRedFactionOriginalMovementModeSnapshot& Snapshot) const;
    bool CaptureDecodedEntitySpeechResources(
        FRedFactionEntitySpeechResourceSnapshot& OutSnapshot, FString& OutError) const;
    bool IsDecodedEntitySpeechSourceCurrent(
        const FRedFactionVirtualFileSourceIdentity& SourceIdentity) const;
    bool CaptureDecodedEntitySpeechEvent(int32 NativeGlobalSoundIndex,
        FRedFactionEntitySpeechResourceSnapshot& OutSnapshot,
        int32& OutLogicalEvent, FString& OutError) const;
    struct FDecodedEntitySpeechOwner;
    struct FDecodedEntitySpeechBackend;
    TSharedPtr<FDecodedEntitySpeechOwner> AcquireDecodedEntitySpeechOwner(
        const FRedFactionVirtualFileSourceIdentity* ExplicitSource, FString& OutError);
    void ResetDecodedEntitySpeechOwner();
    bool CaptureDecodedEntitySpeechToken(FRedFactionSpeechEntityToken& OutToken, FString& OutError);
    bool InitializeDecodedEntitySpeechCadence(FRedFactionSpeechCadenceState& Cadence,
        int32 NativeNow, FString& OutError);
    FRedFactionSpeechResult TickDecodedEntitySpeechCadence(FRedFactionSpeechCadenceState& Cadence,
        const FRedFactionSpeechCadenceRequest& Request, const void* ExpectedAIOwner, uint64 ExpectedAILife);
    FRedFactionSpeechResult ReplaceDecodedEntitySpeechVoice(
        const FRedFactionEntitySpeechResourceSnapshot& Resources, int32 LogicalEvent, bool bNativeArg3);
    void TickDecodedEntitySpeech(float NativeDeltaSeconds);
    bool CaptureDecodedEntitySpeechReferencePoint(FVector& OutWorldPosition, FString& OutError) const;
    bool CaptureDecodedEntitySpeechReferencePointRF(FVector3f& OutPointRF, FString& OutError) const;
    bool RefreshDecodedEntitySpeechReferencePoint(FString& OutError, bool bConstructorInitialization = false);
    bool PrepareDecodedEntitySpeechEyeOffsets(FString& OutError);
    bool BindDecodedEntitySpeechReferenceClass(FString& OutError);
    void InvalidateDecodedEntitySpeechReferenceResources();
    ERedFactionSelectedWeaponDropAccess CaptureDecodedSelectedWeaponDropSelection(
        FRedFactionSelectedWeaponDropSelection& OutSelection, FString& OutError) const;
    bool IsDecodedSelectedWeaponDropSelectionCurrent(
        const FRedFactionSelectedWeaponDropSelection& Selection, bool bAfterRemoval) const;
    ERedFactionSelectedWeaponDropAccess CaptureDecodedSelectedWeaponDropResources(
        const FRedFactionSelectedWeaponDropSelection& Selection,
        FRedFactionSelectedWeaponDropResources& OutResources,
        FRedFactionSelectedWeaponDropResourceSnapshot& OutSnapshot, FString& OutError) const;
    bool ValidateDecodedSelectedWeaponDropResourceSnapshot(
        const FRedFactionSelectedWeaponDropResourceSnapshot& Snapshot) const;
    FRedFactionSelectedWeaponDropResult ApplyDecodedPanicSelectedWeaponDrop(float NativeHeightRF);
    void InitializeOriginalAIPanicOwner();
    void ResetOriginalAIPanicOwner(bool bPreserveConstructorOperands = false);
    bool ReleaseDecodedOriginalAIImportedStartupSuppressionForReconstruction();
    bool TickOriginalAIPanic(float DeltaSeconds);
    bool TickDecodedOriginalAIAlarm(float DeltaSeconds);
    bool RefreshDecodedOriginalAIIdleVariantCooldown(FString& OutError);
    bool ArmDecodedOriginalAIAlarmDeadline(FString& OutError);
    bool ReadDecodedOriginalAIAlarmDeadline(bool& OutElapsed, FString& OutError) const;
    bool ArmDecodedOriginalAIAlarmRetryDeadline(int32 Milliseconds, FString& OutError);
    bool RefreshDecodedOriginalAIAlarmMovement(FString& OutError);
    bool ApplyDecodedOriginalAIModeWrite(int32 Mode, int32 Argument0, int32 Argument1, FString& OutError);
    bool CaptureDecodedOriginalAISelectedAttackRangeRF(bool bSecondary, float& OutRF, FString& OutError) const;
    bool ApplyDecodedOriginalAISecondaryState(int32 State, FString& OutError);
    struct FOriginalAICanonicalWriteLease;
    // OutAppliedMode changes only after an accepted native mode prefix, even
    // when a later provider is unavailable. Lease admits exact self writes.
    bool RestoreDecodedOriginalAISavedStateWithoutRoute(FOriginalAICanonicalWriteLease& Lease,
        int32& OutAppliedMode, FString& OutError, TFunctionRef<bool()> IsContextCurrent);
    void AdvanceDecodedOriginalAIModeValuesRevision();
    bool ReadDecodedOriginalAIMode10ProbeDeadline(bool& OutElapsed, FString& OutError) const;
    bool ArmDecodedOriginalAIMode10ProbeDeadline(int32 Milliseconds, FString& OutError);
    bool ResolvePreviewEnemyOriginalGotoRouteAdmission(bool bRouteAccepted);
    // Retires the represented mode-2 movement owner once; saved waypoint
    // routes may still require a separate restoration owner.
    bool CompletePreviewEnemyOriginalGoto();
    // Null requests the central setter's -1 target, subject to its guards.
    bool CanAcceptOriginalAIChangedTarget(const APawn* TargetPawn) const;
    EPreviewEnemyCombatTargetUpdate ApplyOriginalAIScriptTargetClear();
    EPreviewEnemyCombatTargetUpdate ApplyOriginalAIRouteArrivalTarget(APawn* LocalPlayerPawn);
    void ApplyPreviewEnemyOriginalSourceInitialState();
    bool UsesPreviewEnemyOriginalMode3BlindPursuit() const;
    float ResolvePreviewEnemyTargetRetentionSeconds() const;
    bool IsPreviewEnemyTargetRetentionWindowOpen(
        bool bMultiplayerOrSplitScreen) const;
    bool ShouldAdvancePreviewEnemyTargetRetention(
        bool bMultiplayerOrSplitScreen) const;
    bool TryResolvePreviewEnemyAttackRange(
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        bool bHasSelectedWeaponDefinition,
        float& OutAttackRangeCentimeters) const;
    bool TrySelectAltAICombatWeapon(float DistanceToTargetCentimeters);
    bool IsAltAICombatReloadPending() const;
    bool TryMaintainAltAICombatMagazine();
    bool TrySelectAltAICombatFireMode(const APawn* TargetPawn,
        float DistanceToTargetCentimeters, bool& OutAltFire) const;
    FVector ResolveAltAIWeaponFireOrigin(
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile, bool bAltFire) const;
    bool IsValidPreviewEnemyCombatTarget(const APawn* TargetPawn) const;
    bool IsAltAIWeaponActionObstructed(
        const APawn* TargetPawn,
        const FVector& AimPoint,
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        bool bAltFire) const;
    bool IsAltAIWeaponShotSegmentObstructed(
        const APawn* TargetPawn, const FVector& SegmentStart, const FVector& SegmentEnd,
        const FRedFactionWeaponRuntimeProfile& RuntimeProfile) const;
    bool TryPrepareAltAIWeaponShotPlan(
        const APawn* TargetPawn, const FVector& ObservedTargetLocation,
        const FVector& ObservedTargetVelocity, const FRedFactionWeaponRuntimeProfile& RuntimeProfile,
        bool bAltFire, FRedFactionAltAIShotPlan& OutPlan) const;
    bool HasPreviewEnemyOriginalTargetAdmissionOverride(APawn* CandidatePawn);
    bool TryReadDecodedOriginalTargetAdmissionOverride(APawn* CandidatePawn, bool& OutAdmitted, FString& OutError);
    void RecordPreviewEnemyOriginalTargetAdmissionOverride(APawn* TargetPawn);
    void PropagatePreviewEnemyOriginalDirectionalAdmissionBypass();
    EPreviewEnemyCombatTargetUpdate UpdatePreviewEnemyCombatTarget(
        APawn* TargetPawn,
        const FVector& TargetLocation,
        EPreviewEnemyCombatTargetObservation Observation,
        bool bDeferMovementAbort = false);
    void ClearPreviewEnemyCombatTarget(bool bDeferMovementAbort = false,
        bool bPreserveTargetLocation = false);
    void HandleGraphicsPipelineChanged(ERedFactionGraphicsPipeline NewPipeline);
    void RefreshOriginalNonWorldVertexLighting();
    void ClearOriginalNonWorldLightingReceiver();
    void FlushOriginalNonWorldVertexLighting(
        ARedFactionImportedLevelActor* LevelActor, int64 ExpectedLevelGeneration);
    void RefreshOriginalNonWorldVertexLighting(
        ERedFactionGraphicsPipeline GraphicsPipeline,
        ARedFactionImportedLevelActor* ExpectedLevelActor = nullptr,
        int64 ExpectedLevelGeneration = 0);
    TWeakObjectPtr<ARedFactionImportedLevelActor> OriginalNonWorldLightingLevel;
    int64 OriginalNonWorldLightingLevelGeneration = 0;
    void RefreshOriginalProjectedShadow();
    void RefreshOriginalProjectedShadow(ERedFactionGraphicsPipeline GraphicsPipeline);
    void UpdateOriginalProjectedShadow();
    void InvalidateOriginalProjectedShadowGeometryCache();
    void SetOriginalShadowReceiverTickPrerequisite(AActor* ReceiverOwner);
    bool TryReuseOriginalProjectedShadowGeometry(
        const FRedFactionOriginalProjectedShadowGeometryKey& GeometryKey,
        float VertexAlpha);
    bool TryChoosePreviewEnemyMoveTarget(const FVector& CurrentLocation, FVector& OutTargetLocation);
    bool TryChooseUnrealAIMoveTarget(const FVector& CurrentLocation, FVector& OutTargetLocation) const;
    bool TryChoosePreviewEnemyRoomTarget(const FVector& CurrentLocation, int32 RoomIndex, FVector& OutTargetLocation) const;
    bool TryProjectPreviewEnemyTargetToGround(const FVector& DesiredLocation, FVector& OutGroundLocation) const;
    bool HasPreviewEnemyDirectPath(const FVector& StartLocation, const FVector& EndLocation) const;
    int32 FindPreviewEnemyRoomIndex(const FVector& WorldLocation) const;
    void UpdateCharacterAnimation(float DeltaSeconds, bool bForceImmediateUpdate = false);
    void ResetLiveBodyAnimationPresentation();
    void UpdateEquippedWeaponAnimation(float DeltaSeconds);
    void UpdateFirstPersonWeaponSway(float DeltaSeconds);
    void UpdateEquippedWeaponZoom(float DeltaSeconds);
    void UpdateEquippedWeaponScanner();
    void UpdateEquippedWeaponClipDrain();
    void UpdateEquippedWeaponReload();
    void QueueEquippedWeaponShellEjection(bool bAltFire);
    void UpdateEquippedWeaponShellEjection();
    void PresentEquippedWeaponShellEjection();
    bool TryStartEquippedWeaponReload(uint64* OutNativeCounterRevision = nullptr, uint64* OutNativeSelectionMutation = nullptr);
    bool HasExhaustedAIFireWeapon(bool bAltFire) const;
    bool TrySelectUnregisteredAIWeaponAfterFailedFire(FString& OutError);
    bool TrySwitchExhaustedPreviewEnemyToArchetypeDefaultWeapon(FString& OutError);
    bool TryGetEquippedWeaponClipEjectTransform(FTransform& OutWorldTransform) const;
    void PresentEquippedWeaponReloadClipEjection(
        const FString& ClipMeshFileName,
        const FString& ClipEjectSoundSetName);
    void CancelEquippedWeaponReload();
    void RefreshVisualMeshLod();
    void RefreshDecodedFirstPersonEyeOffsets();
    void RefreshFirstPersonCameraAnchor();
    void ApplyDecodedFirstPersonViewLimits();
    void RefreshEquippedWeaponAttachment();
    void RefreshEquippedWeaponSilencerVisual();
    float GetVisualMeshViewDistance() const;
    bool ApplySelectedVisualMeshLods(const TArray<int32>& DesiredLodIndices, FString& OutError);
    bool TryComputeFirstPersonCameraLocation(FVector& OutCapsuleRelativeLocation) const;
    bool TryComputeFirstPersonCameraLocationFromPose(
        const TArray<FTransform>& PoseTransforms,
        FVector& OutCapsuleRelativeLocation) const;
    bool TryComputeEquippedWeaponRelativeTransform(bool bFirstPersonView, bool bUseSplitScreenFields, FTransform& OutRelativeTransform) const;
    bool TryGetCameraAnchorFromPropPoint(const TArray<FTransform>& PoseTransforms, FVector& OutMeshSpaceLocation) const;
    bool TryGetCameraAnchorFromBone(const TArray<FTransform>& PoseTransforms, FVector& OutMeshSpaceLocation) const;
    void MoveForward(float Value);
    void MoveRight(float Value);
    void MoveVertical(float Value);
    void TurnAtRate(float Value);
    void LookUpAtRate(float Value);
    void SampleRetailKeyboardTurn(float Value);
    void SampleRetailKeyboardLook(float Value);
    void UpdateRetailKeyboardLook(float DeltaSeconds);
    void StartJumpInput();
    void StopJumpInput();
    void StartCrouchInput();
    void StopCrouchInput();
    void UpdateDeveloperNoClipMovement();

public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    TObjectPtr<UCameraComponent> CameraComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    TObjectPtr<UProceduralMeshComponent> CharacterVisualMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Graphics")
    TObjectPtr<UProceduralMeshComponent> OriginalProjectedShadowMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> EquippedWeaponMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    TObjectPtr<UProceduralMeshComponent> EquippedWeaponSilencerMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TObjectPtr<UAudioComponent> CombatAudioComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TObjectPtr<UAudioComponent> FootstepAudioComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TObjectPtr<UAudioComponent> WeaponOneShotAudioComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TObjectPtr<UAudioComponent> WeaponActionAudioComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Audio")
    TObjectPtr<UAudioComponent> WeaponLoopAudioComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Weapon")
    FString EquippedWeaponName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon|Selection")
    bool bRetailAutoswitchWeapons = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Red Faction|Weapon|Selection")
    bool bRetailAutoswitchExplosives = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    FRedFactionCharacterMetadata CharacterMetadata;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    float CurrentLife = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    float MaximumLife = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    float CurrentArmor = 0.0f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction|Player")
    float MaximumArmor = 0.0f;

private:
    friend class ARedFactionImportedLevelActor;
    friend class ARedFactionClutterDebrisActor;
    friend class ARedFactionGlassShardActor;
    friend class ARedFactionWeaponProjectileActor;
    friend class ARedFactionBrowserPlayerController;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRedFactionWeaponShellEjectionRuntimeTest;
    friend class FRedFactionWeaponReloadClipPhysicsTest;
    friend class FRedFactionMissionPlayAnimationTest;
    friend class FRedFactionMissionScriptAnimationCleanupTest;
    friend class FRedFactionMissionWhenDeadTest;
    friend class FRedFactionMultiplayerReloadRuntimeTest;
    friend class FRedFactionLocalMultiplayerAIBehaviorTest;
    friend class FRedFactionLocalMultiplayerBotSkillFireTest;
    friend class FRedFactionLocalMultiplayerRelationsRuntimeTest;
    friend class FRedFactionLocalMultiplayerProbeAccess;
    friend class FRedFactionOriginalMPProbeAccess;
    friend class FRedFactionLevelCombatProbeAccess;
    friend class FRedFactionAIExhaustionFallbackRuntimeTest;
    friend class FRedFactionAILauncherReloadRuntimeTest;
    friend class FRedFactionRadialOcclusionRuntimeTest;
    friend class FRedFactionArmorDamageRuntimeTest;
    friend class FRedFactionCombatSnapshotCaptureRuntimeTest;
    friend class FRedFactionPlayerDeveloperToggleTest;
    friend class FRedFactionDeveloperAllWeaponsRuntimeTest;
    friend class FRedFactionDeveloperAllWeaponsControllerRuntimeTest;
    friend class FRedFactionPreviewEnemyWeaponReadinessTest;
    friend class FRedFactionOriginalAISourceStateTest;
    friend class FRedFactionOriginalAICustomAttackRangeTest;
    friend class FRedFactionOriginalAIInitialHolsterTest;
    friend class FRedFactionOriginalAITargetLifecycleTest;
    friend class FRedFactionAuthoredEntityZeroRespawnsTest;
    friend class FRedFactionAuthoredEntityReentryOwnershipTest;
    friend class FRedFactionOriginalAIWeaponActionObstructionTest;
    friend class FRedFactionOriginalAISetFriendlinessEventTest;
    friend class FRedFactionOriginalAISetModeEventTest;
    friend class FRedFactionOriginalAIGotoEventTest;
    friend class FRedFactionOriginalAIWeaponEventsTest;
    friend class FRedFactionDroppedWeaponCountTest;
    friend class FRedFactionAIPipelineTransitionTest;
    friend class FRedFactionAltAIWeaponRuntimeTest;
    friend class FRedFactionAltAIWeaponRecoveryReceiptTest;
    friend class FRedFactionAltAIDroppedPickupTransactionTest;
    friend class FRedFactionAIWeaponScavengingRuntimeTest;
    friend class FRedFactionAICoverArrivalRuntimeTest;
    friend class FRedFactionAIReloadCoverHoldRuntimeTest;
    friend class FRedFactionAIShotAdmissionRuntimeTest;
    friend class FRedFactionAltAIMeleeContactRuntimeTest;
    friend class FRedFactionAltAITargetRetirementRuntimeTest;
    friend class FRedFactionAltAITargetRetirementMovementRuntimeTest;
    friend class FRedFactionAltAIDestroyedTargetRuntimeTest;
    friend class FRedFactionAIInvestigationOwnershipRuntimeTest;
    friend class FRedFactionAITacticalFixtureBody;
    friend class FRedFactionAIWeaponScavengingFairnessRuntimeTest;
    friend class FRedFactionAIWeaponScavengingOwnershipRuntimeTest;
    friend class FRedFactionAIWeaponScavengingContactRuntimeTest;
    friend class FRedFactionAltAIReloadCoverRuntimeTest;
    friend class FRedFactionAISightSnapshotRuntimeTest;
    friend class FRedFactionAltAIProjectileOriginRuntimeTest;
    friend class FRedFactionAltAIProjectileAdmissionRuntimeTest;
    friend class FRedFactionCharacterRuntimeMemoryReleaseTest;
    friend class FRedFactionCharacterPauseOwnershipTest;
    friend class FRedFactionCharacterDeferredCueLifecycleTest;
    friend class FRedFactionCharacterSkinningScratchReuseTest;
    friend class FRedFactionUnrealSkinnedShadingBasisTest;
    friend class FRedFactionCharacterSharedDecodedAssetCacheTest;
    friend class FRedFactionRetailActionRecordIdentityTest;
    friend class FRedFactionRespawnLiveBodyPoseResetTest;
    friend class FRedFactionCharacterWeaponMaterialOnlyPipelineTransitionTest;
    friend class FRedFactionUnrealRagdollRuntimeTest;
    friend class FRedFactionEntityDeathFinalizationTest;
#endif

    UPROPERTY(ReplicatedUsing=OnRep_MultiplayerCharacterIdentity)
    int32 ReplicatedMultiplayerCharacterIndex = INDEX_NONE;

    UPROPERTY(ReplicatedUsing=OnRep_AuthoritativeCombatSnapshot)
    FRedFactionCharacterCombatSnapshot AuthoritativeCombatSnapshot;

    UPROPERTY(ReplicatedUsing=OnRep_RespawnPresentationSnapshot)
    FRedFactionRespawnPresentationSnapshot RespawnPresentationSnapshot;

    UPROPERTY(ReplicatedUsing=OnRep_MultiplayerCorpsePresentationSnapshot)
    FRedFactionCorpsePresentationSnapshot MultiplayerCorpsePresentationSnapshot;

    bool CreateStreamedSoundWave(const FString& FileName, TObjectPtr<USoundWaveProcedural>& OutSoundWave, FString& OutError, bool bLooping = false, UObject* SoundOuter = nullptr);
    bool PlayStreamedSoundVariant(const FString& FileName, float Volume, float MinimumDistance, UAudioComponent* AudioComponent, TObjectPtr<USoundWaveProcedural>& ActiveSoundWave, FString& OutError, bool bLooping = false, UObject* SoundOuter = nullptr);
    bool PlayStreamedFoleySoundSet(const FString& SoundSetName, UAudioComponent* AudioComponent, TObjectPtr<USoundWaveProcedural>& ActiveSoundWave, int32 VariantHalf, FString& OutError, bool bLooping = false);
    bool PlayStreamedFoleySoundSetAtLocation(const FString& SoundSetName, const FVector& WorldLocation, FString& OutError, float VolumeMultiplier = 1.0f, int32 VariantHalf = INDEX_NONE);
    void PresentWeaponMaterialImpactFoley(
        const TMap<FString, FString>& ImpactSoundSetNamesByMaterial,
        const FString& SurfaceTextureName,
        bool bHitFlesh,
        const FVector& WorldLocation);
    void PresentImpactVclipFoley(const TArray<FString>& ImpactVclipNames, const FVector& WorldLocation);
    bool PlayStreamedCombatSoundSet(const FString& SoundSetName, FString& OutError);
    void StopActiveContinuousWeaponFire(bool bPlayStopSound);
    void ClearPreviewEnemyWeaponBurst();
    bool TryGetOriginalAISelectedWeaponMuzzleTransform(
        FTransform& OutWorldTransform) const;
    bool DoesOriginalAIWeaponActionSegmentIntersectCandidate(
        const ARedFactionBrowserCharacter* Candidate,
        const APawn* TargetPawn,
        const FVector& SegmentStart,
        const FVector& SegmentEnd) const;
    bool IsOriginalAIWeaponActionObstructed(
        const APawn* TargetPawn,
        const FVector& TargetBaseLocation,
        bool& OutObstructed,
        FString& OutError) const;
    bool ResolveOriginalAIWeaponActionSegmentGeometry(
        const ARedFactionBrowserCharacter* Candidate, const APawn* TargetPawn,
        const FVector& SegmentStart, const FVector& SegmentEnd,
        bool& OutIntersects, FString& OutError) const;
    bool TryOriginalAIWeaponActionSegmentIntersectCandidate(
        const ARedFactionBrowserCharacter* Candidate,
        const APawn* TargetPawn,
        const FVector& SegmentStart,
        const FVector& SegmentEnd,
        bool& OutIntersects,
        FString& OutError) const;
    bool CanRequestOriginalAIWeaponAction(const APawn* TargetPawn,
        const FVector& TargetBaseLocation) const;
    void DispatchRetailFootstepTrigger(int32 TriggerIndex);
    void ReleaseRuntimeMemory();
    struct FPreviewEnemyRoomInfo
    {
        FVector Center = FVector::ZeroVector;
        FBox Bounds = FBox(EForceInit::ForceInit);
        TArray<int32> LinkedRooms;
    };

    struct FVisualMeshLodSections
    {
        float MinDistance = 0.0f;
        TArray<FRedFactionMeshSection> Sections;
        TArray<FRedFactionMeshSectionMorphBinding> MorphBindings;
    };

    struct FVisualMeshSubmeshLods
    {
        TArray<FVisualMeshLodSections> Lods;
    };

    struct FActiveBodyAnimationRecord
    {
        FString AnimationKey;
        // RF keys this record by resolved VMesh animation index, not action-table semantic.
        FRedFactionSharedAnimationAsset AnimationAsset;
        int32 CurrentTimeTicks = 0;
        float MixPercent = 0.0f;
    };

    FActiveBodyAnimationRecord* FindActiveActionAnimationRecord(const FString& ActionKey);
    const FActiveBodyAnimationRecord* FindActiveActionAnimationRecord(const FString& ActionKey) const;
    bool IsActionAnimationActive(const FString& ActionKey) const;

    enum class EPreviewEnemyWeaponReadinessTransition : uint8
    {
        None,
        IdleToReady,
        ReadyToIdle,
    };

    struct FCharacterSkinningScratch
    {
        TArray<FVector> MorphedBindPositions;
        TArray<FVector> UpdatedPositions;
        TArray<FVector> UpdatedNormals;
        TArray<FProcMeshTangent> UpdatedTangents;

        void CopyMorphedBindPositions(const TArray<FVector>& SourcePositions)
        {
            MorphedBindPositions.SetNumUninitialized(
                SourcePositions.Num(),
                EAllowShrinking::No);
            for (int32 PositionIndex = 0; PositionIndex < SourcePositions.Num(); ++PositionIndex)
            {
                MorphedBindPositions[PositionIndex] = SourcePositions[PositionIndex];
            }
        }

        void PrepareSkinnedSection(const int32 PositionCount, const int32 NormalCount)
        {
            UpdatedPositions.SetNumUninitialized(PositionCount, EAllowShrinking::No);
            UpdatedNormals.SetNumUninitialized(NormalCount, EAllowShrinking::No);
        }

        void Empty()
        {
            MorphedBindPositions.Empty();
            UpdatedPositions.Empty();
            UpdatedNormals.Empty();
            UpdatedTangents.Empty();
        }

        SIZE_T GetAllocatedSize() const
        {
            return MorphedBindPositions.GetAllocatedSize() +
                UpdatedPositions.GetAllocatedSize() +
                UpdatedNormals.GetAllocatedSize() +
                UpdatedTangents.GetAllocatedSize();
        }
    };

    struct FOriginalSkinnedShadingBasis
    {
        TArray<FVector> Normals;
        TArray<FProcMeshTangent> Tangents;
    };
    static void BuildSkinnedShadingBasis(
        const FRedFactionMeshSection& SourceSection,
        const TArray<FVector>& PosedPositions,
        const TArray<FTransform>& InverseBindTransforms,
        const TArray<FTransform>& PosedBoneTransforms,
        const FProcMeshSection* LiveSection,
        ERedFactionGraphicsPipeline GraphicsPipeline,
        FOriginalSkinnedShadingBasis& OriginalBasis,
        TArray<FVector>& InOutNormals,
        TArray<FProcMeshTangent>& OutTangents);
    void RefreshSkinnedShadingForGraphicsPipeline(ERedFactionGraphicsPipeline GraphicsPipeline);
    TArray<FOriginalSkinnedShadingBasis> CharacterOriginalShadingBases;
    TArray<FOriginalSkinnedShadingBasis> WeaponOriginalShadingBases;

    FRedFactionSharedMeshAsset LoadedVisualMeshAsset;
    // Captured by the successful mesh-loader transaction, never inferred from
    // cache membership or stamped from a later world-weapon preparation.
    TSharedPtr<FRedFactionVirtualFileSourceIdentity> LoadedVisualMeshSourceIdentity;
    FRedFactionSharedMeshAsset LoadedVisualMeshSourceAsset;
    TArray<FRedFactionMeshSection> ReferenceVisualMeshSections;
    TArray<FVisualMeshSubmeshLods> VisualMeshSubmeshLods;
    TArray<int32> ActiveVisualMeshSubmeshLodIndices;
    TArray<FRedFactionMeshSection> VisualMeshSections;
    TArray<FRedFactionMeshSectionMorphBinding> VisualMeshSectionMorphBindings;
    TArray<TArray<FLinearColor>> CorpseRetirementBaseVertexColors;
    FCharacterSkinningScratch CharacterSkinningScratch;
    FRedFactionMeshAsset EquippedWeaponMeshAsset;
    FRedFactionFaithfulBoneSystem EquippedWeaponBoneSystem;
    FRedFactionSharedAnimationAsset EquippedWeaponIdleAnimation;
    TMap<FString, FString> EquippedWeaponActionAnimationFileNames;
    TMap<FString, FString> EquippedWeaponActionSoundSetNames;
    FRedFactionSharedAnimationMap EquippedWeaponActionAnimations;
    TArray<FRedFactionMeshSection> EquippedWeaponRuntimeSections;
    TArray<FRedFactionMeshSection> EquippedWeaponSilencerRuntimeSections;
    TArray<FTransform> EquippedWeaponBindTransforms;
    TArray<FTransform> EquippedWeaponCurrentTransforms;
    TArray<FRedFactionOwnedWeapon> OwnedWeapons;
    TSet<FString> ActiveSilencedWeaponKeys;
    TArray<FTransform> BindBoneTransforms;
    TArray<FTransform> BindBoneLocalTransforms;
    TArray<FTransform> InverseBindBoneTransforms;
    TArray<FTransform> CurrentBoneTransforms;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UCapsuleComponent>> UnrealRagdollBodies;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UPhysicsConstraintComponent>> UnrealRagdollConstraints;
    TArray<int32> UnrealRagdollDriverBoneIndices;
    TArray<int32> UnrealRagdollBoneToBodyIndices;
    TArray<FTransform> UnrealRagdollBoneRelativeToBodyTransforms;
    TArray<int32> BoneEvaluationOrder;
    TArray<ERedFactionAnimationPositionInterpretation> PerBoneAnimationPositionInterpretations;
    TArray<ERedFactionAnimationRotationInterpretation> PerBoneAnimationRotationInterpretations;
    TMap<FString, FString> StateAnimationFileNames;
    TMap<FString, FString> ActionAnimationFileNames;
    TMap<FString, FString> ActionSoundSetNames;
    FRedFactionSharedAnimationMap StateAnimations;
    FRedFactionSharedAnimationMap ActionAnimations;
    TArray<FActiveBodyAnimationRecord> ActiveBodyAnimationRecords;
    TMap<FString, FVector2D> StateFootstepTriggerFrames;
    TMap<FString, float> CharacterDamageTypeFactors;
    TSharedPtr<const FRedFactionCharacterCollisionSphereBindings> CharacterCollisionSphereBindings;
    mutable TSharedPtr<FRedFactionCharacterPhysicalSphereOwner> DecodedPhysicalSphereOwner;
    TSharedPtr<const FRedFactionVirtualFileSourceIdentity> PhysicalGameplayClassSource;
    FString PhysicalGameplayClassName;
    uint32 PhysicalGameplayProjectionMask = 0;
    mutable FString OriginalAIWeaponActionBindingDiagnostic;
    uint64 CharacterVisualLoadSerial = 0;
    uint64 CharacterAnimationRefreshSerial = 0;
    uint64 BodyActionStartRevision = 0;
    FRedFactionSharedAnimationAsset IdleAnimation;
    FRedFactionSharedAnimationAsset WalkAnimation;
    FRedFactionSharedAnimationAsset RunAnimation;
    UPROPERTY(Transient)
    FString RequestedAuthoredEntityClass;

    FString LoadedCharacterName;
    FString LoadedCharacterMeshFileName;
    FString NativeCorpseModelFileNameOverride;
    FString LoadedCharacterEntityType;
    FString LoadedCharacterAnimEntityType;
    FString LoadedCharacterMeshEntityType;
    FString LoadedAnimationSourceEntityType;
    FString LoadedWeaponArchetypeEntityType;
    FString LoadedArchetypeDefaultPrimaryWeaponName;
    FString LoadedArchetypeDefaultSecondaryWeaponName;
    FString LoadedArchetypeDefaultMeleeWeaponName;
    FString IdleAnimationFileName;
    FString WalkAnimationFileName;
    FString RunAnimationFileName;
    FString LowPainSoundSetName;
    FString MediumPainSoundSetName;
    FString DeathSoundSetName;
    FString DeathDebrisFilename;
    FString DeathExplosionVclipName;
    float DeathExplosionRadiusRfUnits = 0.0f;
    FVector DeathExplosionLocalOffsetRfUnits = FVector::ZeroVector;
    FVector LastDeathExplosionWorldLocation = FVector::ZeroVector;
    TArray<FString> FootstepSoundSetNames;
    // RF Entity+0x810 bit8 suppresses only the ordinary cyclic-state scheduler.
    bool bScriptedStateSchedulerSuppressed = false;
    bool bScriptedCyclicBaseCleared = false;
    bool bScriptedCustomStateActive = false;
    bool bCancelScriptedPendingState = false;
    FRedFactionSharedAnimationAsset ScriptedFileActionAsset;
    FString OriginalAIIdleActionKey;
    bool bPresentingScriptedAnimation = false;
    TArray<FString> ScriptedCyclicStateKeys;
    FString ActiveStateAnimationKey;
    FString PreviousStateAnimationKey;
    FString DominantStateAnimationKey;
    FString ActiveAnimationKey;
    FString ActiveActionKey;
    FString EquippedWeaponPreviousStateKey;
    FString EquippedWeaponActiveStateKey;
    FString EquippedWeaponResolvedMeshFileName;
    FString EquippedWeaponSilencerMeshFileName;
    FString EquippedWeaponFpgunDefinitionName;
    FString EquippedWeaponFpgunHandTextureFileName;
    FString EquippedWeaponFpgunForearmTextureFileName;
    FString EquippedWeaponFpgunBicepTextureFileName;
    int32 EquippedWeaponIndex = INDEX_NONE;
    struct FDecodedOriginalAISelectedWeaponSlot
    {
        int32 NativeIndex = INDEX_NONE;
        FString WeaponName;
        TSharedPtr<const FRedFactionVirtualFileSourceIdentity> Source;
        uint64 LifeSerial = 0;
        int64 SourceEntityUid = 0;
        TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
        int64 LevelGeneration = INDEX_NONE;
        bool bAvailable = false;
    };
    FDecodedOriginalAISelectedWeaponSlot NativeSelectedWeaponSlots[2];
    uint64 NativeSelectedWeaponLifeSerial = 1;
    uint64 NativeSelectedWeaponMutationSerial = 0;
    bool bNativeSelectedWeaponSlotsAwaitingAuthoredBind = false;
    void InvalidateDecodedOriginalAISelectedWeaponSlots();
    void InitializeDecodedOriginalAISelectedWeaponSlots(bool bAwaitingAuthoredBind = false);
    void BindDecodedOriginalAISelectedWeaponSource(int64 PreviousSourceEntityUid);
    bool WriteDecodedOriginalAISelectedWeapon(bool bSecondary, const FString& WeaponName);
    bool CommitDecodedOriginalAISelectedWeapon(bool bSecondary, int32 NativeIndex,
        const FString& WeaponName, const FRedFactionVirtualFileSourceIdentity& Source);
    bool IsDecodedOriginalAISelectedWeaponSlotCurrent(bool bSecondary) const;
    void ApplyDecodedOriginalAISelectedWeaponSnapshot(bool bSecondary, bool bAvailable,
        int32 NativeIndex, const FString& WeaponName);
    bool BuildDecodedSelectedWeaponPresentation(FRedFactionOwnedWeapon& OutWeapon, FString& OutError);
    int32 AutoSelectionProcessedExhaustedWeaponIndex = INDEX_NONE;
    int32 WeaponSelectorOwnedWeaponIndex = INDEX_NONE;
    double WeaponSelectorExpirationTimeSeconds = 0.0;
    bool bWeaponSelectorOpen = false;
    bool bPlayerWeaponHolstered = false;
    //Compatibility inventory only. Native counters live in indexed records
    //and the sole32-reserve owner below, without name-keyed mirrors.
    TMap<FString, int32> WeaponAmmoPoolsByKey;
    struct FDecodedNativeInventoryOwner;
    TSharedPtr<FDecodedNativeInventoryOwner> NativeInventoryOwner;
    bool bNativeInventoryMode = false;
    bool InitializeDecodedNativeInventory(FString& OutError);
    bool IsDecodedNativeInventoryCurrent() const;
    bool GrantDecodedNativeWeapon(int32 NativeWeaponIndex, int32 Quantity, FString& OutError,
        uint64* OutCounterRevision = nullptr, uint64* OutSelectionMutation = nullptr, bool* OutPrefixCommitted = nullptr);
    bool ShouldRequireDecodedNativeFireAmmo(int32 NativeWeaponIndex, bool bAltFire) const;
    bool ApplyDecodedOriginalAIPickupRecovery(FString& OutError);
    void AdvanceDecodedNativeInventoryRevision();
    bool CaptureDecodedNativeInventory(RedFactionNativeInventory::FState& OutState, uint64* OutCounterRevision = nullptr) const;
    bool CommitDecodedNativeInventory(const RedFactionNativeInventory::FState& State,
        uint64 ExpectedLife, uint64 ExpectedSelectionMutation, uint64 ExpectedCounterRevision);
    int32 GetWeaponReserveAmmo(const FRedFactionOwnedWeapon& Weapon, bool bRawNative = false) const;
    void SetWeaponReserveAmmo(const FRedFactionOwnedWeapon& Weapon, int32 Value);
    bool IsDecodedNativeInventoryMode() const { return bNativeInventoryMode; }
    int32 NativeClipDrainWeaponIndex = INDEX_NONE;
    uint64 NativeClipDrainLifeSerial = 0;
    uint64 NativeClipDrainSelectionMutation = 0;
    uint64 NativeReloadLifeSerial = 0;
    uint64 NativeReloadRevision = 0;
    int32 ReloadWeaponIndex = INDEX_NONE;
    int32 PendingReloadLoadedAmmo = 0;
    int32 PendingReloadReserveAmmo = 0;
    double WeaponReloadCompletionTimeSeconds = 0.0;
    double WeaponReloadZeroDrainTimeSeconds = 0.0;
    double WeaponReloadClipEjectTimeSeconds = 0.0;
    double WeaponShellEjectTimeSeconds = -1.0;
    FString WeaponShellEjectWeaponName;
    TSharedPtr<FRedFactionVirtualFileSourceIdentity> WeaponShellEjectSourceIdentity;
    double NextWeaponClipDrainTimeSeconds = 0.0;
    double WeaponClipDrainActivityEndTimeSeconds = 0.0;
    bool bWeaponClipDrainAltMode = false;
    FString WeaponClipDrainWeaponName;
    float AnimationTimeSeconds = 0.0f;
    float PreviousStateAnimationTimeSeconds = 0.0f;
    float StateCyclicPhase01 = 0.0f;
    float EquippedWeaponAnimationTimeSeconds = 0.0f;
    float EquippedWeaponStateCyclicPhase01 = 0.0f;
    FRedFactionFpgunActionRecord EquippedWeaponActionRecord;
    FRedFactionWeaponHoldingPresentationState WeaponHoldingPresentation;
    FTransform LastValidFirstPersonWeaponRelativeTransform = FTransform::Identity;
    FTransform LastValidWorldWeaponRelativeTransform = FTransform::Identity;
    int32 EquippedWeaponStateTransitionElapsedTicks = 0;
    float EquippedWeaponLoopFireHoldSeconds = 0.0f;
    float EquippedWeaponIdleVariantCooldownSeconds = 0.0f;
    float EquippedWeaponZoomFactor = 0.0f;
    float EquippedWeaponZoomBaseFieldOfView = 90.0f;
    float EquippedWeaponScannerBaseFieldOfView = 90.0f;
    float EquippedWeaponFirstPersonFieldOfView = 90.0f;
    float EquippedWeaponSplitScreenFirstPersonFieldOfView = 90.0f;
    FVector EquippedWeaponFirstPersonOffset = FVector::ZeroVector;
    FVector EquippedWeaponSplitScreenFirstPersonOffset = FVector::ZeroVector;
    FVector2D FirstPersonWeaponGoalSwayRadians = FVector2D::ZeroVector;
    FVector2D FirstPersonWeaponCurrentSwayRadians = FVector2D::ZeroVector;
    float AttackStateHoldSeconds = 0.0f;
    float IdleVariantCooldownSeconds = 0.0f;
    float AnimationUpdateAccumulatorSeconds = 0.0f;
    float StateTransitionTotalSeconds = 0.0f;
    float StateTransitionElapsedSeconds = 0.0f;
    FVector FirstPersonStandingEyeOffset = FVector(0.0f, 0.0f, 64.0f);
    FVector FirstPersonCrouchedEyeOffset = FVector(0.0f, 0.0f, 64.0f);
    float FirstPersonCrouchEyeBlendAlpha = 0.0f;
    float FirstPersonCapsuleCrouchAdjustment = 0.0f;
    float MinimumFirstPersonPitchDegrees = -90.0f;
    float MaximumFirstPersonPitchDegrees = 90.0f;
    float RetailMaximumRotationalVelocityRadiansPerSecond = 3.0f;
    float RetailRotationalAccelerationRadiansPerSecondSquared = 2.0f;
    float RetailKeyboardTurnInput = 0.0f;
    float RetailKeyboardLookInput = 0.0f;
    float RetailKeyboardTurnAccumulator = 0.0f;
    float RetailKeyboardLookAccumulator = 0.0f;
    FBox VisualMeshLocalBounds = FBox(EForceInit::ForceInit);
    float VisualMeshZOffset = 0.0f;
    FDelegateHandle GraphicsPipelineChangedHandle;
    bool bPendingWorldReentryGraphicsRefresh = false;
    float OriginalProjectedShadowVertexAlpha = -1.0f;
    FRedFactionOriginalProjectedShadowGeometryKey OriginalProjectedShadowGeometryCacheKey;
    TWeakObjectPtr<AActor> OriginalShadowReceiverTickOwner;
    TArray<FVector> OriginalProjectedShadowCachedPositions;
    TArray<int32> OriginalProjectedShadowCachedIndices;
    TArray<FVector> OriginalProjectedShadowCachedNormals;
    TArray<FVector2D> OriginalProjectedShadowCachedUV0;
    TArray<FLinearColor> OriginalProjectedShadowCachedVertexColors;
    float VisualMeshLodSwitchHysteresis = 75.0f;
    float AnimationUpdateIntervalSeconds = 0.0f;
    float PreviewEnemyPauseSeconds = 0.0f;
    float PreviewEnemyRetargetSeconds = 0.0f;
    float PreviewEnemyStuckSeconds = 0.0f;
    float PreviewEnemyActionThinkSeconds = 0.0f;
    float PreviewEnemyInterestRetargetSeconds = 0.0f;
    float PreviewEnemyCombatForgetSeconds = 0.0f;
    float PreviewEnemyCombatFireThinkSeconds = 0.0f;
    float PreviewEnemyCombatStrafeSeconds = 0.0f;
    float PreviewEnemyCombatWeaponThinkSeconds = 0.0f;
    float PreviewEnemyCombatTargetThinkSeconds = 0.0f;
    float PreviewEnemyAltAICoverHoldSeconds = 0.0f;
    float PreviewEnemyDesiredMoveSpeed = 340.0f;
    float DamageReactionCooldownSeconds = 0.0f;
    float DamageFlinchCooldownSeconds = 0.0f;
    float DamageFlinchActionLockSeconds = 0.0f;
    float HUDDirectionalDamageAlpha[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    FColor HUDScreenTintColor = FColor::Black;
    int32 HUDScreenTintAlpha = 0;
    uint8 HUDScreenTintInitialAlpha = 0;
    uint32 HUDScreenTintSequence = 0;
    uint32 LastAppliedHUDScreenTintSequence = 0;
    int32 PreviewEnemyCombatStrafeDirection = 1;
    int32 AnimationAloneRecordIndex = INDEX_NONE;
    int32 AnimationToFreezeRecordIndex = INDEX_NONE;
    int32 LoadedCharacterResolvedIndex = INDEX_NONE;
    bool bAnimationTracksUseLocalSpace = false;
    bool bAnimationPositionsUseAlternativeDecode = false;
    ERedFactionAnimationPositionInterpretation AnimationPositionInterpretation = ERedFactionAnimationPositionInterpretation::Absolute;
    ERedFactionAnimationRotationInterpretation AnimationRotationInterpretation = ERedFactionAnimationRotationInterpretation::Absolute;
    bool bEquippedWeaponUsesFirstPersonMesh = false;
    bool bHasWeaponVisualPresentationRole = false;
    bool bWeaponVisualPresentationRequestedFirstPerson = false;
    bool bHasLastValidFirstPersonWeaponRelativeTransform = false;
    bool bHasLastValidWorldWeaponRelativeTransform = false;
    bool bHasEquippedWeaponFirstPersonOffset = false;
    bool bHasEquippedWeaponSplitScreenFirstPersonOffset = false;
    bool bHasEquippedWeaponFirstPersonFieldOfView = false;
    bool bHasEquippedWeaponSplitScreenFirstPersonFieldOfView = false;
    bool bEquippedWeaponAnimationReady = false;
    double NextPrimaryFireAllowedTimeSeconds = 0.0;
    double NextAltFireAllowedTimeSeconds = 0.0;
    double SpawnProtectionEndServerTimeSeconds = 0.0;
    double CombatDeathTimeSeconds = -1.0;
    double DeathFinalizationTimeSeconds = -1.0;
    double LastPresentedCombatDeathTimeSeconds = -1.0;
    double NextWeaponVisualRoleRefreshTimeSeconds = 0.0;
    double PreviewEnemyTargetAcquiredTimeSeconds = -1.0;
    double PreviewEnemyTargetLastSeenTimeSeconds = -1.0;
    double PreviewEnemyTargetLastDamageTimeSeconds = -1.0;
    bool bCharacterSelectionFallbackUsed = false;
    bool bHasDecodedFirstPersonStandingEyeOffset = false;
    bool bHasDecodedFirstPersonCrouchedEyeOffset = false;
    bool bUseMultiplayerWeaponRules = false;
    UPROPERTY(Replicated)
    bool bLocalMultiplayerBot = false;
    UPROPERTY(Replicated)
    ERedFactionMultiplayerBotSkill LocalMultiplayerBotSkill = ERedFactionMultiplayerBotSkill::Normal;
    bool bPreviewEnemy = false;
    bool bCharacterVisualLoaded = false;
    bool bRuntimeMemoryReleased = false;
    bool bOriginalProjectedShadowBuildAttempted = false;
    bool bPreviewWorldPaused = false;
    uint64 ImportedTriggerMotionFrame = MAX_uint64;
    TArray<FRedFactionTriggerMotionSegment> ImportedTriggerMotionSegments;
    bool bRequestedPreviewWorldPaused = false;
    bool bMissionInactive = false;
    bool bRequestedActorHidden = false;
    bool bRequestedActorCollision = true;
    void SetPreviewActivitySuppressed(bool bSuppressed);
    void RetirePreviewPauseTickOwnership();
    void ReleasePreviewPauseControllerTick();
    TWeakObjectPtr<UCharacterMovementComponent> PreviewPauseMovementComponent;
    TWeakObjectPtr<AController> PreviewPauseController;
    bool bPreviewPauseTickSnapshotValid = false;
    bool bPreviewPauseRestoreInProgress = false;
    bool bPreviewPauseActorTickWasEnabled = false;
    bool bPreviewPauseMovementTickWasEnabled = false;
    bool bPreviewPauseControllerTickWasEnabled = false;
    uint8 PreviewPauseMovementMode = MOVE_None;
    bool bPreviewEnemyHasMoveTarget = false;
    bool bPreviewEnemyHasCombatTarget = false;
    bool bPreviewEnemyCombatHasLineOfSight = false;
    bool bPreviewEnemyAltAITakingCover = false;
    bool bPreviewEnemyAltAIHasTacticalDestination = false;
    bool bPreviewEnemyWeaponReady = false;
    bool bPreviewEnemyWeaponReadinessTransitionsSuppressed = false;
    EPreviewEnemyWeaponReadinessTransition PreviewEnemyWeaponReadinessTransition =
        EPreviewEnemyWeaponReadinessTransition::None;
    bool bLifeInitialized = false;
    bool bArmorInitialized = false;
    bool bMultiplayerRulesInitialized = false;
    bool bMultiplayerFallDamageEnabled = true;
    friend class FRedFactionMoverOccupancyWorldTest;
    friend class FRedFactionMissionProtectionTest;
    friend class FRedFactionMissionUnHideTest;
    friend class FRedFactionTriggerGeometryWorldTest;
    friend class FRedFactionTriggerUseWorldTest;
    bool bCombatDead = false;
    bool bDeathPresentationFinalized = false;
    bool bDeathPresentationHidden = false;
    bool bDeathFinalizationEffectsPresented = false;
    bool bMultiplayerCorpsePresentation = false;
    bool bRetainedCorpseRetiring = false;
    bool bUnrealRagdollActive = false;
    bool bUnrealRagdollPoseDirty = false;
    bool bUnrealRagdollWasAwake = false;
    bool bCorpseRetirementVisualPrepared = false;
    uint32 UnrealRagdollPoseRevision = 0;
    uint32 LastAppliedUnrealRagdollImpulseSequence = 0;
    FVector LastDeathRagdollLinearVelocity = FVector::ZeroVector;
    float RetainedCorpseLife = 0.0f;
    double RetainedCorpseCreationTimeSeconds = -1.0;
    double RetainedCorpseRetirementStartServerTimeSeconds = -1.0;
    bool bHoldingLastActionFrame = false;
    bool bDecodedWeaponDamageDisabled = false;
    bool bMissionDamageProtected = false;
    UPROPERTY(ReplicatedUsing=OnRep_DeveloperInfiniteAmmoEnabled)
    bool bDeveloperInfiniteAmmoEnabled = false;
    UPROPERTY(ReplicatedUsing=OnRep_DeveloperNoClipEnabled)
    bool bDeveloperNoClipEnabled = false;
    bool bDeveloperInfiniteAmmoApplied = false;
    bool bDeveloperNoClipApplied = false;
    bool bDeveloperNoClipAscending = false;
    bool bDeveloperNoClipDescending = false;
    TEnumAsByte<EMovementMode> DeveloperNoClipPreviousMovementMode = MOVE_Walking;
    uint8 DeveloperNoClipPreviousCustomMovementMode = 0;
    ECollisionEnabled::Type DeveloperNoClipPreviousCapsuleCollision =
        ECollisionEnabled::QueryAndPhysics;
    bool bDeveloperNoClipPreviousActorCollisionEnabled = true;
    float DeveloperNoClipPreviousMaxFlySpeed = 600.0f;
    float DeveloperNoClipPreviousBrakingDecelerationFlying = 0.0f;
    bool bPreviewEnemyWeaponBurstActive = false;
    bool bPreviewEnemyWeaponBurstAltMode = false;
    bool bContinuousWeaponFireActive = false;
    bool bContinuousWeaponFireAltMode = false;
    bool bEquippedWeaponZoomingIn = false;
    bool bEquippedWeaponZoomingOut = false;
    bool bEquippedWeaponScannerActive = false;
    bool bMachinePistolSpecialModeActive = false;
    uint8 SuccessfulDrillerGeomodContactCount = 0;
    uint32 LastAppliedCombatSnapshotRevision = 0;
    uint32 LastPresentedWeaponHoldingSequence = 0;
    uint32 LastPresentedContinuousWeaponSequence = 0;
    uint32 LastPresentedBurstWeaponSequence = 0;
    uint32 ObservedEntityCreateIdentity = 0;
    uint32 LastPresentedRespawnSequence = 0;
    uint32 LastPresentedEntityCreateSoundSequence = 0;
    uint32 PendingEntityCreateSoundSequence = 0;
    FTimerHandle EntityCreateSoundTimerHandle;
    uint32 LastPresentedMultiplayerCorpseSequence = 0;
    uint32 PreviewEnemyCombatTargetRevision = 0;
    // Host observation receipt, independent of RF's changed-target identity.
    // Never reset on source/body reuse: pending callback callers must expire.
    uint64 PreviewEnemyCombatObservationRevision = 0;
    bool bRespawnPresentationWaitingForLevelGeneration = false;
    bool bRespawnPresentationForcedAlwaysRelevant = false;
    FString LastReplicatedPresentedWeaponName;
    FRedFactionContinuousWeaponPresentationState ContinuousWeaponPresentation;
    FRedFactionBurstWeaponPresentationState BurstWeaponPresentation;
    FString ActiveContinuousWeaponName;
    FString ActiveContinuousWeaponStopSoundSet;
    FString ActiveEquippedWeaponZoomName;
    FString ActiveEquippedWeaponScannerName;
    FString ActivePreviewEnemyBurstWeaponName;
    int32 PreviewEnemyBurstRoundsRemaining = 0;

    UPROPERTY(Transient)
    TObjectPtr<USoundWaveProcedural> ActiveCombatSoundWave;

    UPROPERTY(Transient)
    TObjectPtr<USoundWaveProcedural> ActiveFootstepSoundWave;

    UPROPERTY(Transient)
    TObjectPtr<USoundWaveProcedural> ActiveWeaponOneShotSoundWave;

    UPROPERTY(Transient)
    TObjectPtr<USoundWaveProcedural> ActiveWeaponActionSoundWave;

    UPROPERTY(Transient)
    TObjectPtr<USoundWaveProcedural> ActiveWeaponLoopSoundWave;

    bool bStateTriggerElapsed[2] = { false, false };
    int32 PreviewEnemyHomeRespawnIndex = INDEX_NONE;
    int32 PreviewEnemyPathPointIndex = INDEX_NONE;
    int64 PreviewEnemySourceEntityUid = 0;
    int32 PreviewEnemyOriginalAlarmEventUid = INDEX_NONE;
    int32 PreviewEnemyOriginalFriendlinessCode = INDEX_NONE;
    // Common-object constructor4B7E00 uses1 without an inherited source. This
    // numeric ownership is independent of AI source binding and multiplayer team.
    int32 NativeCommonFriendlinessCode = 1;
    // The represented native flags start clear. Only evidence-backed writers
    // may assign raw entityFlags2 bits; bit0x20 is not a generic god-mode flag.
    uint32 NativeBurnEntityFlags2 = 0;
    //4B7E00 common+200 starts-1; zero is this world-local identity adapter's null.
    //Attached-use/vehicle transition writers remain unported.
    uint64 NativeAttachedUseCommonIdentity = 0;
    //Availability receipt for existing mode520/flags7D0, not parallel values.
    //The common allocation lifetime survives ordinary visual/AI refreshes.
    struct FNativeAITargetConstructorReceipt
    {
        TWeakObjectPtr<URedFactionBurnWorldSubsystem> Registry;
        TWeakObjectPtr<UWorld> World;
        uint64 CommonIdentity = 0;
        uint64 RegistryIdentity = 0;
        TSharedPtr<const FRedFactionVirtualFileSourceIdentity> Source;
        FString ClassName;
        uint32 FlagsKnownMask = 0;
        bool bModeKnown = false;
    };
    TSharedPtr<const FNativeAITargetConstructorReceipt> NativeAITargetConstructorReceipt;
    // Immutable RFL placement; only an authored native matrix establishes it.
    TSharedPtr<const FRedFactionLevelEntity> NativeFacingPlacement;
    TSharedPtr<const FRedFactionNativeConstructorRoomReceipt> NativeConstructorRoomReceipt;
    mutable TSharedPtr<FRedFactionCharacterNativeFacingOwner> NativeFacingOwner;
    TSharedPtr<FRedFactionCharacterNativeCommonProtectionOwner> NativeCommonProtectionOwner;
    TSharedPtr<FRedFactionCharacterNativeClassProtectionSeed> NativeClassProtectionSeed;
    bool RefreshDecodedCommonProtection(bool bAllowUnregisteredBirth, FString& OutError, bool bRequireCommonOwner, bool bAdmissionRead);
    // Host interruption metadata; never a second native numeric-mode owner.
    bool bOriginalAIAlarmOperationInterrupted = false;
    uint64 OriginalAIAlarmInterruptedDirective = 0;
    FString OriginalAIAlarmLastDiagnostic;
    bool bNativeBurnPlayerFlag = false;
    bool bNativeBurnPlayerRecord = false;
    int32 NativeBurnDeathActionPreselection = INDEX_NONE;
    TWeakObjectPtr<AActor> DecodedDeathSourceIdentity;
    int32 PreviewEnemyOriginalFieldOfViewDegrees = 180;
    //Availability of the retained RFL source operand, including during
    //Configure callbacks before the rest of the authored AI is published.
    bool bPreviewEnemyHasOriginalSourceFieldOfView = false;
    int32 PreviewEnemyOriginalNumericAIMode = INDEX_NONE;
    int32 PreviewEnemyOriginalSecondaryNumericState = INDEX_NONE;
    // Canonical missing operands of40A1B0/40A230. Storage defaults are not
    // native initialization claims; only the corresponding known bit admits use.
    int32 PreviewEnemyOriginalModeTimeSeconds = 0;
    int32 PreviewEnemyOriginalModeArgument0 = INDEX_NONE;
    int32 PreviewEnemyOriginalModeArgument1 = INDEX_NONE;
    int32 PreviewEnemyOriginalSecondaryTimeSeconds = 0;
    bool bPreviewEnemyOriginalModeTimeKnown = false;
    bool bPreviewEnemyOriginalModeArgument0Known = false;
    bool bPreviewEnemyOriginalModeArgument1Known = false;
    bool bPreviewEnemyOriginalSecondaryTimeKnown = false;
    // Host callback fence, advanced even for duplicate secondary writes.
    uint64 PreviewEnemyOriginalModeValuesRevision = 0;
    FRedFactionOriginalAISavedState PreviewEnemyOriginalSavedAIState;
    struct FOriginalAIPanicState;
    struct FOriginalAIConstructorOperands;
    TSharedPtr<FOriginalAIConstructorOperands> PendingOriginalAIConstructorOperands;
    //Entity+1370 belongs to the common body, independently of the AI route
    //owner. The registry identity prevents respawn/source reuse from borrowing
    //an earlier body's clock or constructor RNG result.
    TWeakObjectPtr<URedFactionBurnWorldSubsystem> NativeOriginalIdleVariationRegistry;
    uint64 NativeOriginalIdleVariationBodyIdentity = 0;
    int32 NativeOriginalIdleVariationDeadline = -1;
    bool bNativeOriginalIdleVariationDeadlineKnown = false;
    TSharedPtr<const FOriginalAIImportedBirthContext> ImportedOriginalAIBirth;
    TSharedPtr<const FOriginalAIImportedBirthContext> ImportedAIStartupSuppressionOwner;
    struct FOriginalAICanonicalWriteLease
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
        TSharedPtr<FOriginalAIPanicState> PanicOwner;
        uint64 Life = 0;
        uint64 SelectedLife = 0;
        uint64 Directive = 0;
        uint64 ValuesRevision = 0;
        uint64 Publication = 0;
        int64 Generation = INDEX_NONE;
        int64 SourceUid = 0;
        explicit FOriginalAICanonicalWriteLease(const ARedFactionBrowserCharacter& Body);
        bool LocalCurrent(const ARedFactionBrowserCharacter& Body) const;
        bool Current(const ARedFactionBrowserCharacter& Body) const;
        void AcceptImmediateSelfWrite(const ARedFactionBrowserCharacter& Body);
        bool AcceptModeWrite(const ARedFactionBrowserCharacter& Body);
        bool AcceptSecondaryWrite(const ARedFactionBrowserCharacter& Body);
    };
    ERedFactionOriginalAIRouteResult RunDecodedOriginalAIDirectedRoute(bool bUpdate,
        const FVector3f& Destination, TFunctionRef<bool(FVector3f&)> ReadCurrentDestination,
        FOriginalAICanonicalWriteLease& Lease, FVector3f& OutRawTarget, FString& OutError);
    bool ResetDecodedOriginalAIRoute(FOriginalAICanonicalWriteLease& Lease, FString& OutError);
    FRedFactionOriginalAIGotoResult RunDecodedOriginalAIGotoEntry(
        const FVector3f& RawDestination, uint8 Boolean0, uint8 Boolean1,
        uint8 Integer0EqualsOne, uint8 Integer1EqualsOne,
        FOriginalAICanonicalWriteLease& Lease);
    FRedFactionOriginalAIGotoResult TickDecodedOriginalAIGoto(float DeltaSeconds);
    FRedFactionOriginalAIGotoResult CompleteDecodedOriginalAIGotoArrival(
        FOriginalAICanonicalWriteLease& Lease);
    void CancelDecodedOriginalAITrackedBodyAction();
    struct FDecodedSelectedWeaponDropBackend;
    TSharedPtr<FOriginalAIPanicState> OriginalAIPanicState;
    uint64 OriginalAIPanicLifeSerial = 0;
    TSharedPtr<FDecodedEntitySpeechOwner> DecodedEntitySpeechOwner;
    // Independent from AI directives, mesh reloads, and native speech timers.
    uint64 DecodedEntitySpeechLifeSerial = 0;
    uint8 PreviewEnemyOriginalRawAIModeOption = 0;
    // Host callback ownership; never reset across source reuse.
    uint64 PreviewEnemyOriginalDirectiveRevision = 0;
    //Sole represented Entity+7D0 flags, including sight20000/40000.
    uint32 PreviewEnemyOriginalGotoOwnerFlagMask = 0;
    // Opaque native409950 store. No speed or physics meaning is inferred.
    float NativeOriginalArrivalScalar8C8 = 0.0f;
    bool bNativeOriginalArrivalScalarKnown = false;
    bool bPreviewEnemyHasOriginalSourceEntity = false;
    bool bPreviewEnemyOriginalGotoActive = false;
    bool bPreviewEnemyOriginalGotoReached = false;
    bool bPreviewEnemyOriginalGotoBoolean0 = false;
    bool bPreviewEnemyOriginalGotoBoolean1 = false;
    bool bPreviewEnemyOriginalGotoInteger0EqualsOne = false;
    bool bPreviewEnemyOriginalGotoInteger1EqualsOne = false;
    bool bPreviewEnemyOriginalInitialReadyState = false;
    bool bPreviewEnemyOriginalRuntimeAIEnabled = true;
    bool bPreviewEnemyOriginalPlayerOnlyTargets = false;
    bool bPreviewEnemyOriginalInitialWeaponHolstered = false;
    bool bPreviewEnemyOriginalUseCustomAttackRange = false;
    bool bPreviewEnemyOriginalHasAuthoredBlindPursuitTime = false;
    bool bPreviewEnemyOriginalHumanoidDefinition = false;
    bool bPreviewEnemyOriginalFireOutsideRange = false;
    bool bPreviewEnemyOriginalInitialUnholsterGate = false;
    bool bPreviewEnemyOriginalWeaponHolstered = false;
    bool bRetailMissionWeaponHolstered = false;
    bool bRetailMissionAIHolsterState = false;
    bool bPreviewEnemyOriginalUnholsterStarted = false;
    bool bPreviewEnemyOriginalUnholsterRequestActive = false;
    float PreviewEnemyOriginalAuthoredUnholsterDelaySeconds = 0.0f;
    float PreviewEnemyOriginalCustomAttackRangeCentimeters = 0.0f;
    float PreviewEnemyOriginalCustomAttackRangeRF = 0.0f;
    float PreviewEnemyOriginalBlindPursuitTimeSeconds = 0.0f;
    float PreviewEnemyOriginalUnholsterAnimationSecondsRemaining = 0.0f;
    float PreviewEnemyOriginalWeaponInHandSecondsRemaining = 0.0f;
    float PreviewEnemyOriginalGotoRouteRetrySeconds = 0.0f;
    FVector PreviewEnemyHomeLocation = FVector::ZeroVector;
    FVector PreviewEnemyOriginalGotoDestination = FVector::ZeroVector;
    FVector PreviewEnemyMoveTargetLocation = FVector::ZeroVector;
    FVector PreviewEnemyLastMovementSampleLocation = FVector::ZeroVector;
    FVector PreviewEnemyInterestLocation = FVector::ZeroVector;
    FVector PreviewEnemyCombatTargetLocation = FVector::ZeroVector;
    FVector PreviewEnemyAltAITacticalDestination = FVector::ZeroVector;
    TWeakObjectPtr<APawn> PreviewEnemyCombatTargetPawn;
    uint64 PreviewEnemyOriginalTargetCommonIdentity = 0;
    uint64 CaptureDecodedOriginalTargetCommonIdentity(const APawn* TargetPawn) const;
    struct FCorpsePresentationScope;
    void BeginDedicatedCorpsePresentation();
    bool PresentDecodedCorpseActionSnapshot();
    bool RetryPendingCorpsePresentation();
    uint64 CorpsePresentationOperationSerial = 0;
    bool bCorpsePresentationOperationInProgress = false;
    bool bCorpseSnapshotApplyInProgress = false;
    bool bDedicatedCorpseBeginPlayInProgress = false;
    bool bCorpseActionPresentationPending = false;
    bool bCorpseActionPresentationInProgress = false;
    bool bCorpseVisualRetryInProgress = false;
    double NextCorpseVisualRetryTimeSeconds = -1.0;
    TSharedPtr<FCorpsePresentationScope> CorpseLogicalRemovalOwner;
    uint8 CorpseLogicalRemovalCompletedSteps = 0;
    uint32 CorpseLogicalRemovalSequence = 0;
    bool bCorpseLogicalRemovalInProgress = false;
    uint64 CorpseRetirementVisualSerial = 0;
    bool bCorpseRetirementVisualOperationActive = false;
    TWeakObjectPtr<ARedFactionBrowserCharacter> RetainedDeathCorpseActor;
    TWeakObjectPtr<ARedFactionBrowserCharacter> DeathRagdollSourceActor;
    struct FOriginalAITargetAdmissionEntry
    {
        TWeakObjectPtr<APawn> CompatibilityPawn;
        uint64 CommonIdentity = 0;
        FOriginalAITargetAdmissionEntry() = default;
        FOriginalAITargetAdmissionEntry(TWeakObjectPtr<APawn> Pawn) : CompatibilityPawn(Pawn) {}
        FOriginalAITargetAdmissionEntry(TWeakObjectPtr<APawn> Pawn, uint64 Identity)
            : CompatibilityPawn(Pawn), CommonIdentity(Identity) {}
        APawn* Get() const { return CompatibilityPawn.Get(); }
        bool operator==(const FOriginalAITargetAdmissionEntry& Other) const
        { return CommonIdentity == Other.CommonIdentity && CompatibilityPawn == Other.CompatibilityPawn; }
    };
    TArray<FOriginalAITargetAdmissionEntry> PreviewEnemyOriginalTargetAdmissionOverrides;
    TWeakObjectPtr<ARedFactionImportedLevelActor> PreviewEnemyLevelActor;
    TWeakObjectPtr<ARedFactionImportedLevelActor> PendingImportedEntityReentryOwner;
    int64 PendingImportedEntityReentryUid = 0;
    int64 PendingImportedEntityReentryGeneration = INDEX_NONE;
    bool TryRestoreImportedEntityMissionBindingAfterWorldReentry();
    FBox PreviewEnemyLevelBounds = FBox(EForceInit::ForceInit);
    TArray<FVector> PreviewEnemyAnchorPoints;
    TArray<FVector> PreviewEnemyPathPoints;
    TArray<FPreviewEnemyRoomInfo> PreviewEnemyRooms;
};
