#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionBlood.generated.h"

class UDecalComponent;
class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;
class UStaticMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;
struct FRedFactionLevelDecal;

enum class ERedFactionBloodShape : uint8
{
    // Round impact with rays around it.
    Splat,
    // Drops thrown along one direction, thinning out.
    Spray,
    // Splat on an upright wall whose blood runs down.
    Drip,
    // Smooth puddle.
    Pool,
    // A few loose drops.
    Drops,
    // Long smear a body leaves where it slides.
    Smear,
    // Sole and heel of a boot, toes to the right.
    Print,
    // Blood that soaks through cloth around a wound.
    Soak,
    Count,
};

/** Depth of the blood at every texel, from 0 to 1. The material turns it into cover, colour, shine and relief. */
bool BuildRedFactionBloodShape(ERedFactionBloodShape Shape, int32 Variant, int32 Size, TArray<float>& OutDepth);

/**
 * Blood of the Unreal look: drops that fly, fall and stain what they land on,
 * splashes on the wall behind a victim, runs, and puddles that spread below a
 * body. It is wet at first and dries dark. The Original look never uses it.
 */
UCLASS()
class URedFactionBloodSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumStains = 190;
    static constexpr int32 MaximumDrops = 560;
    // Fine mist weighs nothing and marks nothing.
    static constexpr int32 MaximumMist = 220;
    static constexpr int32 MaximumChunks = 110;
    static constexpr float ChunkSeconds = 90.0f;
    static constexpr float StainSeconds = 150.0f;

    static URedFactionBloodSubsystem* Find(const UObject* WorldContext);

    /** A living or dead body was hit. Direction is the way the shot travelled. */
    void Hit(const FVector& Point, const FVector& Direction, float Damage, bool bBlast, const AActor* Victim);
    /** A limb is torn off: mist, a gush, scraps of flesh and splinters of bone. */
    void Burst(const FVector& Point, const FVector& Direction, float Force, const AActor* Victim);
    /** A head or limb is blown to pieces: far more of everything. Size is its radius. */
    void Gib(const FVector& Point, const FVector& Direction, float Size, float Force, bool bSkull, const AActor* Victim);
    /** Drops leave a wound for a moment, in weakening beats. A body that slides meanwhile smears the floor. */
    void Bleed(USceneComponent* From, const FVector& LocalPoint, const FVector& LocalDirection, float Seconds, float Rate = 1.0f);
    /** A foot comes down. Soles that stood in blood leave prints. */
    void Step(const AActor* Walker, const FVector& Foot, const FVector& Forward, bool bLeft);
    static UTexture2D* GetSoakTexture(int32 Variant);
    /** A puddle spreads on the floor below a point. */
    bool AddPool(const FVector& Above, float Radius, const AActor* Ignore);
    void ClearInside(const TArray<FVector>& Centers, float Radius);
    void Clear();

    /** Blood that belongs to the level: dry, permanent, in its painted shape. */
    static UDecalComponent* CreateLevelBlood(
        AActor* Owner, const FRedFactionLevelDecal& Decal, const FVector& Center, const FVector& Normal);

    int32 GetStainCount() const { return Stains.Num(); }
    int32 GetDropCount() const { return Drops.Num(); }
    int32 GetChunkCount() const { return Chunks.Num(); }
    int32 GetPrintCount() const { return PrintCount; }
    int32 GetSmearCount() const { return SmearCount; }

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;

protected:
    virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
    friend class FRedFactionBloodStainTest;
    struct FDrop
    {
        FVector Position;
        FVector Velocity;
        float Radius = 0.5f;
        float Age = 0.0f;
        bool bStains = true;
        bool bMist = false;
    };
    struct FChunk
    {
        FVector Position;
        FVector Velocity;
        FQuat Turn = FQuat::Identity;
        FVector Spin = FVector::ZeroVector;
        FVector Size = FVector::OneVector;
        double End = 0.0;
        int32 Bounces = 0;
        bool bBone = false;
        // Sinew and gut: long, thin and bent.
        float Bend = 0.0f;
        bool bResting = false;
    };
    struct FWound
    {
        TWeakObjectPtr<USceneComponent> From;
        FVector LocalPoint;
        FVector LocalDirection;
        float Age = 0.0f;
        float Seconds = 0.0f;
        float Debt = 0.0f;
        float Rate = 1.0f;
        FVector LastMark = FVector::ZeroVector;
        bool bMarked = false;
    };
    // Soft red haze that hangs for a moment.
    struct FPuff
    {
        FVector Position;
        FVector Velocity;
        float Radius = 8.0f;
        float Age = 0.0f;
        float Seconds = 0.6f;
    };
    struct FSole
    {
        TWeakObjectPtr<const AActor> Walker;
        float Wet = 0.0f;
    };

    bool AddStain(ERedFactionBloodShape Shape, const FHitResult& Surface, const FVector& Along, const FVector2D& Size, float Strength = 1.0f);
    void AddPuff(const FVector& Position, const FVector& Velocity, float Radius, float Seconds);
    void DrawPuffs();
    void SmearFloor(FWound& Wound, const USceneComponent& From);
    bool Trace(const FVector& From, const FVector& To, const AActor* Ignore, FHitResult& OutHit) const;
    void AddDrop(const FVector& Position, const FVector& Velocity, float Radius, bool bStains);
    void AddMist(const FVector& Position, const FVector& Direction, int32 Count, float Speed);
    void AddChunk(const FVector& Position, const FVector& Velocity, bool bBone, float Large = 1.0f, float Bend = 0.0f);
    void MoveChunks(float Step);
    void DrawChunks();
    void DrawDrops();
    AActor* GetHolder();

    UPROPERTY(Transient)
    TObjectPtr<AActor> Holder;
    // Kept ready, so that the first shot does not wait for them.
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInterface>> ReadyMaterials;
    UPROPERTY(Transient)
    TObjectPtr<UStaticMesh> ReadyDrop;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> DropMesh;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UDecalComponent>> Stains;
    TArray<double> StainEnds;
    // Marks of single drops, which make room for splashes and puddles.
    TArray<bool> SmallStains;
    // Scraps share one mesh, which is only sent again while one of them moves.
    UPROPERTY(Transient)
    TObjectPtr<UProceduralMeshComponent> ChunkMesh;
    TArray<FChunk> Chunks;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> PuffMesh;
    TArray<FPuff> Puffs;
    TArray<FSole> Soles;
    int32 PrintCount = 0;
    int32 SmearCount = 0;
    double LastSmearSeconds = -1.0;
    int32 MistCount = 0;
    TArray<FDrop> Drops;
    TArray<FWound> Wounds;
    FRandomStream Random{7919};
    int32 NextSortOrder = 1;
};
