#include "RedFactionGlassPhysics.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCasingLitter.h"
#include "RedFactionGlassShardActor.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"

namespace RedFactionGlassPhysicsPrivate
{
    constexpr double EdgeTolerance = 0.06;
    constexpr double SmallestPiece = 0.6;     // cm2; anything smaller is dust.
    constexpr double SmallestBody = 14.0;     // cm2; smaller pieces fall as crumbs.
    constexpr double ShatterArea = 90.0;
    constexpr double PileSize = 800.0;
    constexpr double LongestFallSeconds = 7.0;

    double Cross(const FVector2D& A, const FVector2D& B) { return A.X * B.Y - A.Y * B.X; }

    double AreaOf(const TArray<FVector2D>& P)
    {
        double Sum = 0.0;
        for (int32 I = 0; I < P.Num(); ++I) Sum += Cross(P[I], P[(I + 1) % P.Num()]);
        return Sum * 0.5;
    }

    FVector2D CenterOf(const TArray<FVector2D>& P)
    {
        double Sum = 0.0;
        FVector2D Center = FVector2D::ZeroVector;
        for (int32 I = 1; I + 1 < P.Num(); ++I)
        {
            const double Area = Cross(P[I] - P[0], P[I + 1] - P[0]);
            Sum += Area;
            Center += (P[0] + P[I] + P[I + 1]) * (Area / 3.0);
        }
        return Sum > UE_DOUBLE_SMALL_NUMBER ? Center / Sum : P[0];
    }

    bool Contains(const TArray<FVector2D>& Convex, const FVector2D& P, const double Margin = 0.0)
    {
        for (int32 I = 0; I < Convex.Num(); ++I)
        {
            const FVector2D Edge = Convex[(I + 1) % Convex.Num()] - Convex[I];
            if (Cross(Edge.GetSafeNormal(), P - Convex[I]) < -Margin) return false;
        }
        return Convex.Num() >= 3;
    }

    void Tidy(TArray<FVector2D>& P)
    {
        for (int32 I = P.Num() - 1; I >= 0 && P.Num() > 0; --I)
            if (P.Num() > 1 && P[I].Equals(P[(I + 1) % P.Num()], 0.02)) P.RemoveAt(I);
        for (int32 I = P.Num() - 1; I >= 0 && P.Num() >= 3; --I)
        {
            const FVector2D& Before = P[(I + P.Num() - 1) % P.Num()];
            const FVector2D& After = P[(I + 1) % P.Num()];
            if (FMath::Abs(Cross((P[I] - Before).GetSafeNormal(), (After - P[I]).GetSafeNormal())) < 1.0e-5) P.RemoveAt(I);
        }
    }

    TArray<FVector2D> Clip(TArray<FVector2D> Subject, const TArray<FVector2D>& Convex)
    {
        for (int32 I = 0; I < Convex.Num() && Subject.Num() >= 3; ++I)
        {
            const FVector2D& A = Convex[I];
            const FVector2D Edge = Convex[(I + 1) % Convex.Num()] - A;
            TArray<FVector2D> Result;
            for (int32 J = 0; J < Subject.Num(); ++J)
            {
                const FVector2D& P = Subject[J];
                const FVector2D& Q = Subject[(J + 1) % Subject.Num()];
                const double SideP = Cross(Edge, P - A), SideQ = Cross(Edge, Q - A);
                if (SideP >= 0.0) Result.Add(P);
                if ((SideP > 0.0 && SideQ < 0.0) || (SideP < 0.0 && SideQ > 0.0))
                    Result.Add(FMath::Lerp(P, Q, SideP / (SideP - SideQ)));
            }
            Subject = MoveTemp(Result);
        }
        return Subject;
    }

