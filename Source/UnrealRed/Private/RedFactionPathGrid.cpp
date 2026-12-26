#include "RedFactionPathGrid.h"

#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "NavigationSystem.h"
#include "Navigation/NavLinkProxy.h"
#include "NavMesh/RecastNavMesh.h"
#include "RedFactionAIController.h"
#include "RedFactionImportedLevelActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionPathGrid, Log, All);

namespace RedFactionPathGridPrivate
{
    constexpr double StepSeconds = 0.0005;
    constexpr double RebuildSeconds = 8.0;
    constexpr double WantedSeconds = 20.0;
    constexpr int32 MaximumColumns = 40000;
    constexpr double FloorSeparation = 120.0;
    constexpr double MaximumRise = 350.0;
    constexpr double MaximumDetour = 2.5;

    TAutoConsoleVariable<bool> ShowPathGrid(TEXT("RF.ShowPathGrid"), false,
        TEXT("Draws the Unreal AI's path grid near the camera: green is walkable, orange a drop or jump pad, yellow where characters are heading."));
}

FIntPoint FRedFactionPathGrid::GetColumn(const FVector& Location) const
{
    return FIntPoint(FMath::FloorToInt32(Location.X / Spacing), FMath::FloorToInt32(Location.Y / Spacing));
}

int32 FRedFactionPathGrid::AddNode(const FVector& Location, const uint64 Surface)
{
    const FIntPoint Column = GetColumn(Location);
    const int32 Index = Nodes.AddDefaulted();
    Nodes[Index].Location = Location;
    Nodes[Index].Key = FIntVector(Column.X, Column.Y, FMath::RoundToInt32(Location.Z / 100.0));
    Nodes[Index].Surface = Surface;
    Columns.FindOrAdd(Column).Add(Index);
    return Index;
}

void FRedFactionPathGrid::AddLink(const int32 From, const int32 To, const float Length, const bool bJump)
{
    if (From == To || !Nodes.IsValidIndex(From) || !Nodes.IsValidIndex(To) || !FMath::IsFinite(Length)) return;
    for (const FRedFactionPathGridLink& Link : Nodes[From].Links) if (Link.Node == To) return;
    Nodes[From].Links.Add({To, FMath::Max(Length, 1.0f), bJump});
}

void FRedFactionPathGrid::FindReach(const int32 Start, const float MaximumCost, FReach& OutReach,
    const TFunctionRef<float(int32)> CostScale) const
{
    OutReach.Cost.Init(-1.0f, Nodes.Num());
    OutReach.Length.Init(-1.0f, Nodes.Num());
    OutReach.Previous.Init(INDEX_NONE, Nodes.Num());
    OutReach.Order.Reset();
    if (!Nodes.IsValidIndex(Start)) return;
    struct FOpen
    {
        float Cost;
        float Length;
        int32 Node;
        int32 From;
        bool operator<(const FOpen& Other) const { return Cost == Other.Cost ? Node < Other.Node : Cost < Other.Cost; }
    };
    TArray<FOpen> Open;
    TArray<float> Scales;
    Scales.Init(0.0f, Nodes.Num());
    Open.HeapPush({0.0f, 0.0f, Start, INDEX_NONE});
    while (!Open.IsEmpty())
    {
        FOpen Best;
        Open.HeapPop(Best, EAllowShrinking::No);
        if (OutReach.Cost[Best.Node] >= 0.0f) continue;
        OutReach.Cost[Best.Node] = Best.Cost;
        OutReach.Length[Best.Node] = Best.Length;
        OutReach.Previous[Best.Node] = Best.From;
        OutReach.Order.Add(Best.Node);
        for (const FRedFactionPathGridLink& Link : Nodes[Best.Node].Links)
        {
            if (OutReach.Cost[Link.Node] >= 0.0f || Best.Cost + Link.Length > MaximumCost) continue;
            float& Scale = Scales[Link.Node];
            if (Scale == 0.0f) Scale = FMath::Max(CostScale(Link.Node), 1.0f);
            const float Cost = Best.Cost + Link.Length * Scale;
            if (Cost <= MaximumCost) Open.HeapPush({Cost, Best.Length + Link.Length, Link.Node, Best.Node});
        }
    }
}

