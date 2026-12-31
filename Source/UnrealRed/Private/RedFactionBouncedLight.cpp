#include "RedFactionBouncedLight.h"

#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/MapBuildDataRegistry.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "PixelFormat.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "UObject/UObjectIterator.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/PointLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInterface.h"
#include "RedFactionLevelMeshComponent.h"
#include "ShaderCompiler.h"
#endif

#include <algorithm>

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionBouncedLight, Log, All);

namespace
{
    TAutoConsoleVariable<int32> CVarBouncedLight(
        TEXT("RF.BouncedLight"), 0,
        TEXT("Unreal look. 1: light bounced off walls, worked out from the lamps when a level loads and again when walls break or lamps change. 0: none (default)."));

    constexpr int32 RayCount = 128;
    constexpr int32 BounceCount = 5;
    // Open levels get a wider grid, or they would take half a minute.
    constexpr int32 MaximumBricks = 3000;

    struct FHit
    {
        float Distance = UE_MAX_FLT;
        float U = 0.0f;
        float V = 0.0f;
        int32 Triangle = INDEX_NONE;
    };

    // A tree of boxes around the triangles.
    class FTree
    {
    public:
        FTree(const TArray<FVector3f>& Corners, TArray<int32>&& Which)
            : Order(MoveTemp(Which))
        {
            const int32 Count = Order.Num();
            Centers.SetNumUninitialized(Corners.Num() / 3);
            for (const int32 Index : Order)
            {
                Centers[Index] = (Corners[Index * 3] + Corners[Index * 3 + 1] + Corners[Index * 3 + 2]) / 3.0f;
            }
            Nodes.Reserve(FMath::Max(Count, 1));
            Nodes.AddDefaulted();
            if (Count > 0) Split(Corners, 0, 0, Count);
            Triangles.SetNumUninitialized(Count);
            for (int32 Index = 0; Index < Count; ++Index)
            {
                const int32 From = Order[Index] * 3;
                Triangles[Index] = {Corners[From], Corners[From + 1] - Corners[From], Corners[From + 2] - Corners[From]};
            }
            Centers.Empty();
        }

        // With bAny, the first hit found will do.
        bool Trace(const FVector3f& From, const FVector3f& Direction, const float Farthest, FHit& Out, const bool bAny) const
        {
            if (Triangles.IsEmpty()) return false;
            const auto Invert = [](const float Value) { return 1.0f / (FMath::Abs(Value) > 1.e-12f ? Value : 1.e-12f); };
            const FVector3f Inverse(Invert(Direction.X), Invert(Direction.Y), Invert(Direction.Z));
            Out.Distance = Farthest;
            Out.Triangle = INDEX_NONE;
            int32 Stack[96];
            int32 Depth = 0;
            Stack[Depth++] = 0;
            while (Depth > 0)
            {
                const FNode& Node = Nodes[Stack[--Depth]];
                if (Node.Enter(From, Inverse, Out.Distance) == UE_MAX_FLT) continue;
                if (Node.Count > 0)
                {
                    for (int32 Index = Node.First; Index < Node.First + Node.Count; ++Index)
                    {
                        const FTriangle& Triangle = Triangles[Index];
                        const FVector3f P = FVector3f::CrossProduct(Direction, Triangle.Side2);
                        const float Determinant = FVector3f::DotProduct(Triangle.Side1, P);
                        if (FMath::Abs(Determinant) < 1.e-9f) continue;
                        const float Scale = 1.0f / Determinant;
                        const FVector3f T = From - Triangle.Corner;
                        const float U = FVector3f::DotProduct(T, P) * Scale;
                        if (U < 0.0f || U > 1.0f) continue;
                        const FVector3f Q = FVector3f::CrossProduct(T, Triangle.Side1);
                        const float V = FVector3f::DotProduct(Direction, Q) * Scale;
                        if (V < 0.0f || U + V > 1.0f) continue;
                        const float Distance = FVector3f::DotProduct(Triangle.Side2, Q) * Scale;
                        if (Distance <= 0.01f || Distance >= Out.Distance) continue;
                        Out = {Distance, U, V, Order[Index]};
                        if (bAny) return true;
                    }
                    continue;
                }
                const float Left = Nodes[Node.First].Enter(From, Inverse, Out.Distance);
                const float Right = Nodes[Node.First + 1].Enter(From, Inverse, Out.Distance);
                // The nearer one goes on top.
                const int32 Near = Left <= Right ? Node.First : Node.First + 1;
                const int32 Far = Left <= Right ? Node.First + 1 : Node.First;
                if (FMath::Max(Left, Right) < UE_MAX_FLT) Stack[Depth++] = Far;
                if (FMath::Min(Left, Right) < UE_MAX_FLT) Stack[Depth++] = Near;
            }
            return Out.Triangle != INDEX_NONE;
        }

    private:
        struct FNode
        {
            FVector3f Min = FVector3f(UE_MAX_FLT);
            int32 First = 0; // A triangle, or the first of two children.
            FVector3f Max = FVector3f(-UE_MAX_FLT);
            int32 Count = 0;

            float Enter(const FVector3f& From, const FVector3f& Inverse, const float Farthest) const
            {
                const FVector3f A = (Min - From) * Inverse;
                const FVector3f B = (Max - From) * Inverse;
                const float Near = FMath::Max(FMath::Max3(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y), FMath::Min(A.Z, B.Z)), 0.0f);
                const float Far = FMath::Min(FMath::Min3(FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y), FMath::Max(A.Z, B.Z)), Farthest);
                return Near <= Far ? Near : UE_MAX_FLT;
            }
        };
        struct FTriangle { FVector3f Corner, Side1, Side2; };

        void Split(const TArray<FVector3f>& Corners, const int32 Index, const int32 First, const int32 Count)
        {
            FNode Node;
            FVector3f Low(UE_MAX_FLT), High(-UE_MAX_FLT);
            for (int32 At = First; At < First + Count; ++At)
            {
                for (int32 Corner = 0; Corner < 3; ++Corner)
                {
                    Node.Min = Node.Min.ComponentMin(Corners[Order[At] * 3 + Corner]);
                    Node.Max = Node.Max.ComponentMax(Corners[Order[At] * 3 + Corner]);
                }
                Low = Low.ComponentMin(Centers[Order[At]]);
                High = High.ComponentMax(Centers[Order[At]]);
            }
            const FVector3f Size = High - Low;
            const int32 Axis = Size.X >= Size.Y && Size.X >= Size.Z ? 0 : Size.Y >= Size.Z ? 1 : 2;
            if (Count <= 4)
            {
                Node.First = First;
                Node.Count = Count;
                Nodes[Index] = Node;
                return;
            }
            const int32 Half = Count / 2;
            std::nth_element(Order.GetData() + First, Order.GetData() + First + Half, Order.GetData() + First + Count,
                [this, Axis](const int32 A, const int32 B) { return Centers[A][Axis] < Centers[B][Axis]; });
            Node.First = Nodes.AddDefaulted(2);
            Nodes[Index] = Node;
            Split(Corners, Node.First, First, Half);
            Split(Corners, Node.First + 1, First + Half, Count - Half);
        }

        TArray<FNode> Nodes;
        TArray<int32> Order;
        TArray<FVector3f> Centers;
        TArray<FTriangle> Triangles;
    };

    void Basis(const FVector3f& N, float (&Out)[9])
    {
        Out[0] = 0.282095f;
        Out[1] = -0.488603f * N.Y;
        Out[2] = 0.488603f * N.Z;
        Out[3] = -0.488603f * N.X;
        Out[4] = 1.092548f * N.X * N.Y;
        Out[5] = -1.092548f * N.Y * N.Z;
        Out[6] = 0.315392f * (3.0f * N.Z * N.Z - 1.0f);
        Out[7] = -1.092548f * N.X * N.Z;
        Out[8] = 0.546274f * (N.X * N.X - N.Y * N.Y);
    }

    // What a surface facing N receives from the light in a probe.
    FVector3f Receive(const RedFactionBouncedLight::FProbe& Probe, const FVector3f& N)
    {
        float Y[9];
        Basis(N, Y);
        FVector3f Sum = Probe.C[0] * (Y[0] * UE_PI);
        for (int32 Index = 1; Index < 4; ++Index) Sum += Probe.C[Index] * (Y[Index] * UE_TWO_PI / 3.0f);
        for (int32 Index = 4; Index < 9; ++Index) Sum += Probe.C[Index] * (Y[Index] * UE_PI / 4.0f);
        return Sum.ComponentMax(FVector3f::ZeroVector);
    }

    // Light a lamp sends from P towards X, before shadows and the surface.
    float LampPower(const RedFactionBouncedLight::FLamp& Lamp, const FVector3f& Direction, const float Distance)
    {
        const float Share = FMath::Square(Distance / Lamp.Reach);
        if (Share >= 1.0f) return 0.0f;
        float Power = Lamp.Exponent > 0.0f
            ? FMath::Pow(1.0f - Share, Lamp.Exponent)
            : FMath::Square(1.0f - Share * Share) * 10000.0f / FMath::Max(Distance * Distance, 1.0f);
        if (Lamp.CosOuter > -1.5f)
        {
            Power *= FMath::Square(FMath::Clamp((FVector3f::DotProduct(Direction, Lamp.Aim) - Lamp.CosOuter) /
                FMath::Max(Lamp.CosInner - Lamp.CosOuter, 1.e-4f), 0.0f, 1.0f));
        }
        return Power;
    }

    // Light a surface gets from a lamp of strength one.
    float LampShare(const FTree& Tree, const RedFactionBouncedLight::FLamp& Lamp,
        const FVector3f& At, const FVector3f& Normal, FRandomStream& Random)
    {
        const FVector3f From = At + Normal * 0.2f;
        const FVector3f P = Lamp.At + FVector3f(Random.VRand()) * Lamp.Radius +
            Lamp.Along * (Lamp.Length * (Random.GetFraction() - 0.5f));
        FVector3f Way = P - From;
        const float Distance = Way.Size();
        if (Distance < 0.1f) return 0.0f;
        Way /= Distance;
        const float Facing = FVector3f::DotProduct(Normal, Way);
        if (Facing <= 0.0f) return 0.0f;
        const float Power = LampPower(Lamp, -Way, Distance) * Facing;
        if (Power <= 0.0f) return 0.0f;
        // A lamp sits inside its fixture, so the last bit of the way is free.
        FHit Hit;
        return Tree.Trace(From, Way, Distance - FMath::Min(40.0f, Distance * 0.5f), Hit, true) ? 0.0f : Power;
    }

    // Whether a way of a given length touches a box.
    bool Crosses(const FBox3f& Box, const FVector3f& From, const FVector3f& Way)
    {
        float Near = 0.0f, Far = 1.0f;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            if (FMath::Abs(Way[Axis]) < 1.e-6f)
            {
                if (From[Axis] < Box.Min[Axis] || From[Axis] > Box.Max[Axis]) return false;
                continue;
            }
            const float A = (Box.Min[Axis] - From[Axis]) / Way[Axis], B = (Box.Max[Axis] - From[Axis]) / Way[Axis];
            Near = FMath::Max(Near, FMath::Min(A, B));
            Far = FMath::Min(Far, FMath::Max(A, B));
        }
        return Near <= Far;
    }

    // Conservative: may name a brick that the triangle just misses.
    template<typename FunctionType>
    void VisitBricks(const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& Origin,
        const float Size, const FIntVector& Bricks, FunctionType&& Visit)
    {
        const FVector3f Low = (A.ComponentMin(B).ComponentMin(C) - Origin) / Size - FVector3f(0.02f);
        const FVector3f High = (A.ComponentMax(B).ComponentMax(C) - Origin) / Size + FVector3f(0.02f);
        const FIntVector From(FMath::Max(FMath::FloorToInt32(Low.X), 0), FMath::Max(FMath::FloorToInt32(Low.Y), 0), FMath::Max(FMath::FloorToInt32(Low.Z), 0));
        const FIntVector To(FMath::Min(FMath::FloorToInt32(High.X), Bricks.X - 1), FMath::Min(FMath::FloorToInt32(High.Y), Bricks.Y - 1), FMath::Min(FMath::FloorToInt32(High.Z), Bricks.Z - 1));
        const FVector3f Normal = FVector3f::CrossProduct(B - A, C - A).GetSafeNormal();
        const float Extent = (FMath::Abs(Normal.X) + FMath::Abs(Normal.Y) + FMath::Abs(Normal.Z)) * Size * 0.52f;
        for (int32 Z = From.Z; Z <= To.Z; ++Z)
        for (int32 Y = From.Y; Y <= To.Y; ++Y)
        for (int32 X = From.X; X <= To.X; ++X)
        {
            const FVector3f Center = Origin + (FVector3f(X, Y, Z) + FVector3f(0.5f)) * Size;
            if (FMath::Abs(FVector3f::DotProduct(Center - A, Normal)) <= Extent) Visit((Z * Bricks.Y + Y) * Bricks.X + X);
        }
    }

    TArray<FVector3f> SphereDirections(const int32 Count)
    {
        TArray<FVector3f> Out;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const float Z = 1.0f - (2.0f * Index + 1.0f) / Count;
            const float Angle = Index * 2.39996323f;
            const float Side = FMath::Sqrt(FMath::Max(1.0f - Z * Z, 0.0f));
            Out.Emplace(Side * FMath::Cos(Angle), Side * FMath::Sin(Angle), Z);
        }
        return Out;
    }

    constexpr float Denormalize[9] = {1.0f,
        0.488603f / 0.282095f, 0.488603f / 0.282095f, 0.488603f / 0.282095f, 1.092548f / 0.282095f,
        1.092548f / 0.282095f, 4.0f * 0.315392f / 0.282095f, 1.092548f / 0.282095f, 2.0f * 0.546274f / 0.282095f};
}

