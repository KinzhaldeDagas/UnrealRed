#pragma once

#include "CoreMinimal.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionMissionOrder.h"
#include "RedFactionVehicleActor.generated.h"

class UAudioComponent;
class USpotLightComponent;
struct FRedFactionLevelEntity;

enum class ERedFactionVehicleMove : uint8 { Ground, Fly, Dive };

struct FRedFactionVehicleWeapon
{
    FRedFactionWeaponRuntimeProfile Profile;
    // Below zero: never runs out.
    int32 Rounds = -1;
    // What the dial shows when full.
    int32 MaximumRounds = 0;
    float WaitSeconds = 0.0f;
    int32 NextMuzzle = 0;
    bool bValid = false;
    // Works at arm's length: a drill, claws or teeth.
    bool bDrill = false;
    bool bContinuous = false;
    // How the creatures of a level use it. Lengths are centimeters.
    float AttackRange = 3000.0f;
    float Reach = 400.0f;
    TArray<float> ImpactDelays;
    int32 BurstCount = 1;
    float BurstDelay = 0.1f;
};

/** What entity.tbl says about a class whose $Use is "vehicle" or "turret". Lengths are centimeters. */
struct FRedFactionVehicleClass
{
    FString ClassName;
    FString MeshFilename;
    FString CockpitFilename;
    FString EngineSound;
    FString MoveSoundSet;
    FString EnterSoundSet;
    FString LeaveSoundSet;
    FString HurtSoundSet;
    FString ExplodeAnimation;
    FString PrimaryWeapon;
    FString SecondaryWeapon;
    // A gun on a stand, which turns but never moves.
    bool bTurret = false;
    FString CorpseFilename;
    FString RotateSoundSet;
    FString DeathSoundSet;
    TMap<FString, float> DamageTypeFactors;
    ERedFactionVehicleMove Move = ERedFactionVehicleMove::Ground;
    float ExplodeRadius = 4.0f;
    float EngineSoundDistance = 6.0f;
    float EngineSoundVolume = 0.7f;
    float Life = 400.0f;
    float Speed = 600.0f;
    float Acceleration = 300.0f;
    float TurnDegreesPerSecond = 70.0f;
    float UseRadius = 500.0f;
    float CollisionRadius = 100.0f;
};

/**
 * A driller, jeep, APC, submarine, fighter, shuttle or manned gun of a level.
 * It is damaged and removed like clutter. A player who gets in lends it their
 * own body: the body takes the vehicle's size and speed, so triggers, water,
 * enemies and saved games keep working (RedFactionBrowserCharacterVehicle.cpp).
 */
UCLASS()
class UNREALRED_API ARedFactionVehicleActor : public ARedFactionImportedMeshActor
{
    GENERATED_BODY()

public:
    ARedFactionVehicleActor();

    static bool ReadClass(const FString& EntityTable, const FString& ClassName, FRedFactionVehicleClass& OutClass);
    static bool ReadWeapon(const FString& WeaponTable, const FString& WeaponName, FRedFactionVehicleWeapon& OutWeapon);
    // True for the class names in entity.tbl that are vehicles.
    static bool IsVehicleClass(const FString& ClassName);

    void Configure(const FRedFactionVehicleClass& InClass, const FRedFactionVehicleWeapon& InPrimary,
        const FRedFactionVehicleWeapon& InSecondary, const FRedFactionMeshAsset& Model, int32 InFriendliness);

    const FRedFactionVehicleClass& GetVehicleClass() const { return Class; }
    ARedFactionBrowserCharacter* GetRider() const { return Rider.Get(); }
    int32 GetFriendliness() const { return Friendliness; }
    void SetFriendliness(const int32 Code) { Friendliness = Code; }
    // "Boarded" in the level: somebody of the level sits inside.
    bool IsOccupied() const { return bOccupied; }
    void SetOccupied(const bool bValue) { bOccupied = bValue && !Class.bTurret; }
    bool IsTurret() const { return Class.bTurret; }
    float GetGunPitch() const { return GunPitch; }
    // Turns the gun towards a direction as fast as it can.
    void AimTurret(const FVector& Direction, float DeltaSeconds);
    // Where somebody stands behind the gun; the middle of their body.
    FVector GetStandPlace(float HalfHeight) const;

    // A person of the level at the wheel. The player then takes the gun.
    void SetDriver(ARedFactionBrowserCharacter* NewDriver);
    ARedFactionBrowserCharacter* GetDriver() const { return Driver.Get(); }
    bool HasDriverLeft() const { return bDriverLeft; }
    void SetDriverLeft(const bool bValue) { bDriverLeft = bValue; }
    bool HasGunnerSeat() const { return bHasGunner; }
    bool IsRiderGunner() const { return bRiderGuns; }
    // Which seat of a jeep somebody at this place gets into.
    bool IsNearerGunnerSeat(const FVector& Place) const;
    // Carried by a mover, or its physics are off: it stays where it is put.
    bool IsHeld() const { return bCarried || bPhysicsOff; }
    void SetCarried(const bool bValue) { bCarried = bValue; }
    void SetPhysicsOff(const bool bValue) { bPhysicsOff = bValue; }
    bool IsPhysicsOff() const { return bPhysicsOff; }
    // The vehicle goes its own way and takes its rider along.
    bool LeadsRider() const { return bRiderGuns || IsHeld(); }