    TArray<FVector2D> Hull(TArray<FVector2D> P)
    {
        P.Sort([](const FVector2D& A, const FVector2D& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
        TArray<FVector2D> Result;
        for (int32 Pass = 0; Pass < 2; ++Pass)
        {
            const int32 Start = Result.Num();
            for (int32 I = 0; I < P.Num(); ++I)
            {
                const FVector2D& Point = P[Pass == 0 ? I : P.Num() - 1 - I];
                while (Result.Num() >= Start + 2 && Cross(Result.Last() - Result.Last(1), Point - Result.Last()) <= 0.0) Result.Pop();
                Result.Add(Point);
            }
            Result.Pop();
        }
        return Result;
    }

    // Length of the part that two edges of neighbouring pieces share.
    double SharedLength(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D)
    {
        const double Length = FVector2D::Distance(A, B);
        if (Length < UE_DOUBLE_KINDA_SMALL_NUMBER) return 0.0;
        const FVector2D Along = (B - A) / Length;
        if (FMath::Abs(Cross(Along, C - A)) > EdgeTolerance || FMath::Abs(Cross(Along, D - A)) > EdgeTolerance) return 0.0;
        const double From = FVector2D::DotProduct(C - A, Along), To = FVector2D::DotProduct(D - A, Along);
        return FMath::Max(0.0, FMath::Min(Length, FMath::Max(From, To)) - FMath::Max(0.0, FMath::Min(From, To)));
    }

    bool IsConvex(const TArray<FVector2D>& P)
    {
        for (int32 I = 0; I < P.Num(); ++I)
            if (Cross(P[(I + 1) % P.Num()] - P[I], P[(I + 2) % P.Num()] - P[(I + 1) % P.Num()]) < -1.0e-6) return false;
        return true;
    }
}

using namespace RedFactionGlassPhysicsPrivate;

bool FRedFactionGlassShape::Build(const TArray<FRedFactionGlassTriangle>& Triangles)
{
    *this = FRedFactionGlassShape();
    int32 Largest = INDEX_NONE;
    double LargestArea = 1.0;
    for (int32 I = 0; I < Triangles.Num(); ++I)
    {
        const FVector* P = Triangles[I].WorldPositions;
        if (P[0].ContainsNaN() || P[1].ContainsNaN() || P[2].ContainsNaN()) return false;
        const double TriangleArea = FVector::CrossProduct(P[1] - P[0], P[2] - P[0]).Size() * 0.5;
        if (TriangleArea > LargestArea) { LargestArea = TriangleArea; Largest = I; }
    }
    if (Largest == INDEX_NONE) return false;
    const FRedFactionGlassTriangle& Main = Triangles[Largest];
    Normal = FVector::CrossProduct(Main.WorldPositions[1] - Main.WorldPositions[0], Main.WorldPositions[2] - Main.WorldPositions[0]).GetSafeNormal();
    Origin = Main.WorldPositions[0];
    AxisY = FMath::Abs(Normal.Z) < 0.9 ? FVector::VectorPlaneProject(FVector::UpVector, Normal).GetSafeNormal()
        : FVector::VectorPlaneProject(FVector::ForwardVector, Normal).GetSafeNormal();
    AxisX = FVector::CrossProduct(AxisY, Normal).GetSafeNormal();
    TextureName = Main.TextureName;

    TArray<FVector2D> All;
    FLinearColor ColorSum(0.0f, 0.0f, 0.0f, 0.0f);
    for (const FRedFactionGlassTriangle& Triangle : Triangles)
    {
        TArray<FVector2D> Region;
        for (const FVector& P : Triangle.WorldPositions)
        {
            if (FMath::Abs((P - Origin) | Normal) > 1.5) return false;
            Region.Add(ToPlane(P));
        }
        double RegionArea = AreaOf(Region);
        if (RegionArea < 0.0) { Swap(Region[1], Region[2]); RegionArea = -RegionArea; }
        if (RegionArea < SmallestPiece) continue;
        // Two-sided panes list every triangle twice.
        const FVector2D Middle = CenterOf(Region);
        if (Regions.ContainsByPredicate([&](const auto& Other) { return Contains(Other, Middle); })) continue;
        Area += RegionArea;
        All.Append(Region);
        for (const FLinearColor& C : Triangle.VertexColors) ColorSum += C * static_cast<float>(RegionArea / 3.0);
        Regions.Add(MoveTemp(Region));
    }
    if (Regions.IsEmpty() || Area < 25.0) return false;
    Color = ColorSum * static_cast<float>(1.0 / Area);

    // The texture runs evenly over a pane.
    const FVector2D P0 = ToPlane(Main.WorldPositions[0]);
    const FVector2D E1 = ToPlane(Main.WorldPositions[1]) - P0, E2 = ToPlane(Main.WorldPositions[2]) - P0;
    const FVector2D T1 = Main.UV0[1] - Main.UV0[0], T2 = Main.UV0[2] - Main.UV0[0];
    const double Determinant = Cross(E1, E2);
    UvX = (T1 * E2.Y - T2 * E1.Y) / Determinant;
    UvY = (T2 * E1.X - T1 * E2.X) / Determinant;
    UvOrigin = Main.UV0[0] - UvX * P0.X - UvY * P0.Y;

    TArray<FVector2D> Outline = Hull(All);
    Tidy(Outline);
    if (Outline.Num() >= 3 && AreaOf(Outline) < Area * 1.01)
    {
        // No crack may follow the triangles of the level.
        Regions = {Outline};
        for (int32 I = 0; I < Outline.Num(); ++I) Frame.Emplace(Outline[I], Outline[(I + 1) % Outline.Num()]);
        return true;
    }
    for (const auto& Region : Regions)
        for (int32 I = 0; I < 3; ++I)
        {
            const FVector2D A = Region[I], B = Region[(I + 1) % 3];
            const FVector2D Outside = (A + B) * 0.5 + FVector2D(B.Y - A.Y, A.X - B.X).GetSafeNormal() * 0.5;
            if (!Regions.ContainsByPredicate([&](const auto& Other) { return Contains(Other, Outside); })) Frame.Emplace(A, B);
        }
    return true;
}

double FRedFactionGlassPiece::DistanceTo(const FVector2D& P) const
{
    if (Contains(Corners, P)) return 0.0;
    double Best = TNumericLimits<double>::Max();
    for (int32 I = 0; I < Corners.Num(); ++I)
        Best = FMath::Min(Best, FVector2D::DistSquared(P, FMath::ClosestPointOnSegment2D(P, Corners[I], Corners[(I + 1) % Corners.Num()])));
    return FMath::Sqrt(Best);
}

void RedFactionGlassFracture::Break(const FRedFactionGlassShape& Shape, const FVector2D& Impact, const int32 MaximumPieces,
    const int32 Seed, TArray<FRedFactionGlassPiece>& OutPieces)
{
    OutPieces.Reset();
    double Reach = 0.0;
    for (const auto& Region : Shape.Regions)
        for (const FVector2D& P : Region) Reach = FMath::Max(Reach, FVector2D::Distance(P, Impact));
    if (Reach <= 0.0 || MaximumPieces < 1) return;

    // A small budget makes the web coarser instead of leaving holes.
    double Coarse = MaximumPieces < 20 ? FMath::Sqrt(Shape.Area / MaximumPieces) / 4.0 : 1.0;
    for (int32 Attempt = 0; Attempt < 12; ++Attempt, Coarse *= 1.35)
    {
        FRandomStream Random(static_cast<int32>(HashCombineFast(Seed, 0x574542u)));
        const int32 Rays = FMath::Clamp(FMath::RoundToInt(Random.RandRange(9, 13) / FMath::Sqrt(FMath::Max(Coarse, 1.0))), 4, 13);
        TArray<double> Angles;
        const double Turn = Random.FRand() * UE_DOUBLE_TWO_PI;
        for (int32 I = 0; I < Rays; ++I) Angles.Add(Turn + (I + Random.FRandRange(-0.33f, 0.33f)) * UE_DOUBLE_TWO_PI / Rays);
        TArray<double> Radii;
        for (double R = 2.6 * Coarse; ; )
        {
            Radii.Add(R);
            if (R > Reach * 1.3) break;
            R += FMath::Clamp(R * 0.6, 3.5 * Coarse, 42.0 * Coarse);
        }
        TArray<TArray<FVector2D>> Knots; // [ring][ray]
        for (int32 K = 0; K < Radii.Num(); ++K)
        {
            TArray<FVector2D>& Ring = Knots.AddDefaulted_GetRef();
            const double Step = K > 0 ? Radii[K] - Radii[K - 1] : 0.0;
            for (int32 I = 0; I < Rays; ++I)
            {
                const double Angle = Angles[I] + Random.FRandRange(-0.16f, 0.16f) * UE_DOUBLE_TWO_PI / Rays;
                // The outermost ring has to stay outside the pane.
                const double R = Radii[K] + (K + 1 < Radii.Num() ? Random.FRandRange(-0.32f, 0.32f) : 0.0f) * Step;
                Ring.Add(Impact + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * R);
            }
        }
        OutPieces.Reset();
        const auto Add = [&](const TArray<FVector2D>& Cell)
        {
            for (const auto& Region : Shape.Regions)
            {
                FRedFactionGlassPiece Piece;
                Piece.Corners = Clip(Cell, Region);
                Tidy(Piece.Corners);
                if (Piece.Corners.Num() < 3) continue;
                Piece.Area = AreaOf(Piece.Corners);
                if (Piece.Area < SmallestPiece) continue;
                Piece.Center = CenterOf(Piece.Corners);
                Piece.Bond = Random.FRandRange(0.8f, 1.2f);
                OutPieces.Add(MoveTemp(Piece));
            }
        };
        Add(Hull(Knots[0]));
        for (int32 K = 0; K + 1 < Radii.Num() && OutPieces.Num() <= MaximumPieces; ++K)
        {
            const double Step = Radii[K + 1] - Radii[K];
            const double Width = Radii[K + 1] * UE_DOUBLE_TWO_PI / Rays;
            const int32 Parts = FMath::Clamp(FMath::RoundToInt(Width / (1.7 * Step)), 1, 4);
            for (int32 I = 0; I < Rays; ++I)
            {
                const int32 J = (I + 1) % Rays;
                double InnerFrom = 0.0, OuterFrom = 0.0;
                for (int32 Part = 1; Part <= Parts; ++Part)
                {
                    const double InnerTo = Part == Parts ? 1.0 : (Part + Random.FRandRange(-0.25f, 0.25f)) / Parts;
                    const double OuterTo = Part == Parts ? 1.0 : (Part + Random.FRandRange(-0.25f, 0.25f)) / Parts;
                    const FVector2D A = FMath::Lerp(Knots[K][I], Knots[K][J], InnerFrom), B = FMath::Lerp(Knots[K + 1][I], Knots[K + 1][J], OuterFrom);
                    const FVector2D C = FMath::Lerp(Knots[K + 1][I], Knots[K + 1][J], OuterTo), D = FMath::Lerp(Knots[K][I], Knots[K][J], InnerTo);
                    if (IsConvex({A, B, C, D})) Add({A, B, C, D});
                    else if (Cross(B - A, C - A) > 0.0 && Cross(C - A, D - A) > 0.0) { Add({A, B, C}); Add({A, C, D}); }
                    else { Add({A, B, D}); Add({B, C, D}); }
                    InnerFrom = InnerTo;
                    OuterFrom = OuterTo;
                }
            }
        }
        if (OutPieces.Num() <= MaximumPieces) break;
    }

    for (int32 I = 0; I < OutPieces.Num(); ++I)
    {
        FRedFactionGlassPiece& Piece = OutPieces[I];
        const FBox2D Box(Piece.Corners);
        for (int32 E = 0; E < Piece.Corners.Num(); ++E)
        {
            const FVector2D& A = Piece.Corners[E];
            const FVector2D& B = Piece.Corners[(E + 1) % Piece.Corners.Num()];
            Piece.Perimeter += FVector2D::Distance(A, B);
            for (const auto& Edge : Shape.Frame) Piece.FrameLength += SharedLength(A, B, Edge.Key, Edge.Value);
        }
        for (int32 J = I + 1; J < OutPieces.Num(); ++J)
        {
            if (!Box.ExpandBy(0.1).Intersect(FBox2D(OutPieces[J].Corners))) continue;
            double Shared = 0.0;
            for (int32 E = 0; E < Piece.Corners.Num(); ++E)
                for (int32 F = 0; F < OutPieces[J].Corners.Num(); ++F)
                    Shared += SharedLength(Piece.Corners[E], Piece.Corners[(E + 1) % Piece.Corners.Num()],
                        OutPieces[J].Corners[F], OutPieces[J].Corners[(F + 1) % OutPieces[J].Corners.Num()]);
            if (Shared < 0.2) continue;
            Piece.Neighbours.Emplace(J, Shared);
            OutPieces[J].Neighbours.Emplace(I, Shared);
        }
    }
}

void RedFactionGlassFracture::BuildPiece(const FRedFactionGlassShape& Shape, const FRedFactionGlassPiece& Piece, const double Thickness,
    const double Gap, const FQuat& Tilt, const FVector& Pivot, FRedFactionMeshSection& Faces, FRedFactionMeshSection& Edges, TArray<FVector>* OutConvex)
{
    const int32 Count = Piece.Corners.Num();
    const FVector Center = Shape.ToWorld(Piece.Center);
    const FVector Normal = Tilt.RotateVector(Shape.Normal);
    const auto Place = [&](const int32 Corner, const double Inset, const double Height)
    {
        const FVector2D Inward = Piece.Center - Piece.Corners[Corner];
        const double Distance = FMath::Max(Inward.Size(), UE_DOUBLE_KINDA_SMALL_NUMBER);
        const FVector World = Shape.ToWorld(Piece.Corners[Corner] + Inward * FMath::Min(Inset / Distance, 0.45));
        return Center + Tilt.RotateVector(World - Center + Shape.Normal * Height) - Pivot;
    };
    const auto Vertex = [&](FRedFactionMeshSection& Section, const FVector& P, const FVector& N, const FVector2D& UV, const FLinearColor& Color)
    {
        Section.Positions.Add(P);
        Section.Normals.Add(N);
        Section.UV0.Add(UV);
        Section.VertexColors.Add(Color);
        return Section.Positions.Num() - 1;
    };
    // Counter-clockwise in the plane is the winding of the level's own faces.
    const double Half = Thickness * 0.5;
    const int32 FrontBase = Faces.Positions.Num();
    for (int32 I = 0; I < Count; ++I) Vertex(Faces, Place(I, Gap, Half), Normal, Shape.UvAt(Piece.Corners[I]), Shape.Color);
    const int32 BackBase = Faces.Positions.Num();
    for (int32 I = 0; I < Count; ++I) Vertex(Faces, Place(I, Gap, -Half), -Normal, Shape.UvAt(Piece.Corners[I]), Shape.Color);
    for (int32 I = 1; I + 1 < Count; ++I)
    {
        Faces.Indices.Append({FrontBase, FrontBase + I, FrontBase + I + 1});
        Faces.Indices.Append({BackBase, BackBase + I + 1, BackBase + I});
    }
    const auto Quad = [&](const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FVector& N)
    {
        const int32 Base = Vertex(Edges, A, N, FVector2D(0, 0), FLinearColor::White);
        Vertex(Edges, B, N, FVector2D(0, 1), FLinearColor::White);
        Vertex(Edges, C, N, FVector2D(1, 1), FLinearColor::White);
        Vertex(Edges, D, N, FVector2D(1, 0), FLinearColor::White);
        Edges.Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
    };
    const double Widest = 0.16 + 0.3 * FMath::Clamp(double(Piece.Damage), 0.0, 1.0);
    for (int32 I = 0; I < Count; ++I)
    {
        const int32 J = (I + 1) % Count;
        const FVector Front = Place(I, Gap, Half), NextFront = Place(J, Gap, Half);
        Quad(Front, Place(I, Gap, -Half), Place(J, Gap, -Half), NextFront, FVector::CrossProduct(NextFront - Front, Normal).GetSafeNormal());
        double InFrame = 0.0;
        for (const auto& Edge : Shape.Frame) InFrame += SharedLength(Piece.Corners[I], Piece.Corners[J], Edge.Key, Edge.Value);
        if (InFrame > 0.1) continue;
        // Some cracks open wide and others are hairlines.
        const FVector2D Middle = (Piece.Corners[I] + Piece.Corners[J]) * 0.5;
        const float Open = FMath::Frac(FMath::Abs(FMath::Sin(Middle.X * 12.9898 + Middle.Y * 78.233)) * 43758.55);
        const double Rim = Open < 0.35f ? Widest * 0.2 : Widest * (0.35 + 0.9 * Open);
        constexpr double Raise = 0.03;
        Quad(Place(I, Gap, Half + Raise), Place(J, Gap, Half + Raise), Place(J, Gap + Rim, Half + Raise), Place(I, Gap + Rim, Half + Raise), Normal);
        Quad(Place(I, Gap, -Half - Raise), Place(I, Gap + Rim, -Half - Raise), Place(J, Gap + Rim, -Half - Raise), Place(J, Gap, -Half - Raise), -Normal);
    }
    if (OutConvex)
    {
        OutConvex->Reset();
        for (const double Height : {Half, -Half})
            for (int32 I = 0; I < Count; ++I) OutConvex->Add(Place(I, Gap, Height));
    }
}

float RedFactionGlassFracture::ForceOf(const float ImpulseStrength, const bool bBlast)
{
    const float Impulse = FMath::IsFinite(ImpulseStrength) ? FMath::Max(ImpulseStrength, 0.0f) : 0.0f;
    return FMath::Clamp(FMath::Pow(Impulse / 1100.0f, 1.7f), 0.4f, 12.0f) * (bBlast ? 3.0f : 1.0f);
}

int32 RedFactionGlassFracture::Strike(TArray<FRedFactionGlassPiece>& Pieces, const FVector2D& Impact, const float Force,
    const double Now, FRandomStream& Random)
{
    const double Hole = 3.5 * FMath::Sqrt(Force);
    const double Loosened = 24.0 * FMath::Sqrt(Force);
    int32 Knocked = 0;
    for (FRedFactionGlassPiece& Piece : Pieces)
    {
        if (!Piece.bStanding) continue;
        const double Distance = Piece.DistanceTo(Impact);
        if (Distance >= Loosened) continue;
        double Held = Piece.FrameLength;
        for (const auto& Neighbour : Piece.Neighbours) if (Pieces[Neighbour.Key].bStanding) Held += Neighbour.Value;
        Piece.Damage += Force * static_cast<float>(1.0 - Distance / Loosened);
        const float Strength = Piece.Bond * (0.35f + 0.9f * static_cast<float>(FMath::Min(Held / FMath::Max(Piece.Perimeter, 1.0), 1.0)));
        if (Distance > Hole && Piece.Damage < Strength) continue;
        // The shock takes a moment to run outwards.
        const double When = Now + Distance * 0.0006 * Random.FRandRange(0.5f, 1.5f);
        if (Piece.FallTime < 0.0 || When < Piece.FallTime) Piece.FallTime = When;
        ++Knocked;
    }
    return Knocked;
}

void RedFactionGlassFracture::UpdateSupport(TArray<FRedFactionGlassPiece>& Pieces, const double TotalArea, const double Now, FRandomStream& Random)
{
    TArray<int32> Queue;
    TBitArray<> Held(false, Pieces.Num());
    double Standing = 0.0;
    for (int32 I = 0; I < Pieces.Num(); ++I)
    {
        if (!Pieces[I].bStanding) continue;
        Standing += Pieces[I].Area;
        if (Pieces[I].FrameLength > 1.0) { Held[I] = true; Queue.Add(I); }
    }
    for (int32 Next = 0; Next < Queue.Num(); ++Next)
        for (const auto& Neighbour : Pieces[Queue[Next]].Neighbours)
            if (Pieces[Neighbour.Key].bStanding && !Held[Neighbour.Key] && Neighbour.Value > 1.0)
            {
                Held[Neighbour.Key] = true;
                Queue.Add(Neighbour.Key);
            }
    const bool bCollapsing = Standing < TotalArea * 0.4;
    for (int32 I = 0; I < Pieces.Num(); ++I)
    {
        FRedFactionGlassPiece& Piece = Pieces[I];
        if (!Piece.bStanding || Piece.FallTime >= 0.0) continue;
        double Length = Piece.FrameLength;
        for (const auto& Neighbour : Piece.Neighbours) if (Pieces[Neighbour.Key].bStanding) Length += Neighbour.Value;
        const double Ratio = Length / FMath::Max(Piece.Perimeter, 1.0);
        if (!Held[I]) Piece.FallTime = Now + Random.FRandRange(0.02f, 0.35f);
        else if (Ratio < 0.3 && Piece.FrameLength < Piece.Perimeter * 0.2) Piece.FallTime = Now + Random.FRandRange(0.2f, 3.0f);
        else if (bCollapsing && Piece.FrameLength < 1.0) Piece.FallTime = Now + Random.FRandRange(0.3f, 5.0f);
        else if (bCollapsing && Piece.Area > 600.0) Piece.FallTime = Now + Random.FRandRange(1.0f, 8.0f);
    }
}

namespace
{
    bool GRedFactionGlassPhysics = true;
    bool GRedFactionGlassPhysicsRead = false;

    void ReadSetting()
    {
        if (GRedFactionGlassPhysicsRead) return;
        GRedFactionGlassPhysicsRead = true;
        FString Value;
        if (FParse::Value(FCommandLine::Get(), TEXT("RFGlassPhysics="), Value))
            GRedFactionGlassPhysics = !Value.Equals(TEXT("Off"), ESearchCase::IgnoreCase);
    }
}

bool URedFactionGlassPhysicsSubsystem::IsSettingOn() { ReadSetting(); return GRedFactionGlassPhysics; }
void URedFactionGlassPhysicsSubsystem::SetSetting(const bool bOn) { ReadSetting(); GRedFactionGlassPhysics = bOn; }

bool URedFactionGlassPhysicsSubsystem::IsEnabled(const UObject* WorldContext)
{
    return IsSettingOn() &&
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(WorldContext) == ERedFactionGraphicsPipeline::Unreal;
}

URedFactionGlassPhysicsSubsystem* URedFactionGlassPhysicsSubsystem::Find(const UObject* WorldContext)
{
    const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    return World ? World->GetSubsystem<URedFactionGlassPhysicsSubsystem>() : nullptr;
}

bool URedFactionGlassPhysicsSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URedFactionGlassPhysicsSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionGlassPhysicsSubsystem, STATGROUP_Tickables);
}

