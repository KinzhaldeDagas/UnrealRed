#include "RedFactionBrowserCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionVehicleActor.h"

// A player inside a vehicle keeps their own body. It becomes as large, fast
// and strong as the vehicle, which follows it.

namespace RedFactionVehicleRidePrivate
{
    // How far the eyes turn away from where the vehicle points.
    constexpr float FreeLookDegrees = 40.0f;

    void SetFeet(ARedFactionBrowserCharacter& Body, const FVector& Feet)
    {
        Body.SetActorLocation(Feet + FVector(0, 0, Body.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()), false, nullptr,
            ETeleportType::TeleportPhysics);
    }
}

bool ARedFactionBrowserCharacter::EnterVehicle(ARedFactionVehicleActor& Vehicle)
{
    using namespace RedFactionVehicleRidePrivate;
    if (RiddenVehicle.IsValid() || Vehicle.GetRider() || Vehicle.IsClutterDestroyed() || Vehicle.IsMissionInactive() ||
        IsCombatDead() || IsMissionInactive() || GetNetMode() != NM_Standalone || bDeveloperNoClipEnabled) return false;
    UnCrouch();
    if (bIsCrouched) return false;
    UCharacterMovementComponent& Movement = *GetCharacterMovement();
    UCapsuleComponent& Capsule = *GetCapsuleComponent();
    OnFoot.Radius = Capsule.GetUnscaledCapsuleRadius();
    OnFoot.HalfHeight = Capsule.GetUnscaledCapsuleHalfHeight();
    OnFoot.WalkSpeed = Movement.MaxWalkSpeed;
    OnFoot.SwimSpeed = Movement.MaxSwimSpeed;
    OnFoot.FlySpeed = Movement.MaxFlySpeed;
    OnFoot.Acceleration = Movement.MaxAcceleration;
    OnFoot.WalkBraking = Movement.BrakingDecelerationWalking;
    OnFoot.FlyBraking = Movement.BrakingDecelerationFlying;
    OnFoot.SwimBraking = Movement.BrakingDecelerationSwimming;
    OnFoot.Friction = Movement.GroundFriction;
    OnFoot.StepHeight = Movement.MaxStepHeight;
    OnFoot.AirControl = Movement.AirControl;
    OnFoot.bWeaponHidden = EquippedWeaponMeshComponent && EquippedWeaponMeshComponent->bHiddenInGame;
    OnFoot.bBodyHidden = CharacterVisualMeshComponent && CharacterVisualMeshComponent->bHiddenInGame;

    RiddenVehicle = &Vehicle;
    const FRedFactionVehicleClass& Class = Vehicle.GetVehicleClass();
    const FTransform Frame = Vehicle.GetFrame();
    const FVector2D Size = Vehicle.GetBodySize();
    const FBox Box = Vehicle.GetModelBox();
    VehicleTurn = Frame.Rotator();
    VehicleTurn.Roll = 0.0f;
    VehicleSlope = FVector::UpVector;
    VehicleRise = 0.0f;
    // The nearer seat of a jeep, unless somebody is at the wheel already.
    Vehicle.SetRider(this, Class.bTurret || (Vehicle.HasGunnerSeat() && (Vehicle.GetDriver() || Vehicle.IsNearerGunnerSeat(GetActorLocation()))));
    bVehicleLed = false;
    // Behind a gun on a stand one stays as one is.
    if (!Class.bTurret)
    {
        Capsule.SetCapsuleSize(Size.X, Size.Y, true);
        SetFeet(*this, Frame.GetLocation() + FVector(0, 0, Box.Min.Z));
        Movement.StopMovementImmediately();
        Movement.MaxWalkSpeed = Movement.MaxFlySpeed = Movement.MaxSwimSpeed = Class.Speed;
        Movement.MaxAcceleration = Class.Acceleration;
        Movement.BrakingDecelerationWalking = Class.Acceleration * 1.5f;
        Movement.BrakingDecelerationFlying = Movement.BrakingDecelerationSwimming = Class.Acceleration;
        Movement.GroundFriction = 2.0f;
        Movement.MaxStepHeight = 60.0f;
        Movement.AirControl = 0.0f;
        if (Class.Move == ERedFactionVehicleMove::Fly) Movement.SetMovementMode(MOVE_Flying);
    }
    if (Controller) Controller->SetControlRotation(VehicleTurn);
    FString Error;
    PlayStreamedFoleySoundSetAtLocation(Class.EnterSoundSet, Vehicle.GetEye(), Error);
    TickVehicle(0.0f);
    return true;
}