    void GiveOrder(FRedFactionMissionOrder&& NewOrder);
    void ClearOrder() { Order = FRedFactionMissionOrder(); }
    const FRedFactionMissionOrder& GetOrder() const { return Order; }
    // One step of the way; false once there is nowhere left to go.
    bool FollowOrder(float DeltaSeconds);

    void SetHeadlamps(bool bOn);
    bool AreHeadlampsOn() const { return bHeadlamps; }
    // The level's own frame of the model: X is ahead.
    FTransform GetFrame() const;
    void PlaceFrame(const FVector& Location, const FQuat& Rotation);
    FVector GetEye() const;
    FBox GetModelBox() const { return ModelBox; }
    FVector2D GetBodySize() const; // Radius and half height of the rider's body.

    void SetRider(ARedFactionBrowserCharacter* NewRider, bool bGunner = false);
    FVector GetRiderEye() const { return bRiderGuns ? GetFrame().TransformPosition(GunnerEye) : GetEye(); }
    void PlaceCockpit(const FVector& Eye, const FQuat& Rotation);
    // The gun in the hands of whoever stands behind it.
    void PlaceGun(const FVector& Eye, const FQuat& View);
    void Fire(bool bSecondary, const FVector& AimFrom, const FVector& AimDirection, ARedFactionBrowserCharacter* Listener);
    // One shot or blow by anything of the level that carries such a weapon.
    static void Shoot(AActor& Body, ARedFactionBrowserCharacter* Shooter, const FRedFactionVehicleWeapon& Weapon, const FVector& AimFrom,
        const FVector& AimDirection, const FVector& Muzzle, ARedFactionBrowserCharacter* Listener, bool bQuiet);
    void ReleaseTrigger() { bFiring = false; }
    int32 GetRounds(const bool bSecondary) const { return (bSecondary ? Secondary : Primary).Rounds; }
    float GetLifeShare() const { return MaximumClutterLife > 0.0f ? CurrentClutterLife / MaximumClutterLife : 1.0f; }
    void RestoreLife(const float Life) { CurrentClutterLife = FMath::Clamp(Life, 1.0f, FMath::Max(MaximumClutterLife, 1.0f)); }

    virtual void Tick(float DeltaSeconds) override;
    virtual bool BreaksWithoutPieces() const override { return true; }
    virtual bool IsLevelEntity() const override { return true; }

protected:
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    void Hunt(float DeltaSeconds, bool bMove);
    void PlaceDriver();
    void ManTurret(float DeltaSeconds);
    void CallTurretCrew(float DeltaSeconds);
    // The gun of a turret in its own frame. The actor only turns, the gun tilts.
    FTransform GetGunFrame() const;
    void PoseTurret();
    void UpdateDials();
    void LoadGun();
    void PoseGun(float DeltaSeconds);
    FVector GetMuzzle(FRedFactionVehicleWeapon& Weapon) const;
    void UpdateEngine();

    FRedFactionVehicleClass Class;
    FRedFactionVehicleWeapon Primary;
    FRedFactionVehicleWeapon Secondary;
    TArray<FVector> PrimaryMuzzles;
    TArray<FVector> SecondaryMuzzles;
    FVector EyePoint = FVector::ZeroVector;
    FVector DriverSeat = FVector::ZeroVector;
    FVector GunnerEye = FVector::ZeroVector;
    TArray<FVector> Lamps;
    FBox ModelBox = FBox(ForceInit);
    TWeakObjectPtr<ARedFactionBrowserCharacter> Rider;
    TWeakObjectPtr<ARedFactionBrowserCharacter> Driver;
    FRedFactionMissionOrder Order;
    int32 Friendliness = 1;
    float SecondsUntilLook = 0.0f;
    // Manned guns: who runs to it, how long it may take, and the pace of the bursts.
    TWeakObjectPtr<ARedFactionBrowserCharacter> Claimant;
    float ClaimSeconds = 0.0f;
    float CallSeconds = 0.0f;
    float UnseenSeconds = 0.0f;
    float BurstSeconds = 0.0f;
    float RotateSoundSeconds = 0.0f;
    float StandDistance = 97.0f;
    float GunHeight = 0.0f;
    float GunPitch = 0.0f;
    float ShownGunPitch = 0.0f;
    bool bSeesPlayer = false;
    bool bFiring = false;
    bool bOccupied = false;
    bool bDeathTold = false;
    bool bHasGunner = false;
    bool bRiderGuns = false;
    bool bDriverLeft = false;
    bool bCarried = false;
    bool bPhysicsOff = false;
    bool bHeadlamps = false;
    // Values the dials were painted with.
    FIntVector4 ShownDials = FIntVector4(-1, -1, -1, -1);
    TArray<FRedFactionMeshSection> DialSections;
    FRedFactionMeshAsset GunModel;
    FRedFactionFaithfulBoneSystem GunBones;
    FRedFactionAnimationAsset GunRest;
    FRedFactionAnimationAsset GunShot;
    float GunSeconds = 0.0f;
    bool bGunMoving = false;
    FVector RouteVelocity = FVector::ZeroVector;
    FVector HuntVelocity = FVector::ZeroVector;

    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Cockpit;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Dials;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Gun;
    UPROPERTY(Transient) TArray<TObjectPtr<USpotLightComponent>> Headlamps;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Engine;
};
