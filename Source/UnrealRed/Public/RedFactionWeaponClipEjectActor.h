#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionWeaponClipEjectActor.generated.h"

UCLASS()
class UNREALRED_API ARedFactionWeaponClipEjectActor : public ARedFactionImportedMeshActor
{
    GENERATED_BODY()

public:
    ARedFactionWeaponClipEjectActor();

    void ConfigureClipEject(
        const FString& InVirtualMeshFileName,
        const FVector& InInitialLinearVelocity,
        const FVector& InAngularVelocityDegreesPerSecond);

    virtual void Tick(float DeltaSeconds) override;

protected:
    virtual void BeginPlay() override;

private:
    FVector LinearVelocity = FVector::ZeroVector;
    FVector AngularVelocityDegreesPerSecond = FVector::ZeroVector;
};