bool ARedFactionBrowserCharacter::LeaveVehicle(const bool bForced)
{
    using namespace RedFactionVehicleRidePrivate;
    ARedFactionVehicleActor* Vehicle = RiddenVehicle.Get();
    if (!bVehicleRide) return false;
    UCapsuleComponent& Capsule = *GetCapsuleComponent();
    FVector Exit = GetActorLocation() - FVector(0, 0, Capsule.GetScaledCapsuleHalfHeight());
    bool bFound = false;
    if (Vehicle && Vehicle->IsTurret())
    {
        Vehicle->SetRider(nullptr);
        FString Error;
        PlayStreamedFoleySoundSetAtLocation(Vehicle->GetVehicleClass().LeaveSoundSet, Vehicle->GetActorLocation(), Error);
    }
    else if (Vehicle)
    {
        // The first free place beside, behind, in front of or on top of it.
        const FTransform Frame = Vehicle->GetFrame();
        const FBox Box = Vehicle->GetModelBox();
        const double Gap = OnFoot.Radius + 12.0;
        const FVector Places[] = {
            FVector(Box.GetCenter().X, Box.Min.Y - Gap, 0), FVector(Box.GetCenter().X, Box.Max.Y + Gap, 0),
            FVector(Box.Min.X - Gap, 0, 0), FVector(Box.Max.X + Gap, 0, 0), FVector(Box.GetCenter().X, 0, Box.Max.Z + 5.0)};
        FCollisionQueryParams Params(TEXT("RedFactionVehicleExit"), false, this);
        const FCollisionShape Shape = FCollisionShape::MakeCapsule(OnFoot.Radius, OnFoot.HalfHeight);
        const FVector Middle = Frame.TransformPosition(FVector(0, 0, Box.GetCenter().Z));
        FCollisionQueryParams Reach = Params;
        Reach.AddIgnoredActor(Vehicle);
        for (const double Lift : {5.0, 60.0, 130.0})
        {
            for (const FVector& Place : Places)
            {
                const FVector Point = Frame.TransformPosition(FVector(Place.X, Place.Y, FMath::Max(Place.Z, Box.Min.Z) + Lift)) +
                    FVector(0, 0, OnFoot.HalfHeight);
                if (GetWorld()->OverlapBlockingTestByChannel(Point, FQuat::Identity, ECC_Pawn, Shape, Reach) ||
                    GetWorld()->LineTraceTestByChannel(Middle, Point, ECC_Visibility, Reach)) continue;
                Exit = Point - FVector(0, 0, OnFoot.HalfHeight);
                bFound = true;
                break;
            }
            if (bFound) break;
        }
        if (!bFound && !bForced) return false;
        Vehicle->SetRider(nullptr);
        FString Error;
        PlayStreamedFoleySoundSetAtLocation(Vehicle->GetVehicleClass().LeaveSoundSet, Vehicle->GetEye(), Error);
    }
    RiddenVehicle.Reset();
    bVehicleRide = false;
    UCharacterMovementComponent& Movement = *GetCharacterMovement();
    Capsule.SetCapsuleSize(OnFoot.Radius, OnFoot.HalfHeight, true);
    SetFeet(*this, Exit);
    Movement.MaxWalkSpeed = OnFoot.WalkSpeed;
    Movement.MaxSwimSpeed = OnFoot.SwimSpeed;
    Movement.MaxFlySpeed = OnFoot.FlySpeed;
    Movement.MaxAcceleration = OnFoot.Acceleration;
    Movement.BrakingDecelerationWalking = OnFoot.WalkBraking;
    Movement.BrakingDecelerationFlying = OnFoot.FlyBraking;
    Movement.BrakingDecelerationSwimming = OnFoot.SwimBraking;
    Movement.GroundFriction = OnFoot.Friction;
    Movement.MaxStepHeight = OnFoot.StepHeight;
    Movement.AirControl = OnFoot.AirControl;
    Movement.StopMovementImmediately();
    if (Movement.MovementMode != MOVE_Swimming) Movement.SetMovementMode(MOVE_Falling);
    if (EquippedWeaponMeshComponent) EquippedWeaponMeshComponent->SetHiddenInGame(OnFoot.bWeaponHidden);
    if (CharacterVisualMeshComponent) CharacterVisualMeshComponent->SetHiddenInGame(OnFoot.bBodyHidden);
    if (Controller) Controller->SetControlRotation(FRotator(0.0f, Controller->GetControlRotation().Yaw, 0.0f));
    return true;
}

