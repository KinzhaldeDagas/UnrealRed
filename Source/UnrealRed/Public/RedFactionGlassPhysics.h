#pragma once

#include "CoreMinimal.h"
#include "RedFactionImportTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionGlassPhysics.generated.h"

class ARedFactionGlassShardActor;
class ARedFactionImportedLevelActor;
class UMaterialInterface;
class UProceduralMeshComponent;
class UTexture2D;
struct FRedFactionGlassTriangle;

/** A flat pane in its own plane, in centimetres. Corners run counter-clockwise. */
struct UNREALRED_API FRedFactionGlassShape
{
    FVector Origin = FVector::ZeroVector;
    FVector AxisX = FVector::ForwardVector;
    FVector AxisY = FVector::UpVector;
    FVector Normal = FVector::RightVector;
    TArray<TArray<FVector2D>> Regions; // Convex.
    TArray<TPair<FVector2D, FVector2D>> Frame;
    FVector2D UvOrigin = FVector2D::ZeroVector, UvX = FVector2D::ZeroVector, UvY = FVector2D::ZeroVector;
    FLinearColor Color = FLinearColor::White;
    FString TextureName;
    double Area = 0.0;

    // False when the triangles do not form one flat pane.
    bool Build(const TArray<FRedFactionGlassTriangle>& Triangles);
    FVector ToWorld(const FVector2D& P) const { return Origin + AxisX * P.X + AxisY * P.Y; }
    FVector2D ToPlane(const FVector& P) const { return FVector2D((P - Origin) | AxisX, (P - Origin) | AxisY); }
    FVector2D UvAt(const FVector2D& P) const { return UvOrigin + UvX * P.X + UvY * P.Y; }
};

struct UNREALRED_API FRedFactionGlassPiece
{
    TArray<FVector2D> Corners; // Convex, counter-clockwise.
    FVector2D Center = FVector2D::ZeroVector;
    double Area = 0.0;
    double Perimeter = 0.0;
    double FrameLength = 0.0; // How much of its edge the frame holds.
    TArray<TPair<int32, double>> Neighbours; // Piece and length of the shared crack.
    float Damage = 0.0f;
    float Bond = 1.0f;
    double FallTime = -1.0;
    bool bStanding = true;

    double DistanceTo(const FVector2D& P) const;
};

/** Spider-web cracks: rays leave the point of impact and rings join them, finer near it. */
namespace RedFactionGlassFracture
{
    UNREALRED_API void Break(const FRedFactionGlassShape& Shape, const FVector2D& Impact, int32 MaximumPieces,
        int32 Seed, TArray<FRedFactionGlassPiece>& OutPieces);
    // Edges gets the broken sides and a frosted rim along every crack.
    UNREALRED_API void BuildPiece(const FRedFactionGlassShape& Shape, const FRedFactionGlassPiece& Piece, double Thickness, double Gap,
        const FQuat& Tilt, const FVector& Pivot, FRedFactionMeshSection& Faces, FRedFactionMeshSection& Edges, TArray<FVector>* OutConvex);
    // Weapon impulse as a multiple of a handgun bullet.
    UNREALRED_API float ForceOf(float ImpulseStrength, bool bBlast);
    // Knocks pieces out near the impact and loosens the ones around it.
    UNREALRED_API int32 Strike(TArray<FRedFactionGlassPiece>& Pieces, const FVector2D& Impact, float Force, double Now, FRandomStream& Random);
    // Pieces that nothing holds any more get a time to fall.
    UNREALRED_API void UpdateSupport(TArray<FRedFactionGlassPiece>& Pieces, double TotalArea, double Now, FRandomStream& Random);
}

/**
 * Glass in the Unreal look: a hit cracks the pane instead of removing all of
 * it. Pieces hold on to the frame and to each other until they lose support,
 * more shots or a passing body knock them out, hard landings break them again,
 * and the shards stay on the floor for half of the round. What the level
 * blocks is unchanged: one hit opens the way, as in the original. Every
 * machine simulates its own shards.
 */
