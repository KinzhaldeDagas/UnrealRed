#pragma once

#include "CoreMinimal.h"
#include "PrecomputedVolumetricLightmap.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>

class UMapBuildDataRegistry;

// Unreal look only, behind RF.BouncedLight. Light that lamps throw on walls and
// that the walls throw back, worked out from the level's shape, pictures and
// lamps, and again in parts when those change during play. It ends up in a volumetric lightmap, which every lit pixel reads.
// See docs/lighting/physical_lighting.md.
namespace RedFactionBouncedLight
{
    struct FLamp
    {
        int32 Id = 0; // Stays with the lamp from one update to the next.
        FVector3f At = FVector3f::ZeroVector;
        FVector3f Color = FVector3f::OneVector; // Candela, or plain brightness with an Exponent.
        FVector3f Aim = FVector3f::ForwardVector;
        FVector3f Along = FVector3f::UpVector;
        float Reach = 0.0f;
        float Radius = 0.0f;
        float Length = 0.0f;
        float CosInner = 0.0f;
        float CosOuter = -2.0f; // Below -1: shines all around.
        float Exponent = 0.0f;  // Zero: inverse square.

        // The same but for strength and colour.
        bool ShinesAlike(const FLamp& Other) const;
    };

    // Lengths in centimetres.
    struct FLevelShape
    {
        TArray<FVector3f> Corners;   // Three for each triangle.
        TArray<FVector3f> Normals;   // One for each triangle, towards its visible side.
        TArray<FVector3f> Colors;    // One for each triangle, linear.
        TArray<uint8> TwoSided;
        TArray<FLamp> Lamps;
    };

    // Light arriving from everywhere, in the order and signs of Unreal's shaders.
    struct FProbe
    {
        FVector3f C[9];
    };

    struct FVolume
    {
        static constexpr int32 BrickSize = 4;
        FVector3f Origin = FVector3f::ZeroVector;
        float Spacing = 0.0f;
        FIntVector Bricks = FIntVector::ZeroValue;
        FIntVector Points = FIntVector::ZeroValue;
        TArray<int32> BrickSlots; // By brick. Zero: nothing there.
        int32 SlotCount = 1;
        TArray<int32> ProbeAt;    // By grid point.
        TArray<FProbe> Probes;
        TArray<uint8> Valid;      // By probe. Zero: inside a wall.
        int32 TracedProbes = 0;
        double Seconds = 0.0;
        int64 TracedRays = 0;
        bool bFresh = false;      // Started over, instead of using earlier work.

        // Lux on a surface at a place, from probes outside walls only.
        FVector3f Irradiance(const FVector3f& At, const FVector3f& Normal) const;
        TUniquePtr<FPrecomputedVolumetricLightmapData> Encode() const;
    };

    // All lamps that are on. No triangles: the shape is as before.
    struct FRequest
    {
        FLevelShape Scene;
    };

    // Remembers what later updates can use again. One request at a time.
    class FSolver;
    TSharedPtr<FSolver> MakeSolver();
    // Null when cancelled or when there is nothing to light.
    TSharedPtr<FVolume> Solve(FSolver& Solver, FRequest&& Request, const std::atomic<bool>& bCancel);

    // For checks: the largest error of a probe, the brightest probe, and how
    // many probes only one of the two has.
    struct FDifference { float Worst = 0.0f; float Most = 0.0f; int32 Missing = 0; };
    FDifference Differ(const FVolume& Update, const FVolume& Fresh);

    // RF.BouncedLight is on.
    bool IsWanted();
}

// Works a volume out in the background and shows it in a world.
class FRedFactionBouncedLight
{
public:
    FRedFactionBouncedLight(RedFactionBouncedLight::FRequest&& Request, uint32 InKey);
    ~FRedFactionBouncedLight();

    // Only when not busy.
    void Update(RedFactionBouncedLight::FRequest&& Request);
    bool IsBusy() const { return Job.IsValid(); }
    // Swaps a finished volume in. True once, when the first has just come into view.
    bool ShowWhenReady(UWorld& World);
    bool IsPending() const { return !bDone; }
    bool IsShown() const { return Shown != nullptr; }
    const RedFactionBouncedLight::FVolume* GetVolume() const { return Volume.Get(); }

    const uint32 Key;
    TArray<RedFactionBouncedLight::FLamp> SentLamps; // By the last request.

private:
    void Hide();
    static void Release(FPrecomputedVolumetricLightmap* Old, FPrecomputedVolumetricLightmapData* OldData);

    struct FJob
    {
        RedFactionBouncedLight::FRequest Request;
        std::atomic<bool> bCancel{false};
        TSharedPtr<RedFactionBouncedLight::FVolume> Result;
        TUniquePtr<FPrecomputedVolumetricLightmapData> Encoded;
    };
    TSharedPtr<RedFactionBouncedLight::FSolver> Solver;
    TSharedPtr<FJob> Job;
    UE::Tasks::FTask Task;
    TSharedPtr<RedFactionBouncedLight::FVolume> Volume;
    TStrongObjectPtr<UMapBuildDataRegistry> Registry;
    TWeakObjectPtr<UWorld> ShownIn;
    FPrecomputedVolumetricLightmap* Shown = nullptr;
    FPrecomputedVolumetricLightmapData* Data = nullptr;
    bool bDone = false;
};