TArray<int32> FRedFactionPathGrid::GetRoute(const FReach& Reach, const int32 Goal) const
{
    TArray<int32> Route;
    if (!Reach.Cost.IsValidIndex(Goal) || Reach.Cost[Goal] < 0.0f) return Route;
    for (int32 Node = Goal; Node != INDEX_NONE; Node = Reach.Previous[Node]) Route.Add(Node);
    Algo::Reverse(Route);
    return Route;
}

void FRedFactionPathGrid::FindNear(const FVector& Feet, const float MaximumDistance, TArray<int32>& OutNodes) const
{
    OutNodes.Reset();
    if (Feet.ContainsNaN()) return;
    const FIntPoint Middle = GetColumn(Feet);
    const int32 Range = FMath::CeilToInt32(MaximumDistance / Spacing);
    TArray<TPair<double, int32>> Found;
    for (int32 X = -Range; X <= Range; ++X)
        for (int32 Y = -Range; Y <= Range; ++Y)
            if (const TArray<int32>* Column = Columns.Find(Middle + FIntPoint(X, Y)))
                for (const int32 Node : *Column)
                {
                    // Stairs connect heights gradually, floors do not.
                    const double Flat = FVector::Dist2D(Nodes[Node].Location, Feet);
                    const double Height = FMath::Abs(Nodes[Node].Location.Z - Feet.Z);
                    if (Flat <= MaximumDistance && Height <= 80.0 + Flat) Found.Emplace(Flat + Height * 2.0, Node);
                }
    Found.Sort();
    for (const TPair<double, int32>& Entry : Found) OutNodes.Add(Entry.Value);
}

URedFactionPathGridSubsystem* URedFactionPathGridSubsystem::Find(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    return World ? World->GetSubsystem<URedFactionPathGridSubsystem>() : nullptr;
}

bool URedFactionPathGridSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionPathGridSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionPathGridSubsystem, STATGROUP_Tickables);
}

void URedFactionPathGridSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
}

void URedFactionPathGridSubsystem::Deinitialize()
{
    if (auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
        Navigation->OnNavigationGenerationFinishedDelegate.RemoveDynamic(this, &URedFactionPathGridSubsystem::HandleNavigationBuilt);
    Grid.Reset();
    Pending.Reset();
    Super::Deinitialize();
}

void URedFactionPathGridSubsystem::HandleNavigationBuilt(ANavigationData* NavData)
{
    bOutdated = true;
}

ARecastNavMesh* URedFactionPathGridSubsystem::FindMesh() const
{
    auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!Navigation || Navigation->IsNavigationBuildInProgress()) return nullptr;
    return Cast<ARecastNavMesh>(Navigation->GetDefaultNavDataInstance(FNavigationSystem::DontCreate));
}

bool URedFactionPathGridSubsystem::LevelChanged()
{
    ARedFactionImportedLevelActor* Current = nullptr;
    for (TActorIterator<ARedFactionImportedLevelActor> It(GetWorld()); It; ++It)
        if (!It->IsActorBeingDestroyed()) Current = *It;
    const int64 Generation = Current ? Current->GetImportedLevelGeneration() : 0;
    if (Level == Current && LevelGeneration == Generation) return false;
    Level = Current;
    LevelGeneration = Generation;
    return true;
}

TSharedPtr<const FRedFactionPathGrid> URedFactionPathGridSubsystem::Request()
{
    LastWantedTime = GetWorld()->GetTimeSeconds();
    return Grid;
}