namespace RedFactionBouncedLight
{
    bool IsWanted()
    {
        return CVarBouncedLight.GetValueOnGameThread() != 0;
    }

    FVector3f FVolume::Irradiance(const FVector3f& At, const FVector3f& Normal) const
    {
        const FVector3f Place = (At - Origin) / Spacing;
        const FIntVector Low(FMath::FloorToInt32(Place.X), FMath::FloorToInt32(Place.Y), FMath::FloorToInt32(Place.Z));
        const FVector3f Part = Place - FVector3f(Low.X, Low.Y, Low.Z);
        FVector3f Sum = FVector3f::ZeroVector;
        float Total = 0.0f;
        for (int32 Corner = 0; Corner < 8; ++Corner)
        {
            const FIntVector Step(Corner & 1, Corner >> 1 & 1, Corner >> 2);
            const FIntVector Point = Low + Step;
            if (Point.X < 0 || Point.Y < 0 || Point.Z < 0 || Point.X >= Points.X || Point.Y >= Points.Y || Point.Z >= Points.Z) continue;
            const int32 Probe = ProbeAt[(Point.Z * Points.Y + Point.Y) * Points.X + Point.X];
            if (Probe == INDEX_NONE || !Valid[Probe]) continue;
            const float Weight = (Step.X ? Part.X : 1.0f - Part.X) * (Step.Y ? Part.Y : 1.0f - Part.Y) * (Step.Z ? Part.Z : 1.0f - Part.Z);
            Sum += Receive(Probes[Probe], Normal) * Weight;
            Total += Weight;
        }
        return Total > 1.e-3f ? Sum / Total : FVector3f::ZeroVector;
    }

    // Everything that a later change can use again. Random choices depend on the
    // place only, so an update ends up where a fresh start would.
    class FSolver
    {
    public:
        TSharedPtr<FVolume> Solve(FRequest&& Request, const std::atomic<bool>& bCancel)
        {
            const double Started = FPlatformTime::Seconds();
            FUpdate Update;
            if (!Prepare(Request, Update, bCancel)) return nullptr;
            const TSharedPtr<FVolume> Out = Bounce(bCancel);
            if (Out)
            {
                Out->Seconds = FPlatformTime::Seconds() - Started;
                Out->TracedRays = Update.Rays;
                Out->bFresh = Update.bFresh;
            }
            return Out;
        }

    private:
        static constexpr int32 TurnCount = 64;
        static constexpr int32 GroupSize = 256;
        // What a ray meets: a patch, or one of these, or the back of a triangle.
        static constexpr int32 Nothing = -1;
        static constexpr int32 NotTraced = -2;
        static constexpr int32 FirstBack = -3;

        struct FPatch { FVector3f At, Direct, Glow; int32 Triangle, Cell; };
        struct FShare { int32 Patch; float Amount; };
        struct FLampState { FLamp Lamp; TArray<FShare> Shares; };
        struct FUpdate { std::atomic<int64> Rays{0}; bool bFresh = false; };

        static constexpr EParallelForFlags Quietly = EParallelForFlags::BackgroundPriority | EParallelForFlags::Unbalanced;

        static uint32 PlaceHash(const FVector3f& At)
        {
            return FCrc::MemCrc32(&At, sizeof(At));
        }

        uint32 TriangleHash(const FLevelShape& From, const int32 Index) const
        {
            return FCrc::MemCrc32(&From.Corners[Index * 3], sizeof(FVector3f) * 3);
        }

        bool Prepare(FRequest& Request, FUpdate& Update, const std::atomic<bool>& bCancel)
        {
            FLevelShape& New = Request.Scene;
            const bool bShape = !New.Normals.IsEmpty();
            if (Shape.Normals.IsEmpty() || (bShape && !ChangeShape(New, Update, bCancel)) || !Covers(New.Lamps))
            {
                if (bCancel) return false;
                FLevelShape All;
                if (bShape) All = MoveTemp(New);
                else
                {
                    for (int32 Index = 0; Index < Shape.Normals.Num(); ++Index)
                    {
                        if (Dead[Index]) continue;
                        All.Corners.Append(&Shape.Corners[Index * 3], 3);
                        All.Normals.Add(Shape.Normals[Index]);
                        All.Colors.Add(Shape.Colors[Index]);
                        All.TwoSided.Add(Shape.TwoSided[Index]);
                    }
                    All.Lamps = MoveTemp(New.Lamps);
                }
                Update.bFresh = true;
                return Begin(MoveTemp(All), Update, bCancel);
            }
            ChangeLamps(New.Lamps, Update, bCancel);
            return !bCancel;
        }

        FBox3f Reached(const TArray<FLamp>& Lamps) const
        {
            FBox3f LampBox(ForceInit);
            for (const FLamp& Lamp : Lamps) LampBox += FBox3f(Lamp.At, Lamp.At).ExpandBy(FMath::Min(Lamp.Reach, 3000.0f) + 1500.0f);
            return LevelBox.Overlap(LampBox);
        }

        FBox3f GridBox() const
        {
            return FBox3f(Volume.Origin, Volume.Origin + FVector3f(Volume.Bricks.X, Volume.Bricks.Y, Volume.Bricks.Z) * (Volume.Spacing * FVolume::BrickSize));
        }

