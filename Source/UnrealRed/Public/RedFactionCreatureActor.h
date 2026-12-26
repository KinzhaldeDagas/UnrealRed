#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionMissionOrder.h"
#include "RedFactionVehicleActor.h"
#include "RedFactionCreatureActor.generated.h"

class UAudioComponent;
class UPointLightComponent;
class ARedFactionBrowserCharacter;

enum class ERedFactionCreatureMove : uint8 { Fixed, Walk, Fly, Swim };

struct FRedFactionCreatureAction
{
    FString Animation;
    FString SoundSet;
};

/** An entity.tbl class that is neither a person nor a vehicle. Lengths are centimeters. */
struct FRedFactionCreatureClass
{
    struct FSphere
    {
        FString Name;
        float Factor = 1.0f;
        float Radius = 0.0f; // Zero: as the model says.
    };

    FString ClassName;
    FString MeshFilename;
    FString MaterialName;
    FString PrimaryWeapon;
    FString SecondaryWeapon;
    FString MeleeWeapon;
    FString MoveSound;
    FString PainSoundSet;
    FString DeathSoundSet;
    FString ExplodeAnimation;
    FString WarmupEffect;
    TArray<FString> Thrusters;
    TArray<FSphere> Spheres;
    TArray<FRedFactionClutterSkinDefinition> Skins;
    TMap<FString, float> DamageTypeFactors;
    TMap<FString, FString> States;
    TMap<FString, FRedFactionCreatureAction> Actions;
    // "fire_stand" of one weapon only, by the name of the weapon.
    TMap<FString, FRedFactionCreatureAction> WeaponActions;
    ERedFactionCreatureMove Move = ERedFactionCreatureMove::Fixed;
    float ExplodeRadius = 1.0f;
    float MoveSoundDistance = 4.0f;
    float MoveSoundVolume = 0.8f;
    float Life = 100.0f;
    float Speed = 0.0f;
    float SlowSpeed = 0.0f;
    float Acceleration = 0.0f;
    float TurnDegreesPerSecond = 0.0f;
    float CollisionRadius = 50.0f;
    float FieldOfView = 180.0f;
    float PursuitSeconds = 5.0f;
    // Bats and fish: they belong to the place and harm nobody.
    bool bAmbient = false;
    bool bCollides = true;
    bool bCollidesWithPlayer = false;
    bool bFiresOutsideRange = false;
    // The pedestal of an "Auto Turret" has no weapon. Its head does.
    bool bTurretHead = false;
};

/** What the creatures of one class share. */
struct FRedFactionCreatureModel
{
    FRedFactionCreatureClass Class;
    FRedFactionMeshAsset Mesh;
    FRedFactionFaithfulBoneSystem Bones;
    TMap<FString, TSharedPtr<FRedFactionAnimationAsset>> Animations;
    TMap<FString, TArray<FRedFactionMeshSection>> Effects;
    // The head of an automatic turret.
    FRedFactionMeshAsset Head;
    bool bSkinned = false;

    const FRedFactionAnimationAsset* FindAnimation(UObject* World, const FString& FileName);
};

/**
 * An animal, robot or automatic turret of a level: the entities that do not
 * have the skeleton of a person. It is damaged and removed like clutter, and
 * moves, looks and bites by itself.
 */
UCLASS()
class UNREALRED_API ARedFactionCreatureActor : public ARedFactionImportedMeshActor
{
    GENERATED_BODY()

public:
    ARedFactionCreatureActor();

    static bool IsCreatureClass(const FString& ClassName);
    static bool ReadClass(const FString& EntityTable, const FString& ClassName, FRedFactionCreatureClass& OutClass);

    void Configure(const TSharedRef<FRedFactionCreatureModel>& InModel, const FRedFactionVehicleWeapon& InPrimary,
        const FRedFactionVehicleWeapon& InSecondary, const FRedFactionVehicleWeapon& InMelee, int32 InFriendliness, int32 InMode,
        float InFieldOfView);

    const FRedFactionCreatureClass& GetCreatureClass() const { return Model->Class; }
    FTransform GetFrame() const;
    void PlaceFrame(const FVector& Location, const FQuat& Rotation);
    // The middle of the body, which is what others see and shoot at.
    FVector GetMiddle() const;

    int32 GetFriendliness() const { return Friendliness; }
    void SetFriendliness(int32 Code);
    // The mode of the level file: 0 does nothing, 2 follows its route.
    int32 GetMode() const { return Mode; }
    void SetMode(int32 NewMode);
    void GiveOrder(FRedFactionMissionOrder&& NewOrder);
    const FRedFactionMissionOrder& GetOrder() const { return Order; }
    bool PlayMissionAnimation(const FString& Token, bool bHold, const FString& FileName, bool bAction);
    void FireMissionShot(bool bSecondary);

    const AActor* GetTarget() const { return Target.Get(); }
    const FString& GetShownAnimation() const { return ShownAnimation; }
    FVector GetMotion() const { return Motion; }
    void RestoreLife(const float Life) { CurrentClutterLife = FMath::Clamp(Life, 1.0f, FMath::Max(MaximumClutterLife, 1.0f)); }
    // Dead since before anybody came.
    void LieDead();

