#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RedFactionPathGrid.generated.h"

class ANavigationData;
class ARecastNavMesh;

struct FRedFactionPathGridLink
{
    int32 Node = INDEX_NONE;
    float Length = 0.0f;
    bool bJump = false; // A drop, a jump pad or another route that is not plain walking.
};

struct FRedFactionPathGridNode
{
    FVector Location = FVector::ZeroVector; // On the floor.
    FIntVector Key = FIntVector::ZeroValue; // The same place keeps its key when the grid is rebuilt.
    uint64 Surface = 0;
    TArray<FRedFactionPathGridLink> Links;
};

/**
 * Places to stand, about three metres apart, and the ways between them. The
 * navigation mesh answers how to reach a place; this answers which places
 * there are and how far each of them is, for many places at once.
 */
class UNREALRED_API FRedFactionPathGrid
{
public:
    static constexpr float DefaultSpacing = 300.0f;

    struct FReach
    {
        TArray<float> Cost; // Negative where not reached.
        TArray<float> Length;
        TArray<int32> Previous;
        TArray<int32> Order; // Nearest first, beginning with the start.
    };

    // Walks outward from a node. CostScale (at least 1) can make places
    // expensive to pass; the length stays the real one.
    void FindReach(int32 Start, float MaximumCost, FReach& OutReach,
        TFunctionRef<float(int32)> CostScale = [](int32) { return 1.0f; }) const;
    // From the start to the goal, both included. Empty when it was not reached.
    TArray<int32> GetRoute(const FReach& Reach, int32 Goal) const;
    // Nodes around a place on its own floor, nearest first.
    void FindNear(const FVector& Feet, float MaximumDistance, TArray<int32>& OutNodes) const;
    FIntPoint GetColumn(const FVector& Location) const;
    int32 AddNode(const FVector& Location, uint64 Surface = 0);
    void AddLink(int32 From, int32 To, float Length, bool bJump = false);

    TArray<FRedFactionPathGridNode> Nodes;
    TMap<FIntPoint, TArray<int32>> Columns;
    float Spacing = DefaultSpacing;
};

/**
 * Builds the path grid of the current level in small steps, only while the
 * Unreal AI asks for it, and again after the walkable area has changed.
 */
UCLASS()
class UNREALRED_API URedFactionPathGridSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static URedFactionPathGridSubsystem* Find(const UObject* WorldContext);
    // Null until a grid is ready. Asking for it is what gets it built.
    TSharedPtr<const FRedFactionPathGrid> Request();
    // The node to start from: near, on the same floor and not behind a wall.
    int32 FindStart(const FRedFactionPathGrid& Paths, const FVector& Feet) const;
    bool IsBuilding() const { return Stage != EStage::Idle; }
    double GetLastBuildSeconds() const { return LastBuildSeconds; }

    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;

protected:
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
    friend class FRedFactionPathGridRuntimeTest;
    enum class EStage : uint8 { Idle, Tiles, Places, Ways, Finish };

    UFUNCTION()
    void HandleNavigationBuilt(ANavigationData* NavData);
    ARecastNavMesh* FindMesh() const;
    bool LevelChanged();
    void Begin(ARecastNavMesh& Mesh);
    void Step(ARecastNavMesh& Mesh, double Seconds);
    void AddPlaces(const ARecastNavMesh& Mesh, const FIntPoint& Column);
    void AddWays(const ARecastNavMesh& Mesh, int32 Node);
    void AddJumpWays();
    void Draw() const;

    TSharedPtr<const FRedFactionPathGrid> Grid;
    TSharedPtr<FRedFactionPathGrid> Pending;
    TArray<FIntPoint> PendingColumns;
    TSet<FIntPoint> KnownColumns;
    TWeakObjectPtr<UObject> Level;
    int64 LevelGeneration = 0;
    FBox MeshBounds = FBox(ForceInit);
    EStage Stage = EStage::Idle;
    int32 Next = 0;
    bool bOutdated = true;
    double LastWantedTime = -1000.0;
    double NextBuildTime = 0.0;
    double BuildSeconds = 0.0;
    double LastBuildSeconds = 0.0;
};