        bool Covers(const TArray<FLamp>& Lamps) const
        {
            if (Lamps.IsEmpty()) return true;
            const FBox3f Box = Reached(Lamps);
            return !Box.IsValid || GridBox().IsInsideOrOn(Box);
        }

        // Starts over.
        bool Begin(FLevelShape&& Scene, FUpdate& Update, const std::atomic<bool>& bCancel)
        {
            const TArray<FLamp> NewLamps = MoveTemp(Scene.Lamps);
            Shape = MoveTemp(Scene);
            const int32 TriangleCount = Shape.Normals.Num();
            Dead.Init(0, TriangleCount);
            DeadCount = 0;
            Volume = FVolume();
            Places.Reset(); Grid.Reset(); Turns.Reset(); Sights.Reset(); Patches.Reset(); PatchAt.Reset();
            PatchStart.Reset(); PatchSide.Reset(); GroupBoxes.Reset(); LampStates.Reset();
            LevelBox = FBox3f(ForceInit);
            for (const FVector3f& Corner : Shape.Corners) LevelBox += Corner;
            if (TriangleCount == 0 || NewLamps.IsEmpty()) { Shape = FLevelShape(); return false; }
            PlantTree();

            // The grid covers what lamps can reach and the rooms around it.
            const FBox3f Box = Reached(NewLamps);
            if (!Box.IsValid) { Shape = FLevelShape(); return false; }
            if (Directions.IsEmpty())
            {
                Directions = SphereDirections(RayCount);
                for (int32 Turn = 0; Turn < TurnCount; ++Turn)
                {
                    FRandomStream Random(Turn * 7919 + 17);
                    const FQuat4f Rotation(FVector3f(Random.VRand()), Random.FRandRange(0.0f, UE_TWO_PI));
                    for (const FVector3f& Direction : Directions)
                    {
                        const FVector3f Turned = Rotation.RotateVector(Direction);
                        TurnedDirections.Add(Turned);
                        Basis(Turned, TurnedBasis.AddDefaulted_GetRef().Y);
                    }
                }
            }
            for (Volume.Spacing = 100.0f;; Volume.Spacing *= 1.25f)
            {
                if (bCancel) return false;
                const float Size = Volume.Spacing * FVolume::BrickSize;
                const FVector3f Extent = Box.GetSize() / Size;
                // An empty rim, as Unreal stretches the last hundredth of a volume to infinity.
                const auto Fit = [](const float Length) { return FMath::CeilToInt32(Length) + 2; };
                Volume.Bricks = FIntVector(Fit(Extent.X), Fit(Extent.Y), Fit(Extent.Z));
                if (Volume.Bricks.GetMax() > 98) continue;
                Volume.Origin = Box.GetCenter() - FVector3f(Volume.Bricks.X, Volume.Bricks.Y, Volume.Bricks.Z) * (Size * 0.5f);
                // Levels are built on eighths of a metre. A probe right on a wall sees
                // nothing on one side, so all probes keep off those planes.
                for (int32 Axis = 0; Axis < 3; ++Axis) Volume.Origin[Axis] = (FMath::RoundToFloat(Volume.Origin[Axis] / 12.5f) + 0.5f) * 12.5f;
                Volume.BrickSlots.Init(0, Volume.Bricks.X * Volume.Bricks.Y * Volume.Bricks.Z);
                const TArray<uint8> Wanted = WantedBricks(0, GridBox());
                int32 Count = 0;
                for (const uint8 Brick : Wanted) Count += Brick;
                if (Count == 0) { Shape = FLevelShape(); return false; }
                if (Count > MaximumBricks) continue;
                Volume.Points = Volume.Bricks * FVolume::BrickSize + FIntVector(1);
                Volume.ProbeAt.Init(INDEX_NONE, Volume.Points.X * Volume.Points.Y * Volume.Points.Z);
                AddBricks(Wanted);
                break;
            }
            AddPatches(0);
            Look(nullptr, FBox3f(ForceInit), 0, Update, bCancel);
            if (bCancel) return false;
            ChangeLamps(NewLamps, Update, bCancel);
            return !bCancel;
        }

        // False: start over.
        bool ChangeShape(const FLevelShape& New, FUpdate& Update, const std::atomic<bool>& bCancel)
        {
            const int32 OldCount = Shape.Normals.Num();
            TMultiMap<uint32, int32> Known;
            Known.Reserve(OldCount);
            for (int32 Index = 0; Index < OldCount; ++Index) if (!Dead[Index]) Known.Add(TriangleHash(Shape, Index), Index);
            TArray<int32> Added;
            for (int32 Index = 0; Index < New.Normals.Num(); ++Index)
            {
                const uint32 Hash = TriangleHash(New, Index);
                int32 Same = INDEX_NONE;
                for (auto It = Known.CreateKeyIterator(Hash); It; ++It)
                {
                    const int32 Old = It.Value();
                    if (FMemory::Memcmp(&Shape.Corners[Old * 3], &New.Corners[Index * 3], sizeof(FVector3f) * 3) != 0 ||
                        !Shape.Colors[Old].Equals(New.Colors[Index], 1.e-4f) || Shape.TwoSided[Old] != New.TwoSided[Index] ||
                        FVector3f::DotProduct(Shape.Normals[Old], New.Normals[Index]) < 0.0f) continue;
                    Same = Old;
                    It.RemoveCurrent();
                    break;
                }
                if (Same == INDEX_NONE) Added.Add(Index);
            }
            if (Known.IsEmpty() && Added.IsEmpty()) return true;
            FBox3f Changed(ForceInit);
            for (const auto& Pair : Known)
            {
                for (int32 Corner = 0; Corner < 3; ++Corner) Changed += Shape.Corners[Pair.Value * 3 + Corner];
            }
            for (const int32 Index : Added)
            {
                for (int32 Corner = 0; Corner < 3; ++Corner) Changed += New.Corners[Index * 3 + Corner];
            }
            // The old triangles stay as numbers until there are too many of them.
            const FBox3f Inside = Changed.Overlap(GridBox());
            if (DeadCount + Known.Num() > OldCount / 2) return false;
            for (const auto& Pair : Known) Dead[Pair.Value] = 1;
            DeadCount += Known.Num();
            for (const int32 Index : Added)
            {
                Shape.Corners.Append(&New.Corners[Index * 3], 3);
                Shape.Normals.Add(New.Normals[Index]);
                Shape.Colors.Add(New.Colors[Index]);
                Shape.TwoSided.Add(New.TwoSided[Index]);
                Dead.Add(0);
                for (int32 Corner = 0; Corner < 3; ++Corner) LevelBox += New.Corners[Index * 3 + Corner];
            }
            PlantTree();
            Changed = Changed.ExpandBy(1.0f);
            const int32 OldProbes = Places.Num(), OldPatches = Patches.Num();
            if (Inside.IsValid) AddBricks(WantedBricks(OldCount, Changed));
            AddPatches(OldCount);
            TArray<int32> Which;
            for (int32 Index = OldCount; Index < Shape.Normals.Num(); ++Index) Which.Add(Index);
            const FTree Fresh(Shape.Corners, MoveTemp(Which));
            Look(&Fresh, Changed, OldProbes, Update, bCancel);
            if (bCancel) return true;

            // Lamps: patches seen for the first time, and those lit past the change.
            for (auto& Pair : LampStates) Light(Pair.Value, OldPatches, &Changed, Update, bCancel);
            return true;
        }

        void PlantTree()
        {
            TArray<int32> Which;
            for (int32 Index = 0; Index < Shape.Normals.Num(); ++Index) if (!Dead[Index]) Which.Add(Index);
            Tree = MakeUnique<FTree>(Shape.Corners, MoveTemp(Which));
        }

        // Bricks that are missing: along triangles from First on, and in the open near a box.
        TArray<uint8> WantedBricks(const int32 First, const FBox3f& Near) const
        {
            const float Size = Volume.Spacing * FVolume::BrickSize;
            TArray<uint8> Wanted;
            Wanted.Init(0, Volume.BrickSlots.Num());
            for (int32 Index = First; Index < Shape.Normals.Num(); ++Index)
            {
                VisitBricks(Shape.Corners[Index * 3], Shape.Corners[Index * 3 + 1], Shape.Corners[Index * 3 + 2],
                    Volume.Origin, Size, Volume.Bricks, [&Wanted](const int32 Brick) { Wanted[Brick] = 1; });
            }
            // In the open air of a room most of what a brick sees faces it.
            ParallelFor(Wanted.Num(), [&](const int32 Brick)
            {
                if (Volume.BrickSlots[Brick]) { Wanted[Brick] = 0; return; }
                if (Wanted[Brick]) return;
                const FVector3f Center = Volume.Origin + (FVector3f(Brick % Volume.Bricks.X,
                    Brick / Volume.Bricks.X % Volume.Bricks.Y, Brick / (Volume.Bricks.X * Volume.Bricks.Y)) + FVector3f(0.5f)) * Size;
                if (!Near.IsInsideOrOn(Center)) return;
                int32 Front = 0, Back = 0;
                for (int32 Ray = 0; Ray < RayCount; Ray += 8)
                {
                    FHit Hit;
                    if (!Tree->Trace(Center, Directions[Ray], UE_MAX_FLT, Hit, false)) continue;
                    const bool bFront = Shape.TwoSided[Hit.Triangle] || FVector3f::DotProduct(Directions[Ray], Shape.Normals[Hit.Triangle]) < 0.0f;
                    ++(bFront ? Front : Back);
                }
                if (Front >= 4 && Back * 4 <= Front) Wanted[Brick] = 1;
            }, Quietly);
            return Wanted;
        }