    virtual void Tick(float DeltaSeconds) override;
    virtual bool BreaksWithoutPieces() const override { return true; }
    virtual bool IsLevelEntity() const override { return true; }
    virtual bool LeavesBody() const override { return Model.IsValid() && Model->Class.ExplodeAnimation.IsEmpty(); }
    virtual float GetHitFactor(const FString& DamageTypeName, const FVector& WorldPoint) const override;
    virtual void HandleHurt(float Damage, AActor* DamageSource) override;
    using ARedFactionImportedMeshActor::RefreshGraphicsPipelineVisual;
    virtual void RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline GraphicsPipeline) override;

protected:
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    struct FPlannedShot
    {
        float Seconds = 0.0f;
        int32 Weapon = 0;
        bool bFirst = false;
    };

    class ARedFactionImportedLevelActor* GetLevel() const;
    ARedFactionBrowserCharacter* GetListener() const;
    FRedFactionVehicleWeapon& GetWeapon(const int32 Index) { return Index == 1 ? Secondary : Index == 2 ? Melee : Primary; }

    void Think(float DeltaSeconds);
    void Look(float DeltaSeconds);
    bool Sees(const AActor& Other, bool bAnyDirection) const;
    void BecomeAlert(AActor* NewTarget);
    void CalmDown();
    void Fight(float DeltaSeconds);
    void Roam(float DeltaSeconds);
    bool FollowOrder(float DeltaSeconds);
    void SteerTo(const FVector& Goal, float Pace, float DeltaSeconds);
    void BeginAttack(int32 Weapon);
    void UpdateAttack(float DeltaSeconds);
    void Discharge(const FPlannedShot& Shot);
    void Move(float DeltaSeconds);
    void Turn(float DeltaSeconds);
    void TurnHead(float DeltaSeconds);
    void Fall(float DeltaSeconds);

    void PlayAction(const FRedFactionCreatureAction& Action, bool bHold = false, bool bSilent = false);
    void PlaySound(const FString& SoundSet) const;
    FString ChooseState() const;
    void Pose(float DeltaSeconds);
    void ApplyPose(const FRedFactionFaithfulAnimationPose& Pose, const FRedFactionAnimationAsset& Animation);
    void ShowThrusters();
    void FaceThrusters();
    void UpdateMoveSound(bool bWanted);
    FVector GetMuzzle(int32 Weapon);

    TSharedPtr<FRedFactionCreatureModel> Model;
    FRedFactionVehicleWeapon Primary;
    FRedFactionVehicleWeapon Secondary;
    FRedFactionVehicleWeapon Melee;
    FBox ModelBox = FBox(ForceInit);
    int32 Friendliness = 1;
    int32 Mode = 1;
    float FieldOfView = 180.0f;
    // Where it was put, and which way was up there.
    FVector Home = FVector::ZeroVector;
    FQuat Rest = FQuat::Identity;
    // Of its origin above the floor.
    float Height = 0.0f;
    float BodyRadius = 50.0f;

    TWeakObjectPtr<AActor> Target;
    FVector LastSeen = FVector::ZeroVector;
    float UnseenSeconds = 0.0f;
    float AlertSeconds = 0.0f;
    float LookSeconds = 0.0f;
    bool bSeesTarget = false;
    bool bAlert = false;

    FRedFactionMissionOrder Order;
    TArray<FVector> Path;
    int32 PathIndex = 0;
    float PathSeconds = 0.0f;
    FVector PathGoal = FVector::ZeroVector;
    float StuckSeconds = 0.0f;
    FVector RoamGoal = FVector::ZeroVector;
    float RoamSeconds = 0.0f;
    float FrightSeconds = 0.0f;

    FVector Wanted = FVector::ZeroVector;
    FVector Motion = FVector::ZeroVector;
    TOptional<FVector> LookAt;
    double Yaw = 0.0;
    double Pitch = 0.0;
    float FallSpeed = 0.0f;
    bool bSettled = false;

    TArray<FPlannedShot> Shots;
    float AttackSeconds = 0.0f;
    float AttackPause = 0.0f;
    int32 NextMuzzle = 0;
    float PainSeconds = 0.0f;
    float FlinchSeconds = 0.0f;

    // The action or scripted clip that covers the state.
    const FRedFactionAnimationAsset* ActionClip = nullptr;
    FString ActionName;
    float ActionTime = 0.0f;
    bool bActionHolds = false;
    FString CustomState;
    const FRedFactionAnimationAsset* ShownClip = nullptr;
    FString ShownAnimation;
    float StateTime = 0.0f;
    float PoseSeconds = 0.0f;
    float BlendSeconds = 0.0f;
    TArray<FTransform> LastLocal;
    TArray<FTransform> BlendFrom;
    TArray<FRedFactionFaithfulPropPointTransform> Points;
    bool bDead = false;

    FVector HeadAim = FVector::ForwardVector;
    float FlashSeconds = 0.0f;
    float HeadLightSeconds = 0.0f;
    TArray<FRedFactionMeshSection> HeadSections;
    TArray<TArray<FRedFactionMeshSection>> ThrusterSections;
    TArray<FVector> HeadMuzzles;

    UPROPERTY(Transient) TArray<TObjectPtr<UProceduralMeshComponent>> ThrusterMeshes;
    TArray<FString> ThrusterPoints;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Warmup;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Head;
    UPROPERTY(Transient) TObjectPtr<UPointLightComponent> Flash;
    UPROPERTY(Transient) TObjectPtr<UPointLightComponent> Fill;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> MoveSound;
};