void URedFactionGlassPhysicsSubsystem::Deinitialize()
{
    Panes.Reset();
    Launches.Reset();
    Bodies.Reset();
    Shatters.Reset();
    Crumbs.Reset();
    Piles.Reset();
    Super::Deinitialize();
}

void URedFactionGlassPhysicsSubsystem::Clear()
{
    for (const FPane& Pane : Panes) if (Pane.Mesh.IsValid()) Pane.Mesh->DestroyComponent();
    for (const FPile& Pile : Piles) if (Pile.Mesh.IsValid()) Pile.Mesh->DestroyComponent();
    for (const FBody& Body : Bodies) if (Body.Shard.IsValid()) Body.Shard->Destroy();
    if (CrumbMesh.IsValid()) CrumbMesh->DestroyComponent();
    CrumbMesh = nullptr;
    Panes.Reset();
    Launches.Reset();
    Bodies.Reset();
    Shatters.Reset();
    Crumbs.Reset();
    Piles.Reset();
    LastBodyPositions.Reset();
}

int32 URedFactionGlassPhysicsSubsystem::NumStanding() const
{
    int32 Count = 0;
    for (const FPane& Pane : Panes) for (const auto& Piece : Pane.Pieces) Count += Piece.bStanding ? 1 : 0;
    return Count;
}

