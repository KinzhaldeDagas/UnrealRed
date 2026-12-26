#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionPoseUpload.generated.h"

// Moving characters and their guns are bent on the CPU. Every pose sent to the
// graphics card also rebuilds the mesh for ray tracing, so meshes that are not
// in or near the player's view keep the last pose drawn. The pose itself always
// stays current, because bullets are tested against it.
UCLASS()
class URedFactionPoseUploadSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    // Same as UpdateMeshSection_LinearColor when the mesh is in or near the view.
    static void Present(UProceduralMeshComponent& Mesh, int32 SectionIndex,
        const TArray<FVector>& Positions, const TArray<FVector>& Normals,
        const TArray<FVector2D>& UV0, const TArray<FVector2D>& UV1,
        const TArray<FLinearColor>& Colors, const TArray<FProcMeshTangent>& Tangents);

    // Another camera, such as a security monitor's, is about to take a picture.
    void DrawEverythingFor(float Seconds);

    static bool IsNearView(const FVector& Eye, const FVector& Forward, float WidestFieldOfViewDegrees,
        const FVector& Center, float Radius);

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    int32 GetHeldMeshCount() const { return Held.Num(); }

private:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    bool IsWanted(const UProceduralMeshComponent& Mesh) const;
    void UpdatePickupShadows();
    static void Send(UProceduralMeshComponent& Mesh, int32 SectionIndex);

    TMap<TWeakObjectPtr<UProceduralMeshComponent>, TSet<int32>> Held;
    double DrawEverythingUntil = -1.0;
    double NextPickupShadowSeconds = 0.0;
};