UCLASS()
class UNREALRED_API URedFactionGlassPhysicsSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumPanes = 24;
    static constexpr int32 MaximumPiecesPerPane = 150;
    static constexpr int32 MaximumBodies = 140;
    static constexpr int32 BodiesPerFrame = 10;
    static constexpr int32 MaximumCrumbs = 700;
    static constexpr int32 MaximumLitter = 2400;
    static constexpr int32 LitterPerPile = 64;
    static constexpr float Thickness = 0.7f;

    static URedFactionGlassPhysicsSubsystem* Find(const UObject* WorldContext);
    // Dev menu; -RFGlassPhysics=On|Off sets it at startup.
    static bool IsSettingOn();
    static void SetSetting(bool bOn);
    static bool IsEnabled(const UObject* WorldContext);

    // A shot or a projectile passed from Start to End. Call with authority.
    static void ReportShot(ARedFactionImportedLevelActor* Level, const FVector& Start, const FVector& End, float ImpulseStrength);

    // False when this glass is no flat pane; the caller then uses plain shards.
    bool BreakPane(ARedFactionImportedLevelActor* Level, const TArray<FRedFactionGlassTriangle>& Triangles,
        const FVector& Impact, const FVector& Direction, float ImpulseStrength, bool bBlast, int32 Bucket, int32 Seed);
    int32 Shoot(const FVector& Start, const FVector& End, float ImpulseStrength);
    void Blast(const FVector& Origin, float Radius, float ImpulseStrength);
    // A shard landed hard enough to break again.
    void QueueShatter(ARedFactionGlassShardActor* Shard, const FVector& Point, const FVector& IncomingVelocity);
    void RemoveInside(const TArray<FVector>& Origins, float Radius);
    void Clear();
    // White, scattering glass for broken edges, lit like the pane it comes from.
    UMaterialInterface* GetEdgeMaterial(UMaterialInterface* Pane);

    int32 NumPanes() const { return Panes.Num(); }
    int32 NumStanding() const;
    int32 NumBodies() const { return Bodies.Num(); }
    int32 NumCrumbs() const { return Crumbs.Num(); }
    int32 NumLitter() const;

    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual void Deinitialize() override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    struct FPane
    {
        FRedFactionGlassShape Shape;
        TArray<FRedFactionGlassPiece> Pieces;
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInterface> Material;
        FBox Bounds = FBox(ForceInit);
        FVector2D LastImpact = FVector2D::ZeroVector;
        FVector Push = FVector::ZeroVector; // Velocity given to pieces that a hit knocks out.
        FRandomStream Random;
        int32 Bucket = INDEX_NONE;
        bool bChanged = true;
    };
    struct FBody
    {
        TWeakObjectPtr<ARedFactionGlassShardActor> Shard;
        double StartSeconds = 0.0;
        FVector LastPosition = FVector::ZeroVector;
    };
    struct FLaunch
    {
        FRedFactionGlassShape Shape;
        FRedFactionGlassPiece Piece;
        FVector Velocity = FVector::ZeroVector;
        FVector Spin = FVector::ZeroVector;
        int32 Bucket = INDEX_NONE;
        int32 Generation = 0;
        FVector Offset = FVector::ZeroVector;
        FQuat Rotation = FQuat::Identity;
    };
    struct FShatter
    {
        TWeakObjectPtr<ARedFactionGlassShardActor> Shard;
        FVector Point = FVector::ZeroVector;
        FVector Velocity = FVector::ZeroVector;
    };
    struct FCrumb
    {
        FVector Position = FVector::ZeroVector, Velocity = FVector::ZeroVector;
        FVector Corners[3];
        FVector Axis = FVector::UpVector;
        FVector2D UV = FVector2D::ZeroVector;
        float Angle = 0.0f, Spin = 0.0f;
        double ExpirySeconds = 0.0;
        bool bResting = false;
    };
    struct FLitter
    {
        FRedFactionMeshSection Faces, Edges;
        FVector Center = FVector::ZeroVector;
        double ExpirySeconds = 0.0;
    };
    struct FPile
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInterface> Material;
        FIntVector Cell = FIntVector::ZeroValue;
        TArray<FLitter> Pieces; // Oldest first.
        bool bChanged = false;
    };

    UProceduralMeshComponent* NewMesh(bool bShadow);
    void HitPane(FPane& Pane, const FVector2D& Impact, const FVector& Direction, float Force);
    void DropPieces(FPane& Pane, double Now);
    void RebuildPane(FPane& Pane);
    void TouchByCharacters(float DeltaTime);
    void Launch(FLaunch&& Launch);
    bool SpawnBody(const FLaunch& Launch);
    void Scatter(const FRedFactionGlassShape& Shape, const FVector& Center, const FVector& Velocity, double Area, int32 Count);
    void Shatter(const FShatter& Entry);
    void UpdateBodies(double Now);
    bool Settle(ARedFactionGlassShardActor* Shard, bool bForce, double Now);
    void MoveCrumbs(float DeltaTime, double Now);
    void RebuildPile(FPile& Pile);
    void Crunch(double Now);
    bool LevelChanged();
    void PlaySound(const TCHAR* Name, const FVector& Where, float Volume);

    TArray<FPane> Panes;
    TArray<FLaunch> Launches;
    TArray<FBody> Bodies;
    TArray<FShatter> Shatters;
    TArray<FCrumb> Crumbs;
    TArray<FPile> Piles;
    TWeakObjectPtr<UProceduralMeshComponent> CrumbMesh;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> EdgeMaterial;
    UPROPERTY(Transient) TObjectPtr<UTexture2D> EdgeTexture;
    TWeakObjectPtr<AActor> Holder;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    TMap<TWeakObjectPtr<AActor>, FVector> LastBodyPositions;
    int64 LevelGeneration = 0;
    double NextUpdateSeconds = 0.0;
    double NextCrunchSeconds = 0.0;
    double NextSmashSeconds = 0.0;
    FVector LastCrunch = FVector::ZeroVector;
    FRandomStream Random{0x474C5353};
    uint32 CrumbFrame = 0;
    int32 SpawnBudget = BodiesPerFrame;
};