int32 URedFactionGlassPhysicsSubsystem::NumLitter() const
{
    int32 Count = 0;
    for (const FPile& Pile : Piles) Count += Pile.Pieces.Num();
    return Count;
}

bool URedFactionGlassPhysicsSubsystem::LevelChanged()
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

UProceduralMeshComponent* URedFactionGlassPhysicsSubsystem::NewMesh(const bool bShadow)
{
    if (!Holder.IsValid())
    {
        FActorSpawnParameters Parameters;
        Parameters.ObjectFlags |= RF_Transient;
        AActor* Actor = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Parameters);
        if (!Actor) return nullptr;
        USceneComponent* Root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(Root);
        Root->RegisterComponent();
        Holder = Actor;
    }
    UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Holder.Get());
    Mesh->SetupAttachment(Holder->GetRootComponent());
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCastShadow(bShadow);
    Mesh->RegisterComponent();
    return Mesh;
}

void URedFactionGlassPhysicsSubsystem::PlaySound(const TCHAR* Name, const FVector& Where, const float Volume)
{
    ARedFactionGlassShardActor::PlayOriginalGlassFoley(GetWorld(), Name, Where, Volume);
}

bool URedFactionGlassPhysicsSubsystem::BreakPane(ARedFactionImportedLevelActor* InLevel, const TArray<FRedFactionGlassTriangle>& Triangles,
    const FVector& Impact, const FVector& Direction, const float ImpulseStrength, const bool bBlast, const int32 Bucket, const int32 Seed)
{
    if (!IsEnabled(this) || !IsValid(InLevel) || Impact.ContainsNaN() || Direction.ContainsNaN()) return false;
    if (LevelChanged()) Clear();
    FPane Pane;
    if (!Pane.Shape.Build(Triangles)) return false;
    Pane.Random.Initialize(static_cast<int32>(HashCombineFast(Seed, 0x50414E45u)));
    Pane.Bucket = Bucket;
    // The crack pattern starts at the hit, which can lie on the rim.
    RedFactionGlassFracture::Break(Pane.Shape, Pane.Shape.ToPlane(Impact), MaximumPiecesPerPane, Seed, Pane.Pieces);
    if (Pane.Pieces.IsEmpty()) return false;
    for (const auto& Region : Pane.Shape.Regions) for (const FVector2D& P : Region) Pane.Bounds += Pane.Shape.ToWorld(P);
    Pane.Bounds = Pane.Bounds.ExpandBy(10.0);
    while (Panes.Num() >= MaximumPanes)
    {
        if (Panes[0].Mesh.IsValid()) Panes[0].Mesh->DestroyComponent();
        Panes.RemoveAt(0);
    }
    FPane& Added = Panes.Add_GetRef(MoveTemp(Pane));
    PlaySound(TEXT("Glass Smash"), Impact, 1.0f);
    NextSmashSeconds = GetWorld()->GetTimeSeconds() + 0.25;
    HitPane(Added, Added.Shape.ToPlane(Impact), Direction, RedFactionGlassFracture::ForceOf(ImpulseStrength, bBlast));
    return true;
}

void URedFactionGlassPhysicsSubsystem::HitPane(FPane& Pane, const FVector2D& Impact, const FVector& Direction, const float Force)
{
    const double Now = GetWorld()->GetTimeSeconds();
    Pane.LastImpact = Impact;
    Pane.Push = Direction.GetSafeNormal() * FMath::Clamp(140.0 + 170.0 * FMath::Sqrt(Force), 180.0, 1100.0);
    const int32 Knocked = RedFactionGlassFracture::Strike(Pane.Pieces, Impact, Force, Now, Pane.Random);
    // Dust from the crushed spot flies both ways.
    const FVector Where = Pane.Shape.ToWorld(Impact);
    const int32 Dust = FMath::Clamp(FMath::RoundToInt(14.0f * FMath::Sqrt(Force)), 10, 60);
    Scatter(Pane.Shape, Where, Pane.Push * 0.8, 30.0 * Force, Dust * 2 / 3);
    Scatter(Pane.Shape, Where, Pane.Push * -0.35, 30.0 * Force, Dust / 3);
    if (Knocked >= 6 && Now >= NextSmashSeconds)
    {
        NextSmashSeconds = Now + 0.25;
        PlaySound(TEXT("Glass Smash"), Where, 0.55f);
    }
    DropPieces(Pane, Now);
}

