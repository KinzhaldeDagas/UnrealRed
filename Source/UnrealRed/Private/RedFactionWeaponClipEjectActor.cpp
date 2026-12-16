#include "RedFactionWeaponClipEjectActor.h"

#include "Engine/World.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionWeaponClipEject, Log, All);

namespace
{
    constexpr float RetailClipEjectLifetimeSeconds = 1.0f;
}

ARedFactionWeaponClipEjectActor::ARedFactionWeaponClipEjectActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;

    bImportOnBeginPlay = false;
    bCreateCollision = false;
    bPreferDecodedCollisionSpheres = false;
    SetActorEnableCollision(false);
}

void ARedFactionWeaponClipEjectActor::ConfigureClipEject(
    const FString& InVirtualMeshFileName,
    const FVector& InInitialLinearVelocity,
    const FVector& InAngularVelocityDegreesPerSecond)
{
    VirtualMeshFileName = InVirtualMeshFileName;
    LinearVelocity = InInitialLinearVelocity;
    AngularVelocityDegreesPerSecond = InAngularVelocityDegreesPerSecond;
}

void ARedFactionWeaponClipEjectActor::BeginPlay()
{
    Super::BeginPlay();

    FString ImportError;
    if (!ImportNow(ImportError))
    {
        UE_LOG(
            LogRedFactionWeaponClipEject,
            Warning,
            TEXT("Unable to build dropped clip mesh %s: %s"),
            VirtualMeshFileName.IsEmpty() ? TEXT("<none>") : *VirtualMeshFileName,
            ImportError.IsEmpty() ? TEXT("unknown import failure") : *ImportError);
        Destroy();
        return;
    }

    SetLifeSpan(RetailClipEjectLifetimeSeconds);
}

void ARedFactionWeaponClipEjectActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    const UWorld* World = GetWorld();
    if (!World || DeltaSeconds <= 0.0f)
    {
        return;
    }

    LinearVelocity.Z += World->GetGravityZ() * DeltaSeconds;
    AddActorWorldOffset(LinearVelocity * DeltaSeconds, false);

    const FRotator DeltaRotation = FRotator::MakeFromEuler(
        AngularVelocityDegreesPerSecond * DeltaSeconds);
    AddActorWorldRotation(DeltaRotation, false);
}
