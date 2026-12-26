#include "RedFactionGlassPhysics.h"
#include "RedFactionGlassShardActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    // Two triangles, as the level stores a rectangular window.
    TArray<FRedFactionGlassTriangle> MakeWindow(const double Width, const double Height)
    {
        const FVector Corner[4] = {FVector(100, 0, 50), FVector(100, Width, 50), FVector(100, Width, 50 + Height), FVector(100, 0, 50 + Height)};
        const FVector2D Uv[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        const int32 Index[2][3] = {{0, 1, 2}, {0, 2, 3}};
        TArray<FRedFactionGlassTriangle> Result;
        for (const auto& Row : Index)
        {
            FRedFactionGlassTriangle& Triangle = Result.AddDefaulted_GetRef();
            for (int32 C = 0; C < 3; ++C) { Triangle.WorldPositions[C] = Corner[Row[C]]; Triangle.UV0[C] = Uv[Row[C]]; }
            Triangle.TextureName = TEXT("gls_test.tga");
        }
        return Result;
    }
    double AreaOf(const TArray<FRedFactionGlassPiece>& Pieces, const bool bStandingOnly)
    {
        double Sum = 0.0;
        for (const auto& Piece : Pieces) if (!bStandingOnly || Piece.bStanding) Sum += Piece.Area;
        return Sum;
    }
    int32 Drop(TArray<FRedFactionGlassPiece>& Pieces, const double Now)
    {
        int32 Count = 0;
        for (auto& Piece : Pieces) if (Piece.bStanding && Piece.FallTime >= 0.0 && Piece.FallTime <= Now) { Piece.bStanding = false; ++Count; }
        return Count;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionGlassFractureTest, "UnrealRed.Glass.Fracture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGlassFractureTest::RunTest(const FString&)
{
    FRedFactionGlassShape Shape;
    if (!TestTrue(TEXT("A window is one flat pane"), Shape.Build(MakeWindow(200, 150)))) return false;
    TestEqual(TEXT("without the seam of its triangles"), Shape.Regions.Num(), 1);
    TestEqual(TEXT("with its full area"), Shape.Area, 30000.0, 1.0);
    TestTrue(TEXT("and the texture where it was"), Shape.UvAt(Shape.ToPlane(FVector(100, 50, 50))).Equals(FVector2D(0.25, 1.0), 0.001));
    FRedFactionGlassShape Doubled;
    TArray<FRedFactionGlassTriangle> Both = MakeWindow(200, 150);
    for (FRedFactionGlassTriangle Back : MakeWindow(200, 150)) { Swap(Back.WorldPositions[1], Back.WorldPositions[2]); Swap(Back.UV0[1], Back.UV0[2]); Both.Add(Back); }
    TestTrue(TEXT("A pane drawn from both sides counts once"), Doubled.Build(Both) && FMath::IsNearlyEqual(Doubled.Area, 30000.0, 1.0));
    TArray<FRedFactionGlassTriangle> Bent = MakeWindow(200, 150);
    Bent[1].WorldPositions[2].X += 40.0;
    TestFalse(TEXT("Bent glass is no flat pane"), FRedFactionGlassShape().Build(Bent));

    const FVector Hit(100, 70, 130);
    const FVector2D Impact = Shape.ToPlane(Hit);
    for (const int32 Limit : {150, 40, 6})
    {
        TArray<FRedFactionGlassPiece> Pieces, Again;
        RedFactionGlassFracture::Break(Shape, Impact, Limit, 7, Pieces);
        RedFactionGlassFracture::Break(Shape, Impact, Limit, 7, Again);
        const FString Name = FString::Printf(TEXT("limit %d gives %d pieces: "), Limit, Pieces.Num());
        TestTrue(Name + TEXT("within the limit"), Pieces.Num() > 1 && Pieces.Num() <= Limit);
        TestEqual(Name + TEXT("the whole pane is covered once"), AreaOf(Pieces, false), Shape.Area, Shape.Area * 0.01);
        TestTrue(Name + TEXT("the same break looks the same everywhere"), Pieces.Num() == Again.Num() && Pieces.Last().Corners == Again.Last().Corners);
    }

    TArray<FRedFactionGlassPiece> Pieces;
    RedFactionGlassFracture::Break(Shape, Impact, 150, 7, Pieces);
    double Near = 0.0, Far = 0.0;
    int32 NearCount = 0, FarCount = 0;
    for (const auto& Piece : Pieces)
    {
        const double Distance = FVector2D::Distance(Piece.Center, Impact);
        if (Distance < 15.0) { Near += Piece.Area; ++NearCount; }
        if (Distance > 60.0) { Far += Piece.Area; ++FarCount; }
        double Held = Piece.FrameLength;
        for (const auto& Neighbour : Piece.Neighbours) Held += Neighbour.Value;
        TestEqual(TEXT("Every edge touches a neighbour or the frame"), Held, Piece.Perimeter, FMath::Max(1.0, Piece.Perimeter * 0.1));
    }
    TestTrue(TEXT("The pieces are small near the hit and large far from it"), NearCount > 5 && FarCount > 5 && Near / NearCount * 6.0 < Far / FarCount);

    FRandomStream Random(3);
    TArray<FRedFactionGlassPiece> Pistol = Pieces, Rocket = Pieces;
    RedFactionGlassFracture::Strike(Pistol, Impact, RedFactionGlassFracture::ForceOf(1100.0f, false), 0.0, Random);
    Drop(Pistol, 1.0);
    RedFactionGlassFracture::Strike(Rocket, Impact, RedFactionGlassFracture::ForceOf(3200.0f, true), 0.0, Random);
    Drop(Rocket, 1.0);
    TestTrue(TEXT("A pistol leaves a hole in a cracked pane"), AreaOf(Pistol, true) > Shape.Area * 0.85 && AreaOf(Pistol, true) < Shape.Area * 0.999);
    TestTrue(TEXT("A blast takes most of it"), AreaOf(Rocket, true) < Shape.Area * 0.5);
    for (int32 Shot = 0; Shot < 5; ++Shot) RedFactionGlassFracture::Strike(Pistol, Impact, 1.0f, 2.0, Random);
    const double Before = AreaOf(Pistol, true);
    Drop(Pistol, 3.0);
    TestTrue(TEXT("More shots loosen more"), AreaOf(Pistol, true) < Before - 100.0);

    // Take the whole frame away: nothing can stay up.
    TArray<FRedFactionGlassPiece> Loose = Pieces;
    for (auto& Piece : Loose) if (Piece.FrameLength > 1.0) Piece.bStanding = false;
    RedFactionGlassFracture::UpdateSupport(Loose, Shape.Area, 0.0, Random);
    Drop(Loose, 1.0);
    TestEqual(TEXT("Pieces that nothing holds fall"), AreaOf(Loose, true), 0.0, 1.0);
    TArray<FRedFactionGlassPiece> Whole = Pieces;
    RedFactionGlassFracture::UpdateSupport(Whole, Shape.Area, 0.0, Random);
    TestEqual(TEXT("A cracked pane alone stays up"), Drop(Whole, 100.0), 0);
    return true;
}
#endif