        void AddBricks(const TArray<uint8>& Wanted)
        {
            for (int32 Brick = 0; Brick < Wanted.Num(); ++Brick)
            {
                if (!Wanted[Brick]) continue;
                Volume.BrickSlots[Brick] = Volume.SlotCount++;
                const FIntVector Base = FIntVector(Brick % Volume.Bricks.X, Brick / Volume.Bricks.X % Volume.Bricks.Y,
                    Brick / (Volume.Bricks.X * Volume.Bricks.Y)) * FVolume::BrickSize;
                for (int32 Z = 0; Z <= FVolume::BrickSize; ++Z)
                for (int32 Y = 0; Y <= FVolume::BrickSize; ++Y)
                for (int32 X = 0; X <= FVolume::BrickSize; ++X)
                {
                    const FIntVector Point = Base + FIntVector(X, Y, Z);
                    int32& Probe = Volume.ProbeAt[(Point.Z * Volume.Points.Y + Point.Y) * Volume.Points.X + Point.X];
                    if (Probe != INDEX_NONE) continue;
                    Probe = Places.Add(Volume.Origin + FVector3f(Point.X, Point.Y, Point.Z) * Volume.Spacing);
                    Grid.Add(Point);
                    // The turn of the rays differs, or their pattern would show.
                    Turns.Add(static_cast<uint8>(FCrc::MemCrc32(&Point, sizeof(Point)) % TurnCount));
                }
            }
            Volume.Probes.SetNumZeroed(Places.Num());
            Volume.Valid.SetNumZeroed(Places.Num());
            const int32 Before = Sights.Num();
            Sights.SetNumUninitialized(Places.Num() * RayCount);
            for (int32 Index = Before; Index < Sights.Num(); ++Index) Sights[Index] = NotTraced;
        }

        // Light on the walls is kept for patches of about half a metre.
        void AddPatches(const int32 First)
        {
            int32 Count = PatchAt.Num();
            for (int32 Index = First; Index < Shape.Normals.Num(); ++Index)
            {
                const FVector3f* C = &Shape.Corners[Index * 3];
                const float Longest = FMath::Sqrt(FMath::Max3(FVector3f::DistSquared(C[0], C[1]), FVector3f::DistSquared(C[1], C[2]), FVector3f::DistSquared(C[2], C[0])));
                PatchSide.Add(FMath::Clamp(FMath::CeilToInt32(Longest / 50.0f), 1, 32));
                PatchStart.Add(Count);
                Count += PatchSide.Last() * PatchSide.Last();
            }
            const int32 Before = PatchAt.Num();
            PatchAt.SetNumUninitialized(Count);
            for (int32 Index = Before; Index < Count; ++Index) PatchAt[Index] = INDEX_NONE;
        }

        int32 See(const int32 Probe, const int32 Ray) const
        {
            const FVector3f& Direction = TurnedDirections[Turns[Probe] * RayCount + Ray];
            FHit Hit;
            if (!Tree->Trace(Places[Probe], Direction, UE_MAX_FLT, Hit, false)) return Nothing;
            if (FVector3f::DotProduct(Direction, Shape.Normals[Hit.Triangle]) >= 0.0f) return FirstBack - Hit.Triangle;
            const int32 Side = PatchSide[Hit.Triangle];
            const int32 A = FMath::Min(static_cast<int32>(Hit.U * Side), Side - 1);
            const int32 B = FMath::Min(static_cast<int32>(Hit.V * Side), Side - 1 - A);
            return PatchStart[Hit.Triangle] + B * Side + A;
        }

        // In strides, so that the first few rays already look all around.
        static int32 RayAt(const int32 Step) { return Step * 37 % RayCount; }

        // Traces what is missing. Stops early inside a wall.
        bool Judge(const int32 Probe, int32& Rays)
        {
            int32* const Sight = &Sights[Probe * RayCount];
            int32 Hits = 0, Back = 0;
            for (int32 Step = 0; Step < RayCount; ++Step)
            {
                int32& What = Sight[RayAt(Step)];
                if (What == NotTraced) { What = See(Probe, RayAt(Step)); ++Rays; }
                Hits += What != Nothing;
                Back += What <= FirstBack && !Shape.TwoSided[FirstBack - What];
                if (Step == 15 && Back >= 8) return false;
            }
            return Hits > 0 && Back * 4 <= Hits;
        }

        // What probes see. With a change, only what it can have altered.
        void Look(const FTree* Fresh, const FBox3f& Changed, const int32 OldProbes, FUpdate& Update, const std::atomic<bool>& bCancel)
        {
            TArray<uint8> Touched;
            Touched.Init(0, Places.Num());
            ParallelFor(Places.Num(), [&](const int32 Probe)
            {
                if (bCancel) return;
                int32 Rays = 0;
                if (Probe >= OldProbes) Touched[Probe] = 1;
                else
                {
                    for (int32 Ray = 0; Ray < RayCount; ++Ray)
                    {
                        int32& What = Sights[Probe * RayCount + Ray];
                        const FVector3f& Direction = TurnedDirections[Turns[Probe] * RayCount + Ray];
                        if (What == NotTraced || !Crosses(Changed, Places[Probe], Direction * 1.0e6f)) continue;
                        bool bStale = true;
                        if (Volume.Valid[Probe])
                        {
                            const int32 Triangle = What >= 0 ? Patches[PatchAt[What]].Triangle : What <= FirstBack ? FirstBack - What : INDEX_NONE;
                            FHit Hit;
                            bStale = (Triangle != INDEX_NONE && Dead[Triangle]) || Fresh->Trace(Places[Probe], Direction, UE_MAX_FLT, Hit, true);
                        }
                        if (!bStale) continue;
                        What = NotTraced;
                        Touched[Probe] = 1;
                    }
                }
                if (!Touched[Probe]) return;
                Volume.Valid[Probe] = Judge(Probe, Rays);
                Update.Rays += Rays;
            }, Quietly);
            if (bCancel) return;
            const int32 Before = Patches.Num();
            for (int32 Probe = 0; Probe < Places.Num(); ++Probe)
            {
                if (!Touched[Probe] || !Volume.Valid[Probe]) continue;
                for (int32 Ray = 0; Ray < RayCount; ++Ray)
                {
                    const int32 What = Sights[Probe * RayCount + Ray];
                    if (What < 0 || PatchAt[What] != INDEX_NONE) continue;
                    const int32 Triangle = Algo::UpperBound(PatchStart, What) - 1;
                    PatchAt[What] = Patches.Add({FVector3f::ZeroVector, FVector3f::ZeroVector, FVector3f::ZeroVector, Triangle, What - PatchStart[Triangle]});
                }
            }
            // Neighbours in a group lie close together, so that lamps can skip most groups.
            if (Before == 0)
            {
                Patches.Sort([](const FPatch& A, const FPatch& B) { return A.Triangle != B.Triangle ? A.Triangle < B.Triangle : A.Cell < B.Cell; });
                for (int32 Index = 0; Index < Patches.Num(); ++Index) PatchAt[PatchStart[Patches[Index].Triangle] + Patches[Index].Cell] = Index;
            }
            for (int32 Index = Before; Index < Patches.Num(); ++Index)
            {
                FVector3f Samples[4];
                Patches[Index].At = Spread(Patches[Index], Samples);
                if (GroupBoxes.Num() <= Index / GroupSize) GroupBoxes.Add(FBox3f(ForceInit));
                GroupBoxes[Index / GroupSize] += Patches[Index].At;
            }
        }

        // Four places on a patch, and their middle.
        FVector3f Spread(const FPatch& Patch, FVector3f (&Out)[4]) const
        {
            const int32 Side = PatchSide[Patch.Triangle];
            const int32 A = Patch.Cell % Side, B = Patch.Cell / Side;
            const FVector3f* C = &Shape.Corners[Patch.Triangle * 3];
            const FVector3f Side1 = (C[1] - C[0]) / Side, Side2 = (C[2] - C[0]) / Side;
            const FVector3f Corner = C[0] + Side1 * A + Side2 * B;
            FRandomStream Random(static_cast<int32>(PlaceHash(Corner)));
            FVector3f Middle = FVector3f::ZeroVector;
            for (int32 Sample = 0; Sample < 4; ++Sample)
            {
                float U = ((Sample & 1) + Random.GetFraction()) * 0.5f, V = ((Sample >> 1) + Random.GetFraction()) * 0.5f;
                if (A + B == Side - 1 && U + V > 1.0f) { U = 1.0f - U; V = 1.0f - V; }
                Out[Sample] = Corner + Side1 * U + Side2 * V;
                Middle += Out[Sample] * 0.25f;
            }
            return Middle;
        }