int32 URedFactionPathGridSubsystem::FindStart(const FRedFactionPathGrid& Paths, const FVector& Feet) const
{
    TArray<int32> Near;
    Paths.FindNear(Feet, Paths.Spacing * 1.6f, Near);
    const ARecastNavMesh* Mesh = FindMesh();
    for (int32 Index = 0; Mesh && Index < FMath::Min(Near.Num(), 6); ++Index)
    {
        FVector Hit;
        if (!ARecastNavMesh::NavMeshRaycast(Mesh, Feet, Paths.Nodes[Near[Index]].Location, Hit, Mesh->GetDefaultQueryFilter()))
            return Near[Index];
    }
    return Near.IsEmpty() ? INDEX_NONE : Near[0];
}

void URedFactionPathGridSubsystem::Tick(const float DeltaTime)
{
    using namespace RedFactionPathGridPrivate;
    Super::Tick(DeltaTime);
    const double Now = GetWorld()->GetTimeSeconds();
    const bool bShow = ShowPathGrid.GetValueOnGameThread();
    if (!bShow && Now - LastWantedTime > WantedSeconds) return;
    if (LevelChanged())
    {
        Grid.Reset();
        Pending.Reset();
        Stage = EStage::Idle;
        bOutdated = true;
        NextBuildTime = Now;
    }
    if (bShow) Draw();
    if (Stage == EStage::Idle && (!bOutdated || Now < NextBuildTime)) return;
    ARecastNavMesh* Mesh = FindMesh();
    if (!Mesh) return;
    if (Stage == EStage::Idle) Begin(*Mesh);
    Step(*Mesh, StepSeconds);
}

void URedFactionPathGridSubsystem::Begin(ARecastNavMesh& Mesh)
{
    if (auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
        Navigation->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &URedFactionPathGridSubsystem::HandleNavigationBuilt);
    bOutdated = false;
    NextBuildTime = GetWorld()->GetTimeSeconds() + RedFactionPathGridPrivate::RebuildSeconds;
    Pending = MakeShared<FRedFactionPathGrid>();
    // A level far larger than any of the game gets a coarser grid.
    const FVector Extent = Mesh.GetNavMeshBounds().GetSize();
    const double Most = Extent.X * Extent.Y / FMath::Square(static_cast<double>(Pending->Spacing));
    if (Most > RedFactionPathGridPrivate::MaximumColumns)
        Pending->Spacing *= FMath::Sqrt(Most / RedFactionPathGridPrivate::MaximumColumns);
    PendingColumns.Reset();
    KnownColumns.Reset();
    MeshBounds = FBox(ForceInit);
    BuildSeconds = 0.0;
    Next = 0;
    Stage = EStage::Tiles;
}

void URedFactionPathGridSubsystem::Step(ARecastNavMesh& Mesh, const double Seconds)
{
    const double Start = FPlatformTime::Seconds();
    while (Stage != EStage::Idle && FPlatformTime::Seconds() - Start < Seconds)
    {
        switch (Stage)
        {
            case EStage::Tiles:
            {
                TArray<FNavTileRef> Tiles;
                Mesh.GetAllNavMeshTiles(Tiles);
                for (const FNavTileRef Tile : Tiles)
                {
                    const FBox Box = Mesh.GetNavMeshTileBounds(Tile);
                    if (!Box.IsValid) continue;
                    MeshBounds += Box;
                    const FIntPoint Low = Pending->GetColumn(Box.Min), High = Pending->GetColumn(Box.Max);
                    for (int32 X = Low.X; X <= High.X; ++X)
                        for (int32 Y = Low.Y; Y <= High.Y; ++Y) KnownColumns.Add(FIntPoint(X, Y));
                }
                PendingColumns = KnownColumns.Array();
                KnownColumns.Empty();
                Next = 0;
                Stage = EStage::Places;
                break;
            }
            case EStage::Places:
                if (Next >= PendingColumns.Num()) { Next = 0; Stage = EStage::Ways; break; }
                AddPlaces(Mesh, PendingColumns[Next++]);
                break;
            case EStage::Ways:
                if (Next >= Pending->Nodes.Num()) { Stage = EStage::Finish; break; }
                AddWays(Mesh, Next++);
                break;
            default:
            {
                AddJumpWays();
                Stage = EStage::Idle;
                PendingColumns.Empty();
                int32 Ways = 0;
                for (const FRedFactionPathGridNode& Node : Pending->Nodes) Ways += Node.Links.Num();
                LastBuildSeconds = BuildSeconds + FPlatformTime::Seconds() - Start;
                UE_LOG(LogRedFactionPathGrid, Log, TEXT("RF_PATH_GRID places=%d ways=%d spacing=%.0f work_ms=%.1f"),
                    Pending->Nodes.Num(), Ways, Pending->Spacing, LastBuildSeconds * 1000.0);
                Grid = Pending->Nodes.IsEmpty() ? nullptr : Pending;
                bOutdated |= !Grid; // The level is still coming in.
                Pending.Reset();
                return;
            }
        }
    }
    BuildSeconds += FPlatformTime::Seconds() - Start;
}