bool ARedFactionBrowserCharacter::MaySwimNow() const
{
    const ARedFactionVehicleActor* Vehicle = RiddenVehicle.Get();
    return !Vehicle || Vehicle->GetVehicleClass().Move == ERedFactionVehicleMove::Dive;
}

bool ARedFactionBrowserCharacter::DriveVehicle(const float Forward, const float Right)
{
    const ARedFactionVehicleActor* Vehicle = RiddenVehicle.Get();
    if (!Vehicle || !Controller) return false;
    if (Vehicle->LeadsRider()) return true;
    const FRotationMatrix Frame(VehicleTurn);
    if (Vehicle->GetVehicleClass().Move == ERedFactionVehicleMove::Ground)
    {
        AddMovementInput(FRotationMatrix(FRotator(0.0f, VehicleTurn.Yaw, 0.0f)).GetUnitAxis(EAxis::X), Forward);
        if (Right != 0.0f && GetWorld())
        {
            FRotator View = Controller->GetControlRotation();
            View.Yaw += Right * Vehicle->GetVehicleClass().TurnDegreesPerSecond * GetWorld()->GetDeltaSeconds();
            Controller->SetControlRotation(View);
        }
        return true;
    }
    AddMovementInput(Frame.GetUnitAxis(EAxis::X), Forward);
    AddMovementInput(Frame.GetUnitAxis(EAxis::Y), Right * 0.7f);
    return true;
}