        // What patches get from a lamp: those from First on, and older ones
        // whose way to the lamp touches the change.
        void Light(FLampState& State, const int32 First, const FBox3f* Changed, FUpdate& Update, const std::atomic<bool>& bCancel)
        {
            const FLamp& Lamp = State.Lamp;
            const float Loose = Lamp.Length * 0.5f + Lamp.Radius;
            const float Limit = Lamp.Reach + Loose + 50.0f;
            const FBox3f Hidden = Changed ? Changed->ExpandBy(Loose + 50.0f) : FBox3f(ForceInit);
            const bool bPast = Changed && Hidden.ComputeSquaredDistanceToPoint(Lamp.At) < Limit * Limit;
            const auto Again = [&](const int32 Index)
            {
                return Index >= First || (bPast && Crosses(Hidden, Patches[Index].At, Lamp.At - Patches[Index].At));
            };
            if (First > 0 && bPast) State.Shares.RemoveAllSwap([&](const FShare& Share) { return Again(Share.Patch); });
            const int32 FirstGroup = bPast ? 0 : First / GroupSize;
            TArray<TArray<FShare>> Found;
            Found.SetNum(FMath::Max(GroupBoxes.Num() - FirstGroup, 0));
            ParallelFor(Found.Num(), [&](const int32 Slot)
            {
                const int32 Group = FirstGroup + Slot;
                if (bCancel || GroupBoxes[Group].ComputeSquaredDistanceToPoint(Lamp.At) > Limit * Limit) return;
                int32 Rays = 0;
                for (int32 Index = Group * GroupSize; Index < FMath::Min((Group + 1) * GroupSize, Patches.Num()); ++Index)
                {
                    const FPatch& Patch = Patches[Index];
                    if (FVector3f::DistSquared(Patch.At, Lamp.At) > Limit * Limit || Dead[Patch.Triangle] || !Again(Index)) continue;
                    FVector3f Samples[4];
                    Spread(Patch, Samples);
                    FRandomStream Random(static_cast<int32>(HashCombineFast(PlaceHash(Patch.At), GetTypeHash(Lamp.Id))));
                    float Sum = 0.0f;
                    for (const FVector3f& Sample : Samples) Sum += LampShare(*Tree, Lamp, Sample, Shape.Normals[Patch.Triangle], Random) * 0.25f;
                    Rays += 4;
                    if (Sum > 0.0f) Found[Slot].Add({Index, Sum});
                }
                Update.Rays += Rays;
            }, Quietly);
            for (const TArray<FShare>& Shares : Found) State.Shares.Append(Shares);
        }

        void ChangeLamps(const TArray<FLamp>& New, FUpdate& Update, const std::atomic<bool>& bCancel)
        {
            // A lamp that is out keeps its shares: it may come back.
            for (auto& Pair : LampStates) Pair.Value.Lamp.Color = FVector3f::ZeroVector;
            for (const FLamp& Lamp : New)
            {
                if (bCancel) return;
                FLampState* State = LampStates.Find(Lamp.Id);
                if (State && State->Lamp.ShinesAlike(Lamp)) { State->Lamp.Color = Lamp.Color; continue; }
                if (!State) State = &LampStates.Add(Lamp.Id);
                State->Lamp = Lamp;
                State->Shares.Reset();
                Light(*State, 0, nullptr, Update, bCancel);
            }
        }

        TSharedPtr<FVolume> Bounce(const std::atomic<bool>& bCancel)
        {
            for (FPatch& Patch : Patches) Patch.Direct = FVector3f::ZeroVector;
            for (const auto& Pair : LampStates)
            {
                if (Pair.Value.Lamp.Color.IsZero()) continue;
                for (const FShare& Share : Pair.Value.Shares) Patches[Share.Patch].Direct += Pair.Value.Lamp.Color * Share.Amount;
            }
            constexpr int32 Batch = 512;
            for (int32 Turn = 0; Turn < BounceCount; ++Turn)
            {
                ParallelFor(FMath::DivideAndRoundUp(Patches.Num(), Batch), [&](const int32 Part)
                {
                    for (int32 Index = Part * Batch; Index < FMath::Min((Part + 1) * Batch, Patches.Num()); ++Index)
                    {
                        FPatch& Patch = Patches[Index];
                        if (Dead[Patch.Triangle]) continue;
                        const FVector3f& Normal = Shape.Normals[Patch.Triangle];
                        FVector3f All = Patch.Direct;
                        if (Turn > 0) All += Volume.Irradiance(Patch.At + Normal * (Volume.Spacing * 0.25f), Normal);
                        Patch.Glow = Shape.Colors[Patch.Triangle] * All * (4.0f / RayCount); // 4 pi / rays, over pi.
                    }
                }, Quietly);
                ParallelFor(FMath::DivideAndRoundUp(Places.Num(), Batch), [&](const int32 Part)
                {
                    for (int32 Probe = Part * Batch; Probe < FMath::Min((Part + 1) * Batch, Places.Num()); ++Probe)
                    {
                        if (!Volume.Valid[Probe]) continue;
                        const FTurnedBasis* const Rays = &TurnedBasis[Turns[Probe] * RayCount];
                        FProbe Sum;
                        for (FVector3f& C : Sum.C) C = FVector3f::ZeroVector;
                        for (int32 Ray = 0; Ray < RayCount; ++Ray)
                        {
                            const int32 What = Sights[Probe * RayCount + Ray];
                            if (What < 0) continue;
                            const FVector3f& Glow = Patches[PatchAt[What]].Glow;
                            for (int32 Index = 0; Index < 9; ++Index) Sum.C[Index] += Glow * Rays[Ray].Y[Index];
                        }
                        Volume.Probes[Probe] = Sum;
                    }
                }, Quietly);
                if (bCancel) return nullptr;
            }
            return Fill();
        }

        // Points inside walls take the light of their neighbours, as pixels on
        // the wall blend with them.
        TSharedPtr<FVolume> Fill() const
        {
            const TSharedPtr<FVolume> Result = MakeShared<FVolume>(Volume);
            FVolume& Out = *Result;
            Out.TracedProbes = 0;
            for (const uint8 Valid : Out.Valid) Out.TracedProbes += Valid;
            TArray<uint8> Filled = Out.Valid;
            for (int32 Pass = 0; Pass < 3; ++Pass)
            {
                const TArray<uint8> Before = Filled;
                ParallelFor(TEXT("RedFactionBouncedLightFill"), Places.Num(), 512, [&](const int32 Probe)
                {
                    if (Before[Probe]) return;
                    FProbe Sum;
                    for (FVector3f& C : Sum.C) C = FVector3f::ZeroVector;
                    float Total = 0.0f;
                    for (int32 Z = -1; Z <= 1; ++Z)
                    for (int32 Y = -1; Y <= 1; ++Y)
                    for (int32 X = -1; X <= 1; ++X)
                    {
                        const FIntVector Point = Grid[Probe] + FIntVector(X, Y, Z);
                        if (Point.X < 0 || Point.Y < 0 || Point.Z < 0 || Point.X >= Out.Points.X || Point.Y >= Out.Points.Y || Point.Z >= Out.Points.Z) continue;
                        const int32 Other = Out.ProbeAt[(Point.Z * Out.Points.Y + Point.Y) * Out.Points.X + Point.X];
                        if (Other == INDEX_NONE || !Before[Other]) continue;
                        const float Weight = 1.0f / (X * X + Y * Y + Z * Z);
                        for (int32 Index = 0; Index < 9; ++Index) Sum.C[Index] += Out.Probes[Other].C[Index] * Weight;
                        Total += Weight;
                    }
                    if (Total <= 0.0f)
                    {
                        for (FVector3f& C : Out.Probes[Probe].C) C = FVector3f::ZeroVector;
                        return;
                    }
                    for (int32 Index = 0; Index < 9; ++Index) Out.Probes[Probe].C[Index] = Sum.C[Index] / Total;
                    Filled[Probe] = 1;
                }, Quietly);
            }
            return Result;
        }

        struct FTurnedBasis { float Y[9]; };

        FLevelShape Shape;          // Its lamps are in LampStates.
        TArray<uint8> Dead;         // By triangle: no longer part of the level.
        int32 DeadCount = 0;
        FBox3f LevelBox = FBox3f(ForceInit);
        TUniquePtr<FTree> Tree;
        TArray<FVector3f> Directions, TurnedDirections;
        TArray<FTurnedBasis> TurnedBasis;
        FVolume Volume;
        TArray<FVector3f> Places;   // By probe, as the next three.
        TArray<FIntVector> Grid;
        TArray<uint8> Turns;
        TArray<int32> Sights;       // RayCount for each.
        TArray<int32> PatchStart, PatchSide; // By triangle.
        TArray<int32> PatchAt;      // By number in PatchStart. Only patches in sight are kept.
        TArray<FPatch> Patches;
        TArray<FBox3f> GroupBoxes;
        TMap<int32, FLampState> LampStates;
    };

    TSharedPtr<FSolver> MakeSolver() { return MakeShared<FSolver>(); }

    TSharedPtr<FVolume> Solve(FSolver& Solver, FRequest&& Request, const std::atomic<bool>& bCancel)
    {
        return Solver.Solve(MoveTemp(Request), bCancel);
    }

    FDifference Differ(const FVolume& Update, const FVolume& Fresh)
    {
        FDifference Out;
        const bool bSameGrid = Update.Origin.Equals(Fresh.Origin, 0.01f) && Update.Spacing == Fresh.Spacing && Update.ProbeAt.Num() == Fresh.ProbeAt.Num();
        for (int32 Point = 0; Point < Fresh.ProbeAt.Num(); ++Point)
        {
            const int32 A = bSameGrid ? Update.ProbeAt[Point] : INDEX_NONE, B = Fresh.ProbeAt[Point];
            if (B == INDEX_NONE) continue;
            if (A == INDEX_NONE || Update.Valid[A] != Fresh.Valid[B]) { ++Out.Missing; continue; }
            Out.Most = FMath::Max(Out.Most, Fresh.Probes[B].C[0].GetMax());
            for (int32 Index = 0; Index < 9; ++Index) Out.Worst = FMath::Max(Out.Worst, (Update.Probes[A].C[Index] - Fresh.Probes[B].C[Index]).GetAbsMax());
        }
        return Out;
    }

