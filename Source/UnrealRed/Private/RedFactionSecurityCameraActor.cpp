#include "RedFactionSecurityCameraActor.h"

#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionImportTypes.h"

namespace
{
    // Placements face +X, converted models face -Y.
    const FRotator SecurityCameraModelTurn(0.0, 90.0, 0.0);
}

ARedFactionSecurityCameraActor::ARedFactionSecurityCameraActor()
{
    ProceduralMeshComponent->SetOwnerNoSee(true); // Not in front of its own lens.
    Lens = CreateDefaultSubobject<UCameraComponent>(TEXT("Lens"));
    Lens->SetupAttachment(ProceduralMeshComponent);
    Lens->SetRelativeRotation(SecurityCameraModelTurn.GetInverse());
}

bool ARedFactionSecurityCameraActor::IsCameraClass(const FString& ClassName)
{
    return ClassName.Equals(TEXT("camera1"), ESearchCase::IgnoreCase) ||
        ClassName.Equals(TEXT("camera2"), ESearchCase::IgnoreCase);
}

void ARedFactionSecurityCameraActor::Place(const FRedFactionLevelEntity& Entity, const FTransform& InLevelFrame)
{
    LevelFrame = InLevelFrame;
    AuthoredLook = Look = Entity.Orientation.Rotation;
    SweepMinimumDegrees = Entity.SweepMinimumDegrees;
    SweepMaximumDegrees = Entity.SweepMaximumDegrees;
    Friendliness = Entity.FriendlinessCode;
    HalfSightAngleDegrees = (Entity.FieldOfViewDegrees > 0 ? Entity.FieldOfViewDegrees : 120) * 0.5f;
    SetActorLocation(LevelFrame.TransformPosition(Entity.Position));
    ApplyLook();
}

void ARedFactionSecurityCameraActor::ApplyLook()
{
    SetActorRotation(LevelFrame.GetRotation() * Look.Quaternion() * SecurityCameraModelTurn.Quaternion());
}

FTransform ARedFactionSecurityCameraActor::GetLensTransform() const
{
    return FTransform(LevelFrame.GetRotation() * Look.Quaternion(), GetActorLocation());
}

void ARedFactionSecurityCameraActor::SetFriendliness(const int32 Code)
{
    Friendliness = Code;
    if (Code == 1) Target.Reset();
}

bool ARedFactionSecurityCameraActor::ConsumeDeath()
{
    if (bDeathConsumed || !IsClutterDestroyed()) return false;
    Target.Reset();
    return bDeathConsumed = true;
}

bool ARedFactionSecurityCameraActor::AdvanceScan(const float DeltaSeconds, const float IntervalSeconds)
{
    SecondsUntilNextScan -= DeltaSeconds;
    if (SecondsUntilNextScan > 0.0f) return false;
    SecondsUntilNextScan = IntervalSeconds;
    return true;
}

void ARedFactionSecurityCameraActor::Turn(const float DeltaSeconds)
{
    const float Step = TurnDegreesPerSecond * DeltaSeconds;
    const FRotator Before = Look;
    if (const APawn* Pawn = Target.Get())
    {
        const FRotator Wanted = LevelFrame.InverseTransformVectorNoScale(
            Pawn->GetPawnViewLocation() - GetActorLocation()).Rotation();
        Look.Yaw = FMath::FixedTurn(Look.Yaw, Wanted.Yaw, Step);
        Look.Pitch = FMath::FixedTurn(Look.Pitch, Wanted.Pitch, Step);
    }
    else if (SweepMaximumDegrees - SweepMinimumDegrees > 180)
    {
        Look.Yaw += Step; // Turns all the way round.
        Look.Pitch = FMath::FixedTurn(Look.Pitch, AuthoredLook.Pitch, Step);
    }
    else if (SweepMaximumDegrees > SweepMinimumDegrees)
    {
        if (SweepPause > 0.0f)
        {
            SweepPause -= DeltaSeconds;
            return;
        }
        // Positive angles are to the left.
        const double Yaw = AuthoredLook.Yaw - (bSweepsToMaximum ? SweepMaximumDegrees : SweepMinimumDegrees);
        Look.Yaw = FMath::FixedTurn(Look.Yaw, Yaw, Step);
        Look.Pitch = FMath::FixedTurn(Look.Pitch, AuthoredLook.Pitch, Step);
        if (FMath::Abs(FRotator::NormalizeAxis(Look.Yaw - Yaw)) < 0.01)
        {
            bSweepsToMaximum = !bSweepsToMaximum;
            SweepPause = SweepPauseSeconds;
        }
    }
    if (Look != Before) ApplyLook();
}

bool ARedFactionSecurityCameraActor::CanSee(const APawn& Pawn) const
{
    const FTransform Eye = GetLensTransform();
    const FVector Point = Pawn.GetPawnViewLocation();
    const FVector Offset = Point - Eye.GetLocation();
    if (Offset.SizeSquared() > FMath::Square(SightDistance) ||
        FVector::DotProduct(Offset.GetSafeNormal(), Eye.GetRotation().GetForwardVector()) <
            FMath::Cos(FMath::DegreesToRadians(HalfSightAngleDegrees))) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionSecurityCamera), false, this);
    Query.AddIgnoredActor(&Pawn);
    return !GetWorld()->LineTraceTestByChannel(Eye.GetLocation(), Point, ECC_Visibility, Query);
}