void URedFactionPathGridSubsystem::AddPlaces(const ARecastNavMesh& Mesh, const FIntPoint& Column)
{
    const double Side = Pending->Spacing;
    const FVector Middle((Column.X + 0.5) * Side, (Column.Y + 0.5) * Side, MeshBounds.GetCenter().Z);
    TArray<double, TInlineAllocator<8>> Floors;
    // The middle where possible, otherwise beside it: corridors are narrow.
    for (const FVector2D& Offset : {FVector2D(0, 0), FVector2D(0.33, 0), FVector2D(-0.33, 0), FVector2D(0, 0.33), FVector2D(0, -0.33),
             FVector2D(0.33, 0.33), FVector2D(-0.33, 0.33), FVector2D(0.33, -0.33), FVector2D(-0.33, -0.33)})
    {
        TArray<FNavLocation> Hits;
        if (!Mesh.ProjectPointMulti(Middle + FVector(Offset.X * Side, Offset.Y * Side, 0.0), Hits, FVector(10, 10, 0),
                MeshBounds.Min.Z - 50.0, MeshBounds.Max.Z + 50.0, Mesh.GetDefaultQueryFilter())) continue;
        Hits.Sort([](const FNavLocation& Left, const FNavLocation& Right) { return Left.Location.Z < Right.Location.Z; });
        for (const FNavLocation& Hit : Hits)
        {
            if (Floors.ContainsByPredicate([&Hit](const double Floor)
                { return FMath::Abs(Floor - Hit.Location.Z) < RedFactionPathGridPrivate::FloorSeparation; })) continue;
            Floors.Add(Hit.Location.Z);
            Pending->AddNode(Hit.Location, Hit.NodeRef);
        }
    }
}

void URedFactionPathGridSubsystem::AddWays(const ARecastNavMesh& Mesh, const int32 Node)
{
    using namespace RedFactionPathGridPrivate;
    const FVector From = Pending->Nodes[Node].Location;
    const FIntPoint Middle = Pending->GetColumn(From);
    const FSharedConstNavQueryFilter Filter = Mesh.GetDefaultQueryFilter();
    for (int32 X = -1; X <= 1; ++X)
        for (int32 Y = -1; Y <= 1; ++Y)
        {
            const TArray<int32>* Column = Pending->Columns.Find(Middle + FIntPoint(X, Y));
            if (!Column) continue;
            for (const int32 Other : *Column)
            {
                const FVector To = Pending->Nodes[Other].Location;
                const double Distance = FVector::Dist(From, To);
                if (Other <= Node || FMath::Abs(To.Z - From.Z) > MaximumRise) continue;
                FVector Hit;
                ARecastNavMesh::FRaycastResult Result;
                if (!ARecastNavMesh::NavMeshRaycast(&Mesh, From, To, Hit, Filter, nullptr, Result) &&
                    Result.GetLastNodeRef() == Pending->Nodes[Other].Surface)
                {
                    Pending->AddLink(Node, Other, Distance);
                    Pending->AddLink(Other, Node, Distance);
                    continue;
                }
                // Around a corner, or down where there is no way back up.
                const auto FindWay = [&](const int32 Start, const int32 End)
                {
                    const double Limit = Distance * MaximumDetour + 100.0;
                    FPathFindingQuery Query(nullptr, Mesh, Pending->Nodes[Start].Location, Pending->Nodes[End].Location, Filter, nullptr, Limit);
                    Query.SetAllowPartialPaths(false);
                    const FPathFindingResult Way = Mesh.FindPath(FNavAgentProperties(), Query);
                    if (!Way.IsSuccessful() || !Way.Path.IsValid() || Way.IsPartial() || Way.Path->GetLength() > Limit) return false;
                    bool bJump = false;
                    for (const FNavPathPoint& Point : Way.Path->GetPathPoints()) bJump |= FNavMeshNodeFlags(Point.Flags).IsNavLink();
                    Pending->AddLink(Start, End, Way.Path->GetLength(), bJump);
                    return true;
                };
                FindWay(Node, Other);
                FindWay(Other, Node);
            }
        }
}