    bool FLamp::ShinesAlike(const FLamp& Other) const
    {
        return At.Equals(Other.At, 0.1f) && Aim.Equals(Other.Aim, 1.e-3f) && Along.Equals(Other.Along, 1.e-3f) &&
            FMath::Abs(Reach - Other.Reach) < 1.0f && FMath::Abs(Radius - Other.Radius) < 0.1f && FMath::Abs(Length - Other.Length) < 0.1f &&
            FMath::Abs(CosInner - Other.CosInner) < 1.e-3f && FMath::Abs(CosOuter - Other.CosOuter) < 1.e-3f && Exponent == Other.Exponent;
    }

    TUniquePtr<FPrecomputedVolumetricLightmapData> FVolume::Encode() const
    {
        constexpr int32 Padded = BrickSize + 1;
        constexpr int32 MostAlong = 256;
        TUniquePtr<FPrecomputedVolumetricLightmapData> Out = MakeUnique<FPrecomputedVolumetricLightmapData>();
        const FVector Low(Origin);
        Out->InitializeOnImport(FBox(Low, Low + FVector(Bricks.X, Bricks.Y, Bricks.Z) * (Spacing * BrickSize)), BrickSize);

        FIntVector Layout;
        Layout.X = FMath::Min(SlotCount, MostAlong);
        Layout.Y = FMath::DivideAndRoundUp(SlotCount, Layout.X);
        Layout.Z = 1;
        Out->BrickDataDimensions = Layout * Padded;
        Out->IndirectionTextureDimensions = Bricks;
        Out->IndirectionTexture.Format = PF_R8G8B8A8_UINT;
        Out->IndirectionTexture.Resize(BrickSlots.Num() * 4);
        for (int32 Brick = 0; Brick < BrickSlots.Num(); ++Brick)
        {
            uint8* Texel = &Out->IndirectionTexture.Data[Brick * 4];
            Texel[0] = static_cast<uint8>(BrickSlots[Brick] % Layout.X);
            Texel[1] = static_cast<uint8>(BrickSlots[Brick] / Layout.X);
            Texel[2] = 0;
            Texel[3] = 1;
        }

        FVolumetricLightmapBrickData& Data = Out->BrickData;
        const int32 TexelCount = Out->BrickDataDimensions.X * Out->BrickDataDimensions.Y * Out->BrickDataDimensions.Z;
        Data.AmbientVector.Format = PF_FloatR11G11B10;
        Data.AmbientVector.Resize(TexelCount * sizeof(FFloat3Packed));
        for (FVolumetricLightmapDataLayer& Layer : Data.SHCoefficients)
        {
            Layer.Format = PF_R8G8B8A8;
            Layer.Resize(TexelCount * 4);
            FMemory::Memset(Layer.Data.GetData(), 128, TexelCount * 4);
        }
        Data.SkyBentNormal.Format = PF_R8G8B8A8;
        Data.DirectionalLightShadowing.Format = PF_G8;
        Data.DirectionalLightShadowing.Resize(TexelCount);
        FMemory::Memset(Data.DirectionalLightShadowing.Data.GetData(), 255, TexelCount);

        for (int32 Brick = 0; Brick < BrickSlots.Num(); ++Brick)
        {
            const int32 Slot = BrickSlots[Brick];
            if (Slot == 0) continue;
            const FIntVector Base = FIntVector(Brick % Bricks.X, Brick / Bricks.X % Bricks.Y, Brick / (Bricks.X * Bricks.Y)) * BrickSize;
            const FIntVector First(Slot % Layout.X * Padded, Slot / Layout.X * Padded, 0);
            for (int32 Z = 0; Z < Padded; ++Z)
            for (int32 Y = 0; Y < Padded; ++Y)
            for (int32 X = 0; X < Padded; ++X)
            {
                const FProbe& Probe = Probes[ProbeAt[((Base.Z + Z) * Points.Y + Base.Y + Y) * Points.X + Base.X + X]];
                const int32 Texel = ((First.Z + Z) * Out->BrickDataDimensions.Y + First.Y + Y) * Out->BrickDataDimensions.X + First.X + X;
                reinterpret_cast<FFloat3Packed*>(Data.AmbientVector.Data.GetData())[Texel] =
                    FFloat3Packed(FLinearColor(Probe.C[0].X, Probe.C[0].Y, Probe.C[0].Z));
                for (int32 Index = 1; Index < 9; ++Index)
                {
                    for (int32 Channel = 0; Channel < 3; ++Channel)
                    {
                        const float Ambient = Probe.C[0][Channel];
                        const float Share = Ambient > 1.e-6f ? Probe.C[Index][Channel] / (Ambient * Denormalize[Index]) : 0.0f;
                        Data.SHCoefficients[Channel * 2 + (Index - 1) / 4].Data[Texel * 4 + (Index - 1) % 4] =
                            static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32((Share * 0.5f + 0.5f) * 255.0f), 0, 255));
                    }
                }
            }
        }
        Out->FinalizeImport();
        return Out;
    }
}

namespace
{
    // Surfaces pick the shader that reads the volume when they are recorded.
    // Unreal does so in the next frame, once their materials are up to date;
    // UpdateStaticDrawLists does it at once and crashes while a level loads.
    void RecordSurfacesAgain(const UWorld& World)
    {
        TArray<FPrimitiveSceneProxy*> Proxies;
        for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
        {
            if (It->GetWorld() == &World && It->SceneProxy) Proxies.Add(It->SceneProxy);
        }
        UE::RenderCommandPipe::FSyncScope SyncScope;
        ENQUEUE_RENDER_COMMAND(RedFactionBouncedLightRecord)([Scene = World.Scene, Proxies = MoveTemp(Proxies)](FRHICommandListImmediate&)
        {
            for (FPrimitiveSceneProxy* const Proxy : Proxies) Scene->UpdateCachedRenderStates(Proxy);
        });
    }
}

FRedFactionBouncedLight::FRedFactionBouncedLight(RedFactionBouncedLight::FRequest&& Request, const uint32 InKey)
    : Key(InKey)
    , Solver(RedFactionBouncedLight::MakeSolver())
{
    Update(MoveTemp(Request));
}

FRedFactionBouncedLight::~FRedFactionBouncedLight()
{
    if (Job) Job->bCancel = true;
    Hide();
}

void FRedFactionBouncedLight::Update(RedFactionBouncedLight::FRequest&& Request)
{
    check(!Job);
    Job = MakeShared<FJob>();
    SentLamps = Request.Scene.Lamps;
    Job->Request = MoveTemp(Request);
    Task = UE::Tasks::Launch(TEXT("RedFactionBouncedLight"), [Work = Job, Solver = Solver]
    {
        Work->Result = RedFactionBouncedLight::Solve(*Solver, MoveTemp(Work->Request), Work->bCancel);
        if (Work->Result && !Work->bCancel) Work->Encoded = Work->Result->Encode();
    }, UE::Tasks::ETaskPriority::BackgroundHigh);
}

bool FRedFactionBouncedLight::ShowWhenReady(UWorld& World)
{
    if (!Job || !Task.IsCompleted()) return false;
    bDone = true;
    const TUniquePtr<FJob> Finished = MakeUnique<FJob>();
    Finished->Result = MoveTemp(Job->Result);
    Finished->Encoded = MoveTemp(Job->Encoded);
    Job.Reset();
    if (!Finished->Encoded || !World.Scene) return false;
    Volume = Finished->Result;
    UE_LOG(LogRedFactionBouncedLight, Display, TEXT("Bounced light%s: %.3f s, %d probes %.0f cm apart, %d bricks, %lld rays."),
        Volume->bFresh ? TEXT("") : TEXT(" update"), Volume->Seconds, Volume->TracedProbes, Volume->Spacing, Volume->SlotCount - 1, Volume->TracedRays);
    if (!Registry) Registry = TStrongObjectPtr<UMapBuildDataRegistry>(NewObject<UMapBuildDataRegistry>());
    FPrecomputedVolumetricLightmap* const OldShown = Shown;
    FPrecomputedVolumetricLightmapData* const OldData = Data;
    Data = Finished->Encoded.Release();
    Shown = new FPrecomputedVolumetricLightmap();
    Shown->AddToScene(World.Scene, Registry.Get(), Data, true);
    ShownIn = &World;
    if (OldShown)
    {
        // The new one is in place before the old one goes, so no frame is without.
        OldShown->RemoveFromScene(World.Scene);
        Release(OldShown, OldData);
        return false;
    }
    RecordSurfacesAgain(World);
    return true;
}

void FRedFactionBouncedLight::Release(FPrecomputedVolumetricLightmap* Old, FPrecomputedVolumetricLightmapData* OldData)
{
    ENQUEUE_RENDER_COMMAND(RedFactionBouncedLightRelease)([Old, OldData](FRHICommandListImmediate&)
    {
        delete Old;
        if (OldData)
        {
            if (OldData->IsInitialized()) OldData->ReleaseResource();
            delete OldData;
        }
    });
}