void URedFactionGlassPhysicsSubsystem::DropPieces(FPane& Pane, const double Now)
{
    bool bLost = false;
    for (int32 Index = 0; Index < Pane.Pieces.Num(); ++Index)
    {
        FRedFactionGlassPiece& Piece = Pane.Pieces[Index];
        if (!Piece.bStanding || Piece.FallTime < 0.0 || Piece.FallTime > Now) continue;
        // Only so many bodies start in one frame; the rest holds on until then.
        if (Piece.Area >= SmallestBody && --SpawnBudget < 0) continue;
        Piece.bStanding = false;
        bLost = Pane.bChanged = true;
        FLaunch Entry;
        Entry.Shape = Pane.Shape;
        Entry.Piece = Piece;
        Entry.Bucket = Pane.Bucket;
        const FVector2D Away = Piece.Center - Pane.LastImpact;
        const double Distance = Away.Size();
        const double Falloff = Pane.Push.IsNearlyZero() ? 0.0 : FMath::Exp(-Distance / 38.0);
        const FVector Outward = (Pane.Shape.AxisX * Away.X + Pane.Shape.AxisY * Away.Y).GetSafeNormal();
        Entry.Velocity = Pane.Push * Falloff + Outward * (Pane.Push.Size() * Falloff * 0.3) +
            Pane.Shape.Normal * Pane.Random.FRandRange(-22.0f, 22.0f) + Pane.Random.VRand() * (10.0 + 60.0 * Falloff);
        // The side near the hit goes first, so the piece turns about the far one.
        Entry.Spin = FVector::CrossProduct(-Outward, Pane.Push.GetSafeNormal()) * (420.0 * Falloff) +
            Pane.Shape.AxisX * Pane.Random.FRandRange(-70.0f, 70.0f) + Pane.Random.VRand() * (25.0 + 160.0 * Falloff);
        Launch(MoveTemp(Entry));
    }
    if (bLost)
    {
        RedFactionGlassFracture::UpdateSupport(Pane.Pieces, Pane.Shape.Area, Now, Pane.Random);
    }
}

UMaterialInterface* URedFactionGlassPhysicsSubsystem::GetEdgeMaterial(UMaterialInterface* Pane)
{
    if (EdgeMaterial || !Pane) return EdgeMaterial;
    if (!EdgeTexture)
    {
        const FColor Frost(226, 240, 236, 150);
        EdgeTexture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
        if (!EdgeTexture) return nullptr;
        EdgeTexture->SRGB = true;
        FTexture2DMipMap& Mip = EdgeTexture->GetPlatformData()->Mips[0];
        FColor* Texels = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
        for (int32 I = 0; I < 16; ++I) Texels[I] = Frost;
        Mip.BulkData.Unlock();
        EdgeTexture->UpdateResource();
    }
    UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Pane->GetMaterial(), this);
    Material->CopyMaterialUniformParameters(Pane);
    Material->SetTextureParameterValue(TEXT("PreviewTexture"), EdgeTexture);
    Material->SetScalarParameterValue(TEXT("PreviewPBREnabled"), 0.0f);
    EdgeMaterial = Material;
    return EdgeMaterial;
}

namespace
{
    void FillSection(UProceduralMeshComponent* Mesh, const int32 Index, const FRedFactionMeshSection& Section, UMaterialInterface* Material)
    {
        Mesh->CreateMeshSection_LinearColor(Index, Section.Positions, Section.Indices, Section.Normals, Section.UV0,
            Section.VertexColors, TArray<FProcMeshTangent>(), false);
        Mesh->SetMaterial(Index, Material);
    }
    void Append(FRedFactionMeshSection& To, const FRedFactionMeshSection& From, const FVector& Origin)
    {
        const int32 Base = To.Positions.Num();
        for (const FVector& P : From.Positions) To.Positions.Add(P - Origin);
        To.Normals.Append(From.Normals);
        To.UV0.Append(From.UV0);
        To.VertexColors.Append(From.VertexColors);
        for (const int32 I : From.Indices) To.Indices.Add(Base + I);
    }
}

void URedFactionGlassPhysicsSubsystem::RebuildPane(FPane& Pane)
{
    Pane.bChanged = false;
    FRedFactionMeshSection Faces, Edges;
    Faces.TextureName = Pane.Shape.TextureName;
    Faces.bTransparent = true;
    int32 Index = 0;
    for (const FRedFactionGlassPiece& Piece : Pane.Pieces)
    {
        // Every piece leans a little, so that each reflects something else.
        FRandomStream Lean(++Index * 7919);
        const float Degrees = 0.25f + 0.9f * FMath::Min(Piece.Damage, 1.0f);
        const FQuat Tilt = FQuat(Pane.Shape.AxisX, FMath::DegreesToRadians(Lean.FRandRange(-Degrees, Degrees))) *
            FQuat(Pane.Shape.AxisY, FMath::DegreesToRadians(Lean.FRandRange(-Degrees, Degrees)));
        if (Piece.bStanding)
            RedFactionGlassFracture::BuildPiece(Pane.Shape, Piece, Thickness, 0.05, Tilt, Pane.Bounds.GetCenter(), Faces, Edges, nullptr);
    }
    if (Faces.Indices.IsEmpty())
    {
        if (Pane.Mesh.IsValid()) Pane.Mesh->DestroyComponent();
        return;
    }
    if (!Pane.Mesh.IsValid())
    {
        UProceduralMeshComponent* Mesh = NewMesh(false);
        if (!Mesh) return;
        Mesh->SetWorldLocation(Pane.Bounds.GetCenter());
        FString Error;
        if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Mesh, {Faces}, false, Error, ERedFactionGraphicsPipeline::Unreal))
        {
            Mesh->DestroyComponent();
            return;
        }
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Pane.Mesh = Mesh;
        Pane.Material = Mesh->GetMaterial(0);
    }
    else FillSection(Pane.Mesh.Get(), 0, Faces, Pane.Material.Get());
    FillSection(Pane.Mesh.Get(), 1, Edges, GetEdgeMaterial(Pane.Material.Get()));
}

int32 URedFactionGlassPhysicsSubsystem::Shoot(const FVector& Start, const FVector& End, const float ImpulseStrength)
{
    int32 Hits = 0;
    for (FPane& Pane : Panes)
    {
        if (!FMath::LineBoxIntersection(Pane.Bounds, Start, End, End - Start)) continue;
        const double From = (Start - Pane.Shape.Origin) | Pane.Shape.Normal, To = (End - Pane.Shape.Origin) | Pane.Shape.Normal;
        if (From * To > 0.0 || FMath::Abs(From - To) < UE_DOUBLE_SMALL_NUMBER) continue;
        const FVector2D Impact = Pane.Shape.ToPlane(FMath::Lerp(Start, End, From / (From - To)));
        // Through an open hole nothing is hit.
        if (!Pane.Pieces.ContainsByPredicate([&](const auto& Piece) { return Piece.bStanding && Piece.DistanceTo(Impact) < 1.0; })) continue;
        HitPane(Pane, Impact, End - Start, RedFactionGlassFracture::ForceOf(ImpulseStrength, false));
        ++Hits;
    }
    return Hits;
}

void URedFactionGlassPhysicsSubsystem::ReportShot(ARedFactionImportedLevelActor* InLevel, const FVector& Start, const FVector& End, const float ImpulseStrength)
{
    URedFactionGlassPhysicsSubsystem* Glass = Find(InLevel);
    if (!Glass || Glass->Panes.IsEmpty() || Start.ContainsNaN() || End.ContainsNaN()) return;
    const FVector Direction = End - Start;
    if (!Glass->Panes.ContainsByPredicate([&](const FPane& Pane) { return FMath::LineBoxIntersection(Pane.Bounds, Start, End, Direction); })) return;
    if (InLevel->GetNetMode() != NM_Standalone) InLevel->MulticastStrikeGlassPieces(Start, End, ImpulseStrength);
    else Glass->Shoot(Start, End, ImpulseStrength);
}

void URedFactionGlassPhysicsSubsystem::Blast(const FVector& Origin, const float Radius, const float ImpulseStrength)
{
    if (Origin.ContainsNaN() || !FMath::IsFinite(Radius) || Radius <= 0.0f) return;
    for (FPane& Pane : Panes)
    {
        const FVector Nearest = Pane.Bounds.GetClosestPointTo(Origin);
        const double Distance = FVector::Distance(Nearest, Origin);
        if (Distance < Radius)
            HitPane(Pane, Pane.Shape.ToPlane(Nearest), (Pane.Bounds.GetCenter() - Origin).GetSafeNormal(),
                RedFactionGlassFracture::ForceOf(ImpulseStrength, true) * static_cast<float>(1.0 - 0.7 * Distance / Radius));
    }
    for (const FBody& Body : Bodies)
        if (Body.Shard.IsValid())
            Body.Shard->ShardMeshComponent->AddRadialImpulse(Origin, Radius, 700.0f, ERadialImpulseFalloff::RIF_Linear, true);
    for (FCrumb& Crumb : Crumbs)
    {
        const double Distance = FVector::Distance(Crumb.Position, Origin);
        if (Distance >= Radius) continue;
        Crumb.Velocity += ((Crumb.Position - Origin).GetSafeNormal() + FVector(0.0, 0.0, 0.5)) * (600.0 * (1.0 - Distance / Radius));
        Crumb.bResting = false;
    }
}

