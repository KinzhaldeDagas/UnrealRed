#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionSecurityCameraActor.generated.h"

class APawn;
class UCameraComponent;
struct FRedFactionLevelEntity;

// A camera1/camera2 entity. It takes damage like clutter and has its place in
// the clutter list of the level. Once a monitor shows it, it turns, looks for
// the player and follows them (RF.exe AI mode 15).
UCLASS()
class UNREALRED_API ARedFactionSecurityCameraActor : public ARedFactionImportedMeshActor
{
    GENERATED_BODY()

public:
    static constexpr float SightDistance = 3000.0f;
    static constexpr float SweepPauseSeconds = 4.0f;
    // 0.3 rad/s.
    static constexpr float TurnDegreesPerSecond = 17.188734f;

    ARedFactionSecurityCameraActor();

    static bool IsCameraClass(const FString& ClassName);

    void Place(const FRedFactionLevelEntity& Entity, const FTransform& InLevelFrame);
    // A monitor started to show this camera.
    void Link() { bLinked = true; }
    bool IsLinked() const { return bLinked; }

    void Turn(float DeltaSeconds);
    // True when the time for the next look around has come.
    bool AdvanceScan(float DeltaSeconds, float IntervalSeconds);
    bool CanSee(const APawn& Pawn) const;

    void SetTarget(APawn* Pawn) { Target = Pawn; }
    APawn* GetTarget() const { return Target.Get(); }
    void SetFriendliness(int32 Code);
    int32 GetFriendliness() const { return Friendliness; }

    // The place and direction of the lens, in world space.
    FTransform GetLensTransform() const;
    UCameraComponent* GetLens() const { return Lens; }
    virtual bool BreaksWithoutPieces() const override { return true; }
    virtual bool IsLevelEntity() const override { return true; }
    // True only once, after the camera was shot.
    bool ConsumeDeath();

private:
    void ApplyLook();

    UPROPERTY(VisibleAnywhere, Category="Red Faction")
    TObjectPtr<UCameraComponent> Lens;

    TWeakObjectPtr<APawn> Target;
    FTransform LevelFrame;
    FRotator AuthoredLook = FRotator::ZeroRotator;
    FRotator Look = FRotator::ZeroRotator;
    int32 SweepMinimumDegrees = 0;
    int32 SweepMaximumDegrees = 0;
    int32 Friendliness = 0;
    float HalfSightAngleDegrees = 60.0f;
    float SweepPause = 0.0f;
    float SecondsUntilNextScan = 0.0f;
    bool bSweepsToMaximum = false;
    bool bLinked = false;
    bool bDeathConsumed = false;
};