void FRedFactionBouncedLight::Hide()
{
    if (!Shown) return;
    UWorld* World = ShownIn.Get();
    FSceneInterface* Scene = World ? World->Scene : nullptr;
    Shown->RemoveFromScene(Scene);
    if (Scene) RecordSurfacesAgain(*World);
    Release(Shown, Data);
    Shown = nullptr;
    Data = nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS

static TSharedPtr<RedFactionBouncedLight::FVolume> Compute(const RedFactionBouncedLight::FLevelShape& Scene, const std::atomic<bool>& bCancel)
{
    return RedFactionBouncedLight::Solve(*RedFactionBouncedLight::MakeSolver(), {Scene}, bCancel);
}

// A box seen from inside.
static void AddRoom(RedFactionBouncedLight::FLevelShape& Scene, const FVector3f& Low, const FVector3f& High, const float Color)
{
    const FVector3f Center = (Low + High) * 0.5f;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const auto Corner = [&](const bool bA, const bool bB)
        {
            FVector3f P;
            P[Axis] = Side ? High[Axis] : Low[Axis];
            P[(Axis + 1) % 3] = bA ? High[(Axis + 1) % 3] : Low[(Axis + 1) % 3];
            P[(Axis + 2) % 3] = bB ? High[(Axis + 2) % 3] : Low[(Axis + 2) % 3];
            return P;
        };
        Scene.Corners.Append({Corner(0, 0), Corner(1, 0), Corner(1, 1), Corner(0, 0), Corner(1, 1), Corner(0, 1)});
        FVector3f Normal = FVector3f::ZeroVector;
        Normal[Axis] = Side ? -1.0f : 1.0f;
        for (int32 Half = 0; Half < 2; ++Half)
        {
            Scene.Normals.Add(Normal);
            Scene.Colors.Add(FVector3f(Color));
            Scene.TwoSided.Add(0);
        }
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionBouncedLightTest,
    "UnrealRed.Lighting.Bounced",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionBouncedLightTest::RunTest(const FString& Parameters)
{
    using namespace RedFactionBouncedLight;
    const std::atomic<bool> bNever{false};
    const FVector3f Low(-400.0f, -300.0f, -200.0f), High(400.0f, 300.0f, 200.0f);
    FLevelShape Scene;
    AddRoom(Scene, Low, High, 0.5f);
    // Behind a metre of rock.
    AddRoom(Scene, FVector3f(500.0f, -300.0f, -200.0f), FVector3f(900.0f, 300.0f, 200.0f), 0.5f);
    FLamp Lamp;
    Lamp.Color = FVector3f(100.0f);
    Lamp.Reach = 1.0e6f;
    Scene.Lamps.Add(Lamp);
    const TSharedPtr<FVolume> Volume = Compute(Scene, bNever);
    if (!TestTrue(TEXT("A lit room yields a volume"), Volume.IsValid())) return false;

    // All light ends up in the walls, so the room's mean is known exactly:
    // flux * color / (area * (1 - color)).
    const TUniquePtr<FPrecomputedVolumetricLightmapData> Data = Volume->Encode();
    double Mean = 0.0, Shown = 0.0;
    int32 Count = 0;
    const auto ReadAsShader = [&Data](const FVector3f& At, const FVector3f& Normal)
    {
        const FVector Place = ComputeIndirectionCoordinate(FVector(At), Data->GetBounds(), Data->IndirectionTextureDimensions);
        FIntVector Offset;
        int32 Size = 0;
        SampleIndirectionTexture(Place, Data->IndirectionTextureDimensions, Data->IndirectionTexture.Data.GetData(), Offset, Size);
        const FVector Texel = ComputeBrickTextureCoordinate(Place, Offset, Size, Data->BrickSize);
        const FLinearColor Ambient = FilteredVolumeLookup<FFloat3Packed>(Texel, Data->BrickDataDimensions,
            reinterpret_cast<const FFloat3Packed*>(Data->BrickData.AmbientVector.Data.GetData()));
        FProbe Probe;
        for (FVector3f& C : Probe.C) C = FVector3f(Ambient.R, Ambient.G, Ambient.B);
        for (int32 Layer = 0; Layer < 6; ++Layer)
        {
            // FColor keeps blue first, the texture red.
            const FLinearColor Shares = FilteredVolumeLookup<FColor>(Texel, Data->BrickDataDimensions,
                reinterpret_cast<const FColor*>(Data->BrickData.SHCoefficients[Layer].Data.GetData()));
            const float Values[4] = {Shares.B, Shares.G, Shares.R, Shares.A};
            for (int32 Part = 0; Part < 4; ++Part)
            {
                const int32 Index = 1 + Layer % 2 * 4 + Part;
                Probe.C[Index][Layer / 2] *= (Values[Part] * 2.0f - 1.0f) * Denormalize[Index];
            }
        }
        return Receive(Probe, Normal);
    };
    FRandomStream Random(5);
    const FVector3f Size = High - Low;
    const float Areas[3] = {Size.Y * Size.Z, Size.Z * Size.X, Size.X * Size.Y};
    const float Total = 2.0f * (Areas[0] + Areas[1] + Areas[2]);
    for (int32 Sample = 0; Sample < 20000; ++Sample)
    {
        const float Pick = Random.GetFraction() * Total * 0.5f;
        const int32 Axis = Pick < Areas[0] ? 0 : Pick < Areas[0] + Areas[1] ? 1 : 2;
        FVector3f At(Random.FRandRange(Low.X, High.X), Random.FRandRange(Low.Y, High.Y), Random.FRandRange(Low.Z, High.Z));
        FVector3f Normal = FVector3f::ZeroVector;
        const bool bHigh = Random.GetFraction() < 0.5f;
        At[Axis] = bHigh ? High[Axis] : Low[Axis];
        Normal[Axis] = bHigh ? -1.0f : 1.0f;
        Mean += Volume->Irradiance(At, Normal).X;
        Shown += ReadAsShader(At, Normal).X;
        ++Count;
    }
    const double Exact = 4.0 * UE_PI * 100.0 * 0.5 / (Total * 1.e-4 * 0.5);
    AddInfo(FString::Printf(TEXT("Bounced light on the walls: %.2f lux worked out, %.2f lux shown, %.2f lux exact; %.3f s"),
        Mean / Count, Shown / Count, Exact, Volume->Seconds));
    TestTrue(TEXT("The room keeps its energy"), FMath::Abs(Mean / Count / Exact - 1.0) < 0.1);
    TestTrue(TEXT("The volume shows what was worked out"), FMath::Abs(Shown / Mean - 1.0) < 0.05);
    const float Dark = Volume->Irradiance(FVector3f(700.0f, 0.0f, 0.0f), FVector3f::UpVector).X;
    TestTrue(TEXT("Nothing gets through rock"), Dark < 0.001f * Exact);
    TestTrue(TEXT("The dark room is part of the volume"), ReadAsShader(FVector3f(700.0f, 0.0f, 0.0f), FVector3f::UpVector).X < 0.001f * Exact);

    // A red floor tints what lies above it.
    FLevelShape Red;
    AddRoom(Red, Low, High, 0.5f);
    Red.Colors[8] = Red.Colors[9] = FVector3f(0.8f, 0.05f, 0.05f);
    Red.Lamps.Add(Lamp);
    const TSharedPtr<FVolume> Tinted = Compute(Red, bNever);
    const FVector3f Down = Tinted->Irradiance(FVector3f(0.0f, 0.0f, 100.0f), FVector3f(0.0f, 0.0f, -1.0f));
    TestTrue(TEXT("A red floor throws red light up"), Down.X > 1.5f * Down.Y);

    // Updates end up where a fresh start does.
    const auto Compare = [this](const TCHAR* What, const TSharedPtr<FVolume>& Update, const TSharedPtr<FVolume>& Fresh, const bool bLess = true)
    {
        if (!TestTrue(What, Update && Fresh && Fresh->bFresh)) return;
        const FDifference Off = Differ(*Update, *Fresh);
        AddInfo(FString::Printf(TEXT("%s: %.3f s and %lld rays, fresh %.3f s and %lld rays, worst error %.5f of %.3f, %d probes differ (lux n/a)"),
            What, Update->Seconds, Update->TracedRays, Fresh->Seconds, Fresh->TracedRays, Off.Worst, Off.Most, Off.Missing));
        TestTrue(FString::Printf(TEXT("%s: as a fresh start"), What), Off.Missing == 0 && Off.Worst < 0.001 * Off.Most);
        if (bLess) TestTrue(FString::Printf(TEXT("%s: with less work"), What), !Update->bFresh && Update->TracedRays < Fresh->TracedRays);
    };
    const TSharedPtr<FSolver> Solver = MakeSolver();
    TestTrue(TEXT("First solve"), Solve(*Solver, {Scene}, bNever).IsValid());
    FRequest LampsOnly;
    LampsOnly.Scene.Lamps = {Lamp};
    LampsOnly.Scene.Lamps[0].Color = FVector3f(30.0f, 60.0f, 10.0f);
    Scene.Lamps = LampsOnly.Scene.Lamps;
    const TSharedPtr<FVolume> Dimmed = Solve(*Solver, MoveTemp(LampsOnly), bNever);
    Compare(TEXT("A lamp changes"), Dimmed, Compute(Scene, bNever));
    TestEqual(TEXT("A lamp of another strength needs no rays"), Dimmed->TracedRays, int64(0));
    FLamp Second = Lamp;
    Second.Id = 1;
    Second.At = FVector3f(700.0f, 100.0f, 50.0f);
    Second.Reach = 1000.0f;
    Second.Radius = 10.0f;
    Scene.Lamps.Add(Second);
    LampsOnly.Scene = FLevelShape();
    LampsOnly.Scene.Lamps = Scene.Lamps;
    Compare(TEXT("A lamp is switched on"), Solve(*Solver, MoveTemp(LampsOnly), bNever), Compute(Scene, bNever));
    // A square tunnel through the rock joins the rooms.
    FLevelShape Broken;
    Broken.Lamps = Scene.Lamps;
    const auto AddQuad = [&Broken](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D, const FVector3f& Normal)
    {
        Broken.Corners.Append({A, B, C, A, C, D});
        for (int32 Half = 0; Half < 2; ++Half) { Broken.Normals.Add(Normal); Broken.Colors.Add(FVector3f(0.5f)); Broken.TwoSided.Add(0); }
    };
    for (int32 Index = 0; Index < Scene.Normals.Num(); ++Index)
    {
        const FVector3f Middle = (Scene.Corners[Index * 3] + Scene.Corners[Index * 3 + 1] + Scene.Corners[Index * 3 + 2]) / 3.0f;
        if (FMath::IsNearlyEqual(Middle.X, 400.0f) || FMath::IsNearlyEqual(Middle.X, 500.0f)) continue;
        Broken.Corners.Append(&Scene.Corners[Index * 3], 3);
        Broken.Normals.Add(Scene.Normals[Index]);
        Broken.Colors.Add(Scene.Colors[Index]);
        Broken.TwoSided.Add(0);
    }
    for (const float X : {400.0f, 500.0f})
    {
        const FVector3f Normal(X < 450.0f ? -1.0f : 1.0f, 0.0f, 0.0f);
        const auto At = [X](const float Y, const float Z) { return FVector3f(X, Y, Z); };
        AddQuad(At(-300, -200), At(300, -200), At(300, -100), At(-300, -100), Normal);
        AddQuad(At(-300, 100), At(300, 100), At(300, 200), At(-300, 200), Normal);
        AddQuad(At(-300, -100), At(-100, -100), At(-100, 100), At(-300, 100), Normal);
        AddQuad(At(100, -100), At(300, -100), At(300, 100), At(100, 100), Normal);
    }
    for (const float Side : {-100.0f, 100.0f})
    {
        AddQuad(FVector3f(400, Side, -100), FVector3f(500, Side, -100), FVector3f(500, Side, 100), FVector3f(400, Side, 100), FVector3f(0, Side < 0 ? 1 : -1, 0));
        AddQuad(FVector3f(400, -100, Side), FVector3f(500, -100, Side), FVector3f(500, 100, Side), FVector3f(400, 100, Side), FVector3f(0, 0, Side < 0 ? 1 : -1));
    }
    Compare(TEXT("A wall breaks"), Solve(*Solver, {Broken}, bNever), Compute(Broken, bNever));
    Broken.Lamps.RemoveAt(1);
    Compare(TEXT("A lamp breaks with nothing else"), Solve(*Solver, {Broken}, bNever), Compute(Broken, bNever));
    Scene.Lamps = Broken.Lamps;
    Compare(TEXT("The wall is whole again"), Solve(*Solver, {Scene}, bNever), Compute(Scene, bNever), false); // Most of this small level: starts over.
    LampsOnly.Scene = FLevelShape();
    const TSharedPtr<FVolume> Night = Solve(*Solver, MoveTemp(LampsOnly), bNever);
    TestTrue(TEXT("No lamps, no light"), Night && Night->Irradiance(FVector3f::ZeroVector, FVector3f::UpVector).IsZero());

    const std::atomic<bool> bStop{true};
    TestFalse(TEXT("A cancelled job yields nothing"), Compute(Scene, bStop).IsValid());
    TestFalse(TEXT("A level without lamps yields nothing"), Compute(FLevelShape(), bNever).IsValid());
    return true;
}

#if WITH_EDITOR

// What reaches the screen, in Unreal's own light units.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionBouncedLightPixelsTest,
    "UnrealRed.Lighting.BouncedPixels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FRedFactionBouncedLightPixelsTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
    Context.SetCurrentWorld(World);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    {
        RedFactionBouncedLight::FLevelShape Scene;
        AddRoom(Scene, FVector3f(-400.0f, -300.0f, -200.0f), FVector3f(400.0f, 300.0f, 200.0f), 0.5f);
        RedFactionBouncedLight::FLamp Lamp;
        Lamp.Color = FVector3f(100.0f);
        Lamp.Reach = 16000.0f;
        Scene.Lamps.Add(Lamp);

        AActor* Room = World->SpawnActor<AActor>();
        auto* Mesh = NewObject<URedFactionLevelMeshComponent>(Room);
        Mesh->SetMobility(EComponentMobility::Movable);
        Room->SetRootComponent(Mesh);
        Mesh->RegisterComponent();
        TArray<FVector> Positions, Normals;
        TArray<int32> Indices;
        for (int32 Index = 0; Index < Scene.Normals.Num(); ++Index)
        {
            const FVector3f* C = &Scene.Corners[Index * 3];
            const bool bFlip = FVector3f::DotProduct(FVector3f::CrossProduct(C[1] - C[0], C[2] - C[0]), Scene.Normals[Index]) > 0.0f;
            for (const int32 Corner : {0, bFlip ? 2 : 1, bFlip ? 1 : 2})
            {
                Indices.Add(Positions.Add(FVector(C[Corner])));
                Normals.Add(FVector(Scene.Normals[Index]));
            }
        }
        Mesh->CreateMeshSection(0, Positions, Indices, Normals, {}, {}, TArray<FProcMeshTangent>(), false);
        Mesh->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")));

        APointLight* LightActor = World->SpawnActor<APointLight>();
        UPointLightComponent* Light = LightActor->PointLightComponent;
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetIntensityUnits(ELightUnits::Candelas);
        Light->SetIntensity(100.0f);
        Light->SetAttenuationRadius(16000.0f);
        Light->SetSourceRadius(0.0f);
        Light->SetCastShadows(false);

        const FVector3f At(-200.0f, 0.0f, -200.0f);
        ASceneCapture2D* CaptureActor = World->SpawnActor<ASceneCapture2D>();
        CaptureActor->SetActorLocationAndRotation(FVector(-200.0, 0.0, 100.0), FRotator(-90.0, 0.0, 0.0));
        USceneCaptureComponent2D* Capture = CaptureActor->GetCaptureComponent2D();
        Capture->bCaptureEveryFrame = Capture->bCaptureOnMovement = false;
        Capture->FOVAngle = 10.0f;
        Capture->CaptureSource = SCS_SceneColorHDR;
        Capture->ShowFlags.SetGlobalIllumination(true);
        Capture->ShowFlags.SetAmbientOcclusion(false);
        Capture->ShowFlags.SetSpecular(false);
        Capture->ShowFlags.SetFog(false);
        Capture->PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
        Capture->PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
        auto* Target = NewObject<UTextureRenderTarget2D>();
        Target->InitCustomFormat(64, 64, PF_FloatRGBA, true);
        Target->UpdateResourceImmediate(true);
        Capture->TextureTarget = Target;
        const auto Look = [&]
        {
            double Sum = 0.0;
            for (int32 Try = 0; Try < 2; ++Try)
            {
                World->SendAllEndOfFrameUpdates();
                Capture->CaptureScene();
                FlushRenderingCommands();
                if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
            }
            TArray<FLinearColor> Pixels;
            Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
            for (const FLinearColor& Pixel : Pixels) Sum += Pixel.G / Pixels.Num();
            return Sum;
        };
        const double Direct = Look();
        Light->SetVisibility(false);
        const double Dark = Look();
        const TArray<RedFactionBouncedLight::FLamp> Lamps = Scene.Lamps;
        FRedFactionBouncedLight Bounced({MoveTemp(Scene)}, 1);
        const double Until = FPlatformTime::Seconds() + 20.0;
        bool bShown = false;
        while (!bShown && FPlatformTime::Seconds() < Until)
        {
            bShown = Bounced.ShowWhenReady(*World);
            FPlatformProcess::Sleep(0.01f);
        }
        if (TestTrue(TEXT("The volume arrives"), bShown))
        {
            const double Bounce = Look();
            const double DirectLux = 100.0 * 2.0 / FMath::Pow(8.0, 1.5);
            const double BounceLux = Bounced.GetVolume()->Irradiance(At, FVector3f::UpVector).X;
            const double Seen = (Bounce - Dark) / FMath::Max(Direct - Dark, 1.e-6) * DirectLux;
            AddInfo(FString::Printf(TEXT("On screen: lamp %.4f, dark %.4f, bounce %.4f, so %.2f lux of bounced light; %.2f lux worked out"),
                Direct, Dark, Bounce, Seen, BounceLux));
            TestTrue(TEXT("The screen shows the light worked out"), FMath::Abs(Seen / BounceLux - 1.0) < 0.05);

            // Over and over, as a flickering lamp would.
            for (const float Strength : {0.5f, 0.0f, 2.0f, 0.25f, 1.0f})
            {
                RedFactionBouncedLight::FRequest Request;
                if (Strength > 0.0f) Request.Scene.Lamps = Lamps;
                for (RedFactionBouncedLight::FLamp& Changed : Request.Scene.Lamps) Changed.Color *= Strength;
                Bounced.Update(MoveTemp(Request));
                while (Bounced.IsBusy() && FPlatformTime::Seconds() < Until)
                {
                    TestFalse(TEXT("An update does not come into view anew"), Bounced.ShowWhenReady(*World));
                    FPlatformProcess::Sleep(0.001f);
                }
                const double Now = Look() - Dark;
                TestTrue(FString::Printf(TEXT("The screen follows a lamp at %.2f: %.3f of %.3f"), Strength, Now, (Bounce - Dark) * Strength),
                    FMath::Abs(Now - (Bounce - Dark) * Strength) < 0.02 * (Bounce - Dark));
            }
        }
    }
    World->EndPlay(EEndPlayReason::Quit);
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    return true;
}

#endif
#endif