void URedFactionGlassPhysicsSubsystem::TouchByCharacters(const float DeltaTime)
{
    if (Panes.IsEmpty())
    {
        LastBodyPositions.Reset();
        return;
    }
    TMap<TWeakObjectPtr<AActor>, FVector> Positions;
    for (TActorIterator<ARedFactionBrowserCharacter> It(GetWorld()); It; ++It)
    {
        ARedFactionBrowserCharacter* Character = *It;
        const UCapsuleComponent* Capsule = Character->GetCapsuleComponent();
        if (!Capsule || !Character->GetActorEnableCollision() || Character->IsCombatDead()) continue;
        const FVector Now = Character->GetActorLocation();
        Positions.Add(Character, Now);
        const FVector* Previous = LastBodyPositions.Find(Character);
        const FVector Before = Previous && FVector::Distance(*Previous, Now) < 300.0 ? *Previous : Now;
        const double Radius = Capsule->GetScaledCapsuleRadius(), Half = Capsule->GetScaledCapsuleHalfHeight();
        const FVector Velocity = DeltaTime > UE_KINDA_SMALL_NUMBER ? (Now - Before) / DeltaTime : FVector::ZeroVector;
        for (FPane& Pane : Panes)
        {
            if (!Pane.Bounds.Intersect(FBox(Now, Now).ExpandBy(FVector(Radius, Radius, Half)) + FBox(Before, Before).ExpandBy(FVector(Radius, Radius, Half)))) continue;
            const double From = (Before - Pane.Shape.Origin) | Pane.Shape.Normal, To = (Now - Pane.Shape.Origin) | Pane.Shape.Normal;
            const double Reach = FMath::Lerp(Radius, Half, FMath::Abs(Pane.Shape.Normal.Z));
            if (From * To > 0.0 && FMath::Min(FMath::Abs(From), FMath::Abs(To)) > Reach) continue;
            // The outline of the body in the plane of the pane.
            const FVector2D Center = Pane.Shape.ToPlane(Now);
            const FVector2D Up = FVector2D(Pane.Shape.AxisX.Z, Pane.Shape.AxisY.Z) * FMath::Max(Half - Radius, 0.0);
            bool bTouched = false;
            const double Time = GetWorld()->GetTimeSeconds();
            for (FRedFactionGlassPiece& Piece : Pane.Pieces)
            {
                if (!Piece.bStanding || (Piece.FallTime >= 0.0 && Piece.FallTime <= Time)) continue;
                const FVector2D Near = FMath::ClosestPointOnSegment2D(Piece.Center, Center - Up, Center + Up);
                if (Piece.DistanceTo(Near) > Radius) continue;
                Piece.FallTime = Time;
                bTouched = true;
            }
            if (!bTouched) continue;
            Pane.LastImpact = Center;
            Pane.Push = Velocity.GetClampedToMaxSize(700.0) * 0.8;
            if (Time >= NextSmashSeconds)
            {
                NextSmashSeconds = Time + 0.4;
                PlaySound(TEXT("Glass Smash"), Now, 0.5f);
            }
        }
    }
    LastBodyPositions = MoveTemp(Positions);
}

void URedFactionGlassPhysicsSubsystem::Launch(FLaunch&& Entry)
{
    if (Entry.Piece.Area < SmallestBody || Launches.Num() > 400)
        Scatter(Entry.Shape, Entry.Shape.ToWorld(Entry.Piece.Center) + Entry.Offset, Entry.Velocity, Entry.Piece.Area,
            FMath::Clamp(FMath::CeilToInt(Entry.Piece.Area / 5.0), 1, 4));
    else Launches.Add(MoveTemp(Entry));
}

bool URedFactionGlassPhysicsSubsystem::SpawnBody(const FLaunch& Entry)
{
    ARedFactionGlassShardActor* Shard = ARedFactionGlassShardActor::SpawnPiece(Level.Get(), Entry.Shape, Entry.Piece, Thickness,
        Entry.Velocity, Entry.Spin, static_cast<float>(LongestFallSeconds + 4.0), Entry.Bucket, Entry.Generation);
    if (!Shard) return false;
    if (!Entry.Offset.IsNearlyZero() || !Entry.Rotation.IsIdentity())
        Shard->SetActorLocationAndRotation(Shard->GetActorLocation() + Entry.Offset, Entry.Rotation, false, nullptr, ETeleportType::TeleportPhysics);
    Bodies.Add({Shard, GetWorld()->GetTimeSeconds(), Shard->GetActorLocation()});
    return true;
}

void URedFactionGlassPhysicsSubsystem::Scatter(const FRedFactionGlassShape& Shape, const FVector& Center, const FVector& Velocity, const double Area, const int32 Count)
{
    const double Now = GetWorld()->GetTimeSeconds();
    const double Spread = FMath::Sqrt(FMath::Max(Area, 1.0)) * 0.35;
    for (int32 I = 0; I < Count; ++I)
    {
        FCrumb Crumb;
        const FVector2D Where = Shape.ToPlane(Center) + FVector2D(Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(-1.0f, 1.0f)) * Spread;
        Crumb.Position = Center + Shape.AxisX * Random.FRandRange(-1.0f, 1.0f) * Spread + Shape.AxisY * Random.FRandRange(-1.0f, 1.0f) * Spread;
        Crumb.Velocity = Velocity * Random.FRandRange(0.3f, 1.2f) + Random.VRand() * (25.0 + Velocity.Size() * 0.35);
        Crumb.UV = Shape.UvAt(Where);
        const double Size = Random.FRandRange(0.35f, 1.3f);
        for (int32 C = 0; C < 3; ++C)
        {
            const double Angle = (C + Random.FRandRange(-0.25f, 0.25f)) * UE_DOUBLE_TWO_PI / 3.0;
            Crumb.Corners[C] = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Size;
        }
        Crumb.Axis = Random.VRand();
        Crumb.Angle = Random.FRandRange(0.0f, UE_TWO_PI);
        Crumb.Spin = Random.FRandRange(-22.0f, 22.0f);
        Crumb.ExpirySeconds = Now + Random.FRandRange(25.0f, 45.0f);
        Crumbs.Add(Crumb);
    }
    if (Crumbs.Num() > MaximumCrumbs) Crumbs.RemoveAt(0, Crumbs.Num() - MaximumCrumbs);
}

void URedFactionGlassPhysicsSubsystem::QueueShatter(ARedFactionGlassShardActor* Shard, const FVector& Point, const FVector& IncomingVelocity)
{
    const float Speed = static_cast<float>(IncomingVelocity.Size());
    if (!IsValid(Shard) || Shard->GetPieceGeneration() >= 2 || Shard->GetPiece().Area < SmallestBody * 2.0) return;
    // Large pieces break in any fall, small ones only when thrown.
    const float Limit = static_cast<float>(FMath::GetMappedRangeValueClamped(FVector2D(ShatterArea, 900.0), FVector2D(620.0, 240.0), Shard->GetPiece().Area));
    if (Speed < Limit || Shatters.ContainsByPredicate([Shard](const FShatter& Entry) { return Entry.Shard == Shard; })) return;
    Shatters.Add({Shard, Point, IncomingVelocity});
}