void ARedFactionBrowserCharacter::TickVehicle(const float DeltaSeconds)
{
    using namespace RedFactionVehicleRidePrivate;
    ARedFactionVehicleActor* Vehicle = RiddenVehicle.Get();
    if (!bVehicleRide && !Vehicle) return;
    bVehicleRide = true;
    if (!Vehicle || Vehicle->IsClutterDestroyed())
    {
        // Nobody survives the wreck, but one only stands behind a gun.
        const FVector Place = GetActorLocation();
        const bool bStood = Vehicle && Vehicle->IsTurret();
        LeaveVehicle(true);
        if (bStood) return;
        FString Error;
        if (!IsCombatDead()) ApplyDecodedWeaponDamage(5000.0f, TEXT("explosive"), nullptr,
            FRedFactionDecodedDamageContext::RadialExplosion(Place), Error);
        return;
    }
    if (IsCombatDead())
    {
        LeaveVehicle(true);
        return;
    }
    const FRedFactionVehicleClass& Class = Vehicle->GetVehicleClass();
    const bool bGround = Class.Move == ERedFactionVehicleMove::Ground;
    if (Vehicle->LeadsRider())
    {
        FollowLeadingVehicle(*Vehicle);
        return;
    }
    if (bVehicleLed)
    {
        bVehicleLed = false;
        GetCharacterMovement()->SetMovementMode(Class.Move == ERedFactionVehicleMove::Fly ? MOVE_Flying : MOVE_Falling);
    }
    if (Controller)
    {
        // The hull follows the eyes as fast as it can; they wait for it.
        FRotator View = Controller->GetControlRotation().GetNormalized();
        const float Step = Class.TurnDegreesPerSecond * DeltaSeconds;
        VehicleTurn.Yaw = FMath::FixedTurn(VehicleTurn.Yaw, View.Yaw, Step);
        const float PitchLimit = bGround ? 35.0f : 70.0f;
        View.Pitch = FMath::Clamp(View.Pitch, -PitchLimit, PitchLimit);
        VehicleTurn.Pitch = bGround ? 0.0f : FMath::FixedTurn(VehicleTurn.Pitch, View.Pitch, Step);
        View.Yaw = VehicleTurn.Yaw + FMath::Clamp(FRotator::NormalizeAxis(View.Yaw - VehicleTurn.Yaw), -FreeLookDegrees, FreeLookDegrees);
        Controller->SetControlRotation(View);
        SetActorRotation(FRotator(0.0f, VehicleTurn.Yaw, 0.0f));
    }
    if (!bGround && VehicleRise != 0.0f) AddMovementInput(FVector::UpVector, VehicleRise);
    UCharacterMovementComponent& Movement = *GetCharacterMovement();
    if (Class.Move == ERedFactionVehicleMove::Fly && !Movement.IsFlying()) Movement.SetMovementMode(MOVE_Flying);
    // Wheels and tracks lie on the slope.
    const FVector Slope = bGround && Movement.IsMovingOnGround() && Movement.CurrentFloor.bWalkableFloor
        ? FVector(Movement.CurrentFloor.HitResult.ImpactNormal) : FVector::UpVector;
    VehicleSlope = FMath::VInterpTo(VehicleSlope, Slope, DeltaSeconds, 5.0f).GetSafeNormal();
    const FQuat Turn = FQuat::FindBetweenNormals(FVector::UpVector, VehicleSlope) * VehicleTurn.Quaternion();
    const auto Place = [this, Vehicle, &Turn]()
    {
        const FVector Feet = GetActorLocation() - FVector(0, 0, GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        Vehicle->PlaceFrame(Feet - FVector(0, 0, Vehicle->GetModelBox().Min.Z), Turn);
    };
    Place();
    // The body is round but the hull is long, and the driver sits in its nose.
    // What the nose runs into stops the body as well.
    const FVector Middle = GetActorLocation();
    const FVector Nose = Vehicle->GetEye() + VehicleTurn.Vector() * 45.0;
    FCollisionQueryParams Params(TEXT("RedFactionVehicleNose"), false, this);
    Params.AddIgnoredActor(Vehicle);
    FHitResult Hit;
    if (GetWorld()->SweepSingleByChannel(Hit, Middle, Nose, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(45.0f), Params) &&
        !Hit.bStartPenetrating)
    {
        FVector Back = (Middle - Nose) * (1.0 - Hit.Time);
        if (bGround) Back.Z = 0.0;
        AddActorWorldOffset(Back, true);
        if (FVector::DotProduct(Movement.Velocity, Hit.ImpactNormal) < 0.0)
            Movement.Velocity = FVector::VectorPlaneProject(Movement.Velocity, Hit.ImpactNormal);
        Place();
    }
    if (EquippedWeaponMeshComponent) EquippedWeaponMeshComponent->SetHiddenInGame(true);
    if (CharacterVisualMeshComponent) CharacterVisualMeshComponent->SetHiddenInGame(true);
    if (Controller && !Controller->IsLookInputIgnored())
    {
        const FVector Eye = Vehicle->GetEye();
        const FVector Aim = Controller->GetControlRotation().Vector();
        if (bVehicleTrigger[0]) Vehicle->Fire(false, Eye, Aim, this);
        if (bVehicleTrigger[1]) Vehicle->Fire(true, Eye, Aim, this);
        if (!bVehicleTrigger[0] && !bVehicleTrigger[1]) Vehicle->ReleaseTrigger();
    }
}

void ARedFactionBrowserCharacter::FollowLeadingVehicle(ARedFactionVehicleActor& Vehicle)
{
    using namespace RedFactionVehicleRidePrivate;
    UCharacterMovementComponent& Movement = *GetCharacterMovement();
    const FRotator Turn = Vehicle.GetFrame().Rotator();
    if (!bVehicleLed)
    {
        bVehicleLed = true;
        VehicleTurn = Turn;
        Movement.StopMovementImmediately();
    }
    if (Movement.MovementMode != MOVE_None) Movement.DisableMovement();
    if (Vehicle.IsTurret() && Controller)
    {
        // The gun follows the eyes, which cannot run away from it.
        FRotator View = Controller->GetControlRotation().GetNormalized();
        View.Pitch = FMath::Clamp(View.Pitch, -25.0, 25.0);
        Vehicle.AimTurret(View.Vector(), GetWorld()->GetDeltaSeconds());
        const double Yaw = Vehicle.GetFrame().Rotator().Yaw;
        View.Yaw = Yaw + FMath::Clamp(FRotator::NormalizeAxis(View.Yaw - Yaw), -15.0, 15.0);
        View.Roll = 0.0;
        Controller->SetControlRotation(View);
    }
    else if (Controller)
    {
        // The eyes turn with the vehicle; at the gun they are otherwise free.
        FRotator View = Controller->GetControlRotation().GetNormalized();
        View.Yaw += FRotator::NormalizeAxis(Turn.Yaw - VehicleTurn.Yaw);
        if (Vehicle.IsRiderGunner()) View.Pitch = FMath::Clamp(View.Pitch, -35.0, 60.0);
        else
        {
            View.Pitch = FMath::Clamp(View.Pitch, -FreeLookDegrees, FreeLookDegrees);
            View.Yaw = Turn.Yaw + FMath::Clamp(FRotator::NormalizeAxis(View.Yaw - Turn.Yaw), -FreeLookDegrees, FreeLookDegrees);
        }
        View.Roll = 0.0;
        Controller->SetControlRotation(View);
    }
    VehicleTurn = FRotator(Turn.Pitch, Turn.Yaw, 0.0);
    VehicleSlope = FVector::UpVector;
    if (Vehicle.IsTurret())
        SetActorLocation(Vehicle.GetStandPlace(GetCapsuleComponent()->GetScaledCapsuleHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
    else SetFeet(*this, Vehicle.GetFrame().GetLocation() + FVector(0, 0, Vehicle.GetModelBox().Min.Z));
    SetActorRotation(FRotator(0.0, Turn.Yaw, 0.0));
    if (EquippedWeaponMeshComponent) EquippedWeaponMeshComponent->SetHiddenInGame(true);
    if (CharacterVisualMeshComponent) CharacterVisualMeshComponent->SetHiddenInGame(true);
    if (!Controller || Controller->IsLookInputIgnored()) return;
    const FVector Eye = Vehicle.GetRiderEye();
    const FVector Aim = Controller->GetControlRotation().Vector();
    if (bVehicleTrigger[0]) Vehicle.Fire(false, Eye, Aim, this);
    if (bVehicleTrigger[1]) Vehicle.Fire(true, Eye, Aim, this);
    if (!bVehicleTrigger[0] && !bVehicleTrigger[1]) Vehicle.ReleaseTrigger();
}

void ARedFactionBrowserCharacter::PlaceVehicleView(FMinimalViewInfo& View)
{
    ARedFactionVehicleActor* Vehicle = RiddenVehicle.Get();
    if (!Vehicle || !Controller) return;
    View.Location = Vehicle->GetRiderEye();
    View.PerspectiveNearClipPlane = 4.0f;
    // Cockpits were drawn for a 4:3 picture of ninety degrees. A wider screen
    // sees more at the sides, not less of the dials above.
    FVector2D Screen = FVector2D::ZeroVector;
    if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) Viewport->GetViewportSize(Screen);
    if (!Vehicle->IsRiderGunner() && Screen.Y > 0.0 && Screen.X / Screen.Y > 4.0 / 3.0)
        View.FOV = FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(View.FOV * 0.5)) * Screen.X / Screen.Y * 0.75));
    if (Vehicle->IsRiderGunner()) Vehicle->PlaceGun(View.Location, View.Rotation.Quaternion());
    else Vehicle->PlaceCockpit(View.Location, Vehicle->GetFrame().GetRotation());
}

bool ARedFactionBrowserCharacter::DamageVehicleInstead(const float Damage, const FString& DamageType, AActor* Source, FString& OutError)
{
    ARedFactionVehicleActor* Vehicle = RiddenVehicle.Get();
    if (!Vehicle || Vehicle->IsClutterDestroyed() || Vehicle->IsTurret()) return false;
    const float Before = Vehicle->GetCurrentClutterLife();
    Vehicle->ApplyDecodedWeaponDamage(Damage, DamageType, Source, Vehicle->GetActorLocation(), OutError);
    const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
    if (Vehicle->GetCurrentClutterLife() < Before && Now > NextVehicleHurtSeconds)
    {
        NextVehicleHurtSeconds = Now + 0.4;
        FString Error;
        PlayStreamedFoleySoundSetAtLocation(Vehicle->GetVehicleClass().HurtSoundSet, Vehicle->GetEye(), Error);
    }
    return true;
}
