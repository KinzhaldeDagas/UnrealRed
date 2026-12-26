#pragma once

#include "CoreMinimal.h"

class AActor;
class UProceduralMeshComponent;

/**
 * Draws glowing sprites straight in the world, one mesh per picture: the halos
 * of lamps and the flashes of guns. Call Present once per frame with all of
 * them; pictures that are missing from the call are hidden.
 */
class FRedFactionGlowQuads
{
public:
    struct FBatch
    {
        TArray<FVector> Positions;
        TArray<FVector2D> UVs;
        TArray<FLinearColor> Colors;

        // Right and Up are half extents. The top of the picture lies at Up.
        void Add(const FVector& Center, const FVector& Right, const FVector& Up, float Opacity,
            const FLinearColor& Tint = FLinearColor::White);
        // The camera-facing beam of RF.exe: the bottom of the picture lies at
        // Start and its top at End. False when it points into the eye.
        bool AddBeam(const FVector& Start, const FVector& End, float Width, const FVector& Eye, float Opacity);
    };
    using FBatches = TMap<FString, FBatch>;

    // RF.exe draws a sprite nearer by half its width, which keeps the floor and
    // walls around it from cutting it off. Returns the scale that leaves its
    // size on screen as it was.
    static double PullToEye(FVector& Center, const FVector& Eye, double HalfWidth);

    // Walls hide the first group; the second is drawn over everything. With
    // bHeldGun the second belongs to the player's own gun instead: it gets the
    // gun's narrower field of view and lies behind the gun.
    void Present(UObject* Context, const FBatches& Hidden, const FBatches& OnTop, bool bHeldGun = false);
    void HideAll();
    void Reset();

private:
    struct FLayer
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        int32 QuadCount = 0;
        bool bUnavailable = false;
    };

    void Draw(UObject* Context, const FString& Texture, bool bOnTop, bool bHeldGun, const FBatch& Batch);

    TMap<FString, FLayer> Layers;
    TWeakObjectPtr<AActor> Holder;
};
