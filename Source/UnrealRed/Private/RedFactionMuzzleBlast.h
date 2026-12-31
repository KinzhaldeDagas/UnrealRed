#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UMaterialInterface;
class UProceduralMeshComponent;

enum class ERedFactionBlastKind : uint8 { None, Pistol, Automatic, Rifle, Shotgun, Heavy, Launcher, Energy };

/** How the burning gas of one kind of gun behaves. Sizes are relative to the width the tables give its flash. */
struct FRedFactionBlastStyle
{
    ERedFactionBlastKind Kind = ERedFactionBlastKind::None;
    // Points of the star seen from the front.
    int32 Petals = 5;
    float Star = 1.0f;
    float Tongue = 1.0f;
    // Flames that leave through the sides of a muzzle brake.
    int32 SideJets = 0;
    float SideJet = 0.0f;
    int32 Sparks = 0;
    float SparkSpeed = 900.0f;
    float Smoke = 0.0f;
    // Added to the barrel by every shot. A hot barrel goes on smoking.
    float Heat = 0.0f;

    static FRedFactionBlastStyle Find(const FString& WeaponName);
};

/** One flash as it looks this frame. Lengths in centimetres. */
struct FRedFactionBlastShot
{
    FRedFactionBlastStyle Style;
    FVector Muzzle = FVector::ZeroVector;
    FVector Direction = FVector::ForwardVector;
    FLinearColor Tint = FLinearColor::White;
    float Width = 30.0f;
    // 0 when the shot breaks, 1 when the flame is gone.
    float Age = 0.0f;
    uint32 Seed = 0;
    bool bFixedRoll = false;
    bool bHeldGun = false;
};

/**
 * Muzzle flashes of the Unreal look made of burning gas instead of a flat
 * picture: a star, a flame along the barrel, side jets, sparks and smoke.
 * Switched off, the pictures of the original are used. Local and cosmetic.
 */
class FRedFactionMuzzleBlast
{
public:
    static constexpr int32 MaximumSparks = 160;
    static constexpr int32 MaximumPuffs = 96;
    // Sparks and smoke are too small to see from further away.
    static constexpr float DetailDistance = 3000.0f;

    static bool IsEnabled();
    static void SetEnabled(bool bEnabled);
    static void ResetFromCommandLine();

    // Loads the materials, so that the first shot does not wait for them.
    void Prepare();
    bool IsReady() const { return FireMaterial.IsValid() && SmokeMaterial.IsValid(); }

    // The flame. Called every frame while it burns.
    void DrawFlame(const FRedFactionBlastShot& Shot, const FVector& Eye);
    // Sparks and smoke. Called once per shot.
    void Throw(const FRedFactionBlastShot& Shot, const FVector& ShooterVelocity);
    void AddWisp(const FVector& Muzzle, bool bHeldGun, float Strength);
    void Present(UObject* Context, const FVector& Eye, const FRotator& View, float Step);
    void Clear();

    int32 NumSparks() const { return Sparks.Num(); }
    int32 NumPuffs() const { return Puffs.Num(); }
    int32 NumFlameQuads() const { return LastFlameQuads; }

private:
    struct FSpark
    {
        FVector Position, Velocity;
        FLinearColor Tint;
        float Age = 0.0f, Seconds = 0.2f, Width = 0.3f;
        bool bHeldGun = false;
        bool bDischarge = false;
    };
    struct FPuff
    {
        FVector Position, Velocity;
        float Age = 0.0f, Seconds = 1.0f, Radius = 5.0f, Growth = 30.0f, Opacity = 0.3f, Seed = 0.0f, Roll = 0.0f, Turn = 0.0f;
        bool bHeldGun = false;
    };
    struct FBatch
    {
        TArray<FVector> Positions;
        TArray<FVector2D> UV0, UV1, UV2;
        TArray<FLinearColor> Colors;
        // Kind: 0 star, 1 flame, 2 spark. Extra: for fire 1 marks a discharge
        // instead of gas; for smoke it is the depth over which walls fade it, 0 for none.
        void Add(const FVector& Center, const FVector& Right, const FVector& Up, const FLinearColor& Color,
            float Kind, float Seed, float Petals, float Extra);
    };
    struct FLayer
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        int32 Capacity = 0;
    };

    void AddBeam(FBatch& Batch, const FVector& Start, const FVector& Along, float Width, const FVector& Eye,
        const FLinearColor& Color, float Kind, float Seed, bool bDischarge) const;
    void DrawLayer(UObject* Context, int32 Index, FBatch& Batch, UMaterialInterface* Material);

    TStrongObjectPtr<UMaterialInterface> FireMaterial, SmokeMaterial;
    TWeakObjectPtr<AActor> Holder;
    // Fire in the world, fire of the held gun, smoke in the world, smoke of the held gun.
    FLayer Layers[4];
    FBatch Fire[2];
    TArray<FSpark> Sparks;
    TArray<FPuff> Puffs;
    FRandomStream Random{40961};
    int32 LastFlameQuads = 0;
};