void URedFactionPathGridSubsystem::AddJumpWays()
{
    for (TActorIterator<ANavLinkProxy> It(GetWorld()); It; ++It)
        for (const FNavigationLink& Link : It->PointLinks)
        {
            TArray<int32> Left, Right;
            Pending->FindNear(It->GetActorTransform().TransformPosition(Link.Left), Pending->Spacing * 1.5f, Left);
            Pending->FindNear(It->GetActorTransform().TransformPosition(Link.Right), Pending->Spacing * 1.5f, Right);
            if (Left.IsEmpty() || Right.IsEmpty()) continue;
            const float Length = FVector::Dist(Pending->Nodes[Left[0]].Location, Pending->Nodes[Right[0]].Location);
            if (Link.Direction != ENavLinkDirection::RightToLeft) Pending->AddLink(Left[0], Right[0], Length, true);
            if (Link.Direction != ENavLinkDirection::LeftToRight) Pending->AddLink(Right[0], Left[0], Length, true);
        }
}

void URedFactionPathGridSubsystem::Draw() const
{
#if ENABLE_DRAW_DEBUG
    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Grid || !Player || GetWorld()->GetNetMode() == NM_DedicatedServer) return;
    FVector Eye;
    FRotator Turn;
    Player->GetPlayerViewPoint(Eye, Turn);
    const FVector Up(0, 0, 12);
    for (int32 Index = 0; Index < Grid->Nodes.Num(); ++Index)
    {
        const FRedFactionPathGridNode& Node = Grid->Nodes[Index];
        if (FVector::DistSquared(Node.Location, Eye) > FMath::Square(3500.0)) continue;
        DrawDebugPoint(GetWorld(), Node.Location + Up, 9.0f, FColor(60, 220, 90));
        for (const FRedFactionPathGridLink& Link : Node.Links)
            if (Link.bJump || Index < Link.Node)
                DrawDebugLine(GetWorld(), Node.Location + Up, Grid->Nodes[Link.Node].Location + Up,
                    Link.bJump ? FColor(255, 140, 20) : FColor(30, 130, 55), false, -1.0f, 0, 1.5f);
    }
    for (TActorIterator<ARedFactionAIController> It(GetWorld()); It; ++It)
    {
        TArray<FVector> Points;
        if (!It->GetPawn() || !It->GetUnrealPathGridRoute(Points)) continue;
        FVector From = It->GetPawn()->GetNavAgentLocation() + Up * 2.0;
        for (const FVector& Point : Points)
        {
            DrawDebugLine(GetWorld(), From, Point + Up * 2.0, FColor::Yellow, false, -1.0f, 0, 4.0f);
            From = Point + Up * 2.0;
        }
        DrawDebugPoint(GetWorld(), From, 16.0f, FColor::Yellow);
    }
#endif
}