void URedFactionGlassPhysicsSubsystem::Shatter(const FShatter& Entry)
{
    ARedFactionGlassShardActor* Shard = Entry.Shard.Get();
    if (!Shard || Shard->IsActorBeingDestroyed()) return;
    // Break it in its own flat shape, then put the parts where it lies now.
    const FRedFactionGlassPiece Whole = Shard->GetPiece();
    FRedFactionGlassShape Shape = Shard->GetPieceShape();
    Shape.Regions = {Whole.Corners};
    Shape.Frame.Reset();
    Shape.Area = Whole.Area;
    const FTransform Pose = Shard->GetActorTransform();
    const FVector Start = Shape.ToWorld(Whole.Center);
    const FVector2D Impact = Whole.Center * 0.35 + Shape.ToPlane(Start + Pose.InverseTransformPositionNoScale(Entry.Point)) * 0.65;
    TArray<FRedFactionGlassPiece> Parts;
    RedFactionGlassFracture::Break(Shape, Impact, FMath::Clamp(FMath::RoundToInt(Whole.Area / 70.0), 3, 9), Random.RandRange(1, MAX_int32 - 1), Parts);
    if (Parts.Num() < 2) return;
    const FVector Velocity = Shard->ShardMeshComponent->GetPhysicsLinearVelocity();
    for (const FRedFactionGlassPiece& Part : Parts)
    {
        FLaunch Next;
        Next.Shape = Shape;
        Next.Piece = Part;
        Next.Bucket = Shard->GetBucketId();
        Next.Generation = Shard->GetPieceGeneration() + 1;
        const FVector Local = Shape.ToWorld(Part.Center) - Start;
        const FVector Away = Pose.TransformVectorNoScale(Local);
        Next.Offset = Pose.GetLocation() + Away - Shape.ToWorld(Part.Center) + FVector(0.0, 0.0, 0.4);
        Next.Rotation = Pose.GetRotation();
        FVector Sideways = Entry.Velocity * 0.18;
        Sideways.Z = FMath::Abs(Sideways.Z) * 0.6;
        Next.Velocity = Velocity * 0.4 + Sideways + Away.GetSafeNormal() * (0.16 * Entry.Velocity.Size()) + Random.VRand() * 30.0;
        Next.Spin = Random.VRand() * Random.FRandRange(60.0f, 420.0f);
        Launch(MoveTemp(Next));
    }
    Scatter(Shape, Entry.Point + FVector(0.0, 0.0, 1.0), FVector(0.0, 0.0, 0.2 * Entry.Velocity.Size()), Whole.Area * 0.3, 5);
    Shard->Destroy();
}

void URedFactionGlassPhysicsSubsystem::UpdateBodies(const double Now)
{
    for (int32 Index = Bodies.Num() - 1; Index >= 0; --Index)
    {
        FBody& Body = Bodies[Index];
        ARedFactionGlassShardActor* Shard = Body.Shard.Get();
        if (!Shard || Shard->IsActorBeingDestroyed()) { Bodies.RemoveAtSwap(Index); continue; }
        UProceduralMeshComponent* Mesh = Shard->ShardMeshComponent;
        const FVector Position = Shard->GetActorLocation();
        FHitResult Hit;
        // Puts a thin shard back that slipped through a floor in one frame.
        if (!Position.Equals(Body.LastPosition, 0.5) && GetWorld()->LineTraceSingleByObjectType(Hit, Body.LastPosition, Position,
                FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(GlassPath), true)) && !Hit.bStartPenetrating)
        {
            const FVector Velocity = Mesh->GetPhysicsLinearVelocity();
            Shard->SetActorLocation(Hit.ImpactPoint + Hit.ImpactNormal * 1.5, false, nullptr, ETeleportType::TeleportPhysics);
            Mesh->SetPhysicsLinearVelocity(Velocity.MirrorByVector(Hit.ImpactNormal) * 0.25);
            QueueShatter(Shard, Hit.ImpactPoint, Velocity);
        }
        Body.LastPosition = Shard->GetActorLocation();
        const double Age = Now - Body.StartSeconds;
        const bool bResting = Age > 0.5 && (!Mesh->IsAnyRigidBodyAwake() ||
            (Mesh->GetPhysicsLinearVelocity().Size() < 12.0 && Mesh->GetPhysicsAngularVelocityInDegrees().Size() < 40.0));
        const bool bForce = Age > LongestFallSeconds;
        if ((bResting || bForce) && Settle(Shard, bForce, Now)) Bodies.RemoveAtSwap(Index);
    }
}

// True when the shard needs no more physics.
bool URedFactionGlassPhysicsSubsystem::Settle(ARedFactionGlassShardActor* Shard, const bool bForce, const double Now)
{
    UProceduralMeshComponent* Mesh = Shard->ShardMeshComponent;
    const FRedFactionMeshSection& Source = Shard->GetShardSection();
    FHitResult Hit;
    const FVector Position = Shard->GetActorLocation();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(GlassGround), true, Shard);
    const bool bGround = GetWorld()->LineTraceSingleByObjectType(Hit, Position + FVector(0.0, 0.0, 6.0), Position - FVector(0.0, 0.0, 30.0),
        FCollisionObjectQueryParams(ECC_WorldStatic), Query) && Hit.GetActor() == Level.Get();
    if (!bGround || Source.Indices.IsEmpty())
    {
        if (bForce) Shard->Destroy();
        return bForce;
    }
    // Flat on the floor, or leaning on something when it lies that steeply.
    FTransform Pose = Shard->GetActorTransform();
    FVector Up = Pose.TransformVectorNoScale(Shard->GetPieceShape().Normal);
    if ((Up | Hit.ImpactNormal) < 0.0) Up = -Up;
    if ((Up | Hit.ImpactNormal) > 0.8) Pose.SetRotation(FQuat::FindBetweenNormals(Up, Hit.ImpactNormal) * Pose.GetRotation());
    FLitter Litter;
    double Lowest = TNumericLimits<double>::Max();
    Litter.Faces = Source;
    Litter.Edges = Shard->GetEdgeSection();
    for (FVector& P : Litter.Faces.Positions)
    {
        P = Pose.TransformPosition(P);
        Lowest = FMath::Min(Lowest, (P - Hit.ImpactPoint) | Hit.ImpactNormal);
    }
    const FVector Lift = Hit.ImpactNormal * (Random.FRandRange(0.05f, 0.35f) - Lowest);
    for (FVector& P : Litter.Faces.Positions) P += Lift;
    for (FVector& P : Litter.Edges.Positions) P = Pose.TransformPosition(P) + Lift;
    for (FVector& N : Litter.Faces.Normals) N = Pose.TransformVectorNoScale(N);
    for (FVector& N : Litter.Edges.Normals) N = Pose.TransformVectorNoScale(N);
    Litter.Center = Pose.GetLocation() + Lift;
    const auto* Casings = URedFactionCasingLitterSubsystem::Find(this);
    Litter.ExpirySeconds = Now + (Casings ? Casings->GetStaySeconds() : 300.0f);

    UMaterialInterface* Material = Mesh->GetMaterial(0);
    const FIntVector Cell(FMath::FloorToInt32(Litter.Center.X / PileSize), FMath::FloorToInt32(Litter.Center.Y / PileSize), FMath::FloorToInt32(Litter.Center.Z / PileSize));
    FPile* Pile = Piles.FindByPredicate([&](const FPile& Other)
        { return Other.Cell == Cell && Other.Material == Material && Other.Pieces.Num() < LitterPerPile; });
    if (!Pile)
    {
        Pile = &Piles.AddDefaulted_GetRef();
        Pile->Cell = Cell;
        Pile->Material = Material;
    }
    Pile->Pieces.Add(MoveTemp(Litter));
    Pile->bChanged = true;
    Shard->Destroy();
    return true;
}

void URedFactionGlassPhysicsSubsystem::RebuildPile(FPile& Pile)
{
    Pile.bChanged = false;
    if (Pile.Pieces.IsEmpty()) return;
    if (!Pile.Mesh.IsValid()) Pile.Mesh = NewMesh(false);
    if (!Pile.Mesh.IsValid()) return;
    const FVector Origin = Pile.Pieces[0].Center;
    Pile.Mesh->SetWorldLocation(Origin);
    FRedFactionMeshSection Faces, Edges;
    for (const FLitter& Piece : Pile.Pieces)
    {
        Append(Faces, Piece.Faces, Origin);
        Append(Edges, Piece.Edges, Origin);
    }
    FillSection(Pile.Mesh.Get(), 0, Faces, Pile.Material.Get());
    FillSection(Pile.Mesh.Get(), 1, Edges, EdgeMaterial);
}

void URedFactionGlassPhysicsSubsystem::MoveCrumbs(const float DeltaTime, const double Now)
{
    bool bMoved = false;
    const float Step = FMath::Min(DeltaTime, 0.05f);
    ++CrumbFrame;
    for (int32 Index = Crumbs.Num() - 1; Index >= 0; --Index)
    {
        FCrumb& Crumb = Crumbs[Index];
        if (Crumb.ExpirySeconds <= Now) { Crumbs.RemoveAt(Index); bMoved = true; continue; }
        if (Crumb.bResting) continue;
        bMoved = true;
        Crumb.Velocity.Z -= 980.0 * Step;
        Crumb.Velocity *= 1.0 - 0.35 * Step;
        Crumb.Angle += Crumb.Spin * Step;
        const FVector Next = Crumb.Position + Crumb.Velocity * Step;
        // Every other frame looks ahead for two frames.
        FHitResult Hit;
        if ((CrumbFrame + Index) % 2 == 0 && GetWorld()->LineTraceSingleByObjectType(Hit, Crumb.Position, Next + Crumb.Velocity * Step,
                FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(GlassCrumb), true)))
        {
            Crumb.Position = Hit.ImpactPoint + Hit.ImpactNormal * 0.3;
            if (Hit.ImpactNormal.Z > 0.6 && Crumb.Velocity.Size() < 130.0)
            {
                Crumb.bResting = true;
                Crumb.Axis = FVector::CrossProduct(FVector::UpVector, Hit.ImpactNormal).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
                Crumb.Angle = static_cast<float>(FMath::Acos(FMath::Clamp(Hit.ImpactNormal.Z, -1.0, 1.0)));
                continue;
            }
            Crumb.Velocity = Crumb.Velocity.MirrorByVector(Hit.ImpactNormal) * 0.32 + Random.VRand() * 12.0;
            continue;
        }
        Crumb.Position = Next;
        if (Crumb.Velocity.Z < -4000.0) Crumb.ExpirySeconds = Now;
    }
    if (!bMoved) return;
    if (Crumbs.IsEmpty() || !EdgeMaterial)
    {
        if (CrumbMesh.IsValid()) CrumbMesh->ClearAllMeshSections();
        return;
    }
    if (!CrumbMesh.IsValid()) CrumbMesh = NewMesh(false);
    if (!CrumbMesh.IsValid()) return;
    const FVector Origin = Crumbs[0].Position;
    CrumbMesh->SetWorldLocation(Origin);
    TArray<FVector> Positions, Normals;
    TArray<FVector2D> UVs;
    TArray<int32> Indices;
    for (const FCrumb& Crumb : Crumbs)
    {
        const FQuat Turn(Crumb.Axis, Crumb.Angle);
        const FVector Normal = Turn.GetUpVector();
        for (int32 Side = 0; Side < 2; ++Side)
        {
            const int32 Base = Positions.Num();
            for (int32 C = 0; C < 3; ++C)
            {
                Positions.Add(Crumb.Position - Origin + Turn.RotateVector(Crumb.Corners[C]));
                Normals.Add(Side == 0 ? Normal : -Normal);
                UVs.Add(Crumb.UV);
            }
            Indices.Append(Side == 0 ? TArray<int32>{Base, Base + 1, Base + 2} : TArray<int32>{Base, Base + 2, Base + 1});
        }
    }
    CrumbMesh->CreateMeshSection_LinearColor(0, Positions, Indices, Normals, UVs, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
    CrumbMesh->SetMaterial(0, EdgeMaterial);
}

// Steps on broken glass can be heard.
void URedFactionGlassPhysicsSubsystem::Crunch(const double Now)
{
    if (Now < NextCrunchSeconds || Piles.IsEmpty()) return;
    for (TActorIterator<ARedFactionBrowserCharacter> It(GetWorld()); It; ++It)
    {
        if (!It->IsLocallyControlled() || !It->IsPlayerControlled() || It->IsCombatDead()) continue;
        const FVector Foot = It->GetActorLocation() - FVector(0.0, 0.0, It->GetSimpleCollisionHalfHeight());
        if (FVector::Distance(Foot, LastCrunch) < 85.0 || FMath::Abs(It->GetVelocity().Z) > 80.0) return;
        for (const FPile& Pile : Piles)
            for (const FLitter& Piece : Pile.Pieces)
                if (FVector::DistSquared(Piece.Center, Foot) < FMath::Square(38.0))
                {
                    LastCrunch = Foot;
                    NextCrunchSeconds = Now + 0.28;
                    PlaySound(TEXT("Glass Drop"), Foot, 0.3f);
                    return;
                }
        return;
    }
}

void URedFactionGlassPhysicsSubsystem::RemoveInside(const TArray<FVector>& Origins, const float Radius)
{
    const auto Inside = [&](const FVector& P)
        { return Origins.ContainsByPredicate([&](const FVector& Origin) { return FVector::DistSquared(P, Origin) < FMath::Square(double(Radius)); }); };
    for (FPile& Pile : Piles) if (Pile.Pieces.RemoveAll([&](const FLitter& Piece) { return Inside(Piece.Center); }) > 0) Pile.bChanged = true;
    // The wall that held these is gone.
    const double Now = GetWorld()->GetTimeSeconds();
    for (FPane& Pane : Panes)
        for (FRedFactionGlassPiece& Piece : Pane.Pieces)
            if (Piece.bStanding && Inside(Pane.Shape.ToWorld(Piece.Center))) Piece.FallTime = Now;
}

void URedFactionGlassPhysicsSubsystem::Tick(const float DeltaTime)
{
    Super::Tick(DeltaTime);
    if (Panes.IsEmpty() && Piles.IsEmpty() && Bodies.IsEmpty() && Crumbs.IsEmpty() && Launches.IsEmpty()) return;
    if (LevelChanged() || !IsEnabled(this)) { Clear(); return; }
    if (Level.IsValid() && Level->IsImportedWorldPaused()) return;
    const double Now = GetWorld()->GetTimeSeconds();

    SpawnBudget = BodiesPerFrame;
    TouchByCharacters(DeltaTime);
    for (int32 Index = Panes.Num() - 1; Index >= 0; --Index)
    {
        FPane& Pane = Panes[Index];
        DropPieces(Pane, Now);
        if (!Pane.bChanged) continue;
        RebuildPane(Pane);
        if (!Pane.Pieces.ContainsByPredicate([](const auto& Piece) { return Piece.bStanding; })) Panes.RemoveAt(Index);
    }
    TArray<FShatter> Ready = MoveTemp(Shatters);
    Shatters.Reset();
    for (const FShatter& Entry : Ready) Shatter(Entry);
    int32 Spawned = 0;
    for (; Spawned < Launches.Num() && Spawned < BodiesPerFrame; ++Spawned)
    {
        const FLaunch& Entry = Launches[Spawned];
        if (Bodies.Num() >= MaximumBodies || !SpawnBody(Entry))
            Scatter(Entry.Shape, Entry.Shape.ToWorld(Entry.Piece.Center) + Entry.Offset, Entry.Velocity, Entry.Piece.Area, 4);
    }
    Launches.RemoveAt(0, Spawned);
    UpdateBodies(Now);
    MoveCrumbs(DeltaTime, Now);
    Crunch(Now);

    if (Now < NextUpdateSeconds) return;
    NextUpdateSeconds = Now + 0.15;
    int32 Excess = NumLitter() - MaximumLitter;
    for (FPile& Pile : Piles)
    {
        int32 Expired = 0;
        while (Expired < Pile.Pieces.Num() && (Pile.Pieces[Expired].ExpirySeconds <= Now || Expired < Excess)) ++Expired;
        if (Expired == 0) continue;
        Excess -= Expired;
        Pile.Pieces.RemoveAt(0, Expired);
        Pile.bChanged = true;
    }
    for (FPile& Pile : Piles) if (Pile.bChanged) RebuildPile(Pile);
    Piles.RemoveAll([](const FPile& Pile)
    {
        if (!Pile.Pieces.IsEmpty()) return false;
        if (Pile.Mesh.IsValid()) Pile.Mesh->DestroyComponent();
        return true;
    });
}
