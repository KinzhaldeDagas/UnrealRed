#include "RedFactionWeaponMonitor.h"

#include "Misc/AutomationTest.h"

namespace RedFactionWeaponMonitor
{
    float ResolveCorpseTemperature(const double SecondsSinceDeath)
    {
        return BodyTemperature * static_cast<float>(
            1.0 - FMath::Clamp(SecondsSinceDeath / CorpseCoolingSeconds, 0.0, 1.0));
    }

    float ResolveHeat(const FTransform& View, const FVector& Center, const float Radius, const float Temperature)
    {
        const FVector Offset = Center - View.GetLocation();
        if (FVector::DotProduct(Offset.GetSafeNormal(), View.GetUnitAxis(EAxis::X)) < MinimumViewCosine)
        {
            return -1.0f;
        }
        const float Distance = FMath::Max(static_cast<float>(Offset.Size()) - Radius, 0.1f);
        return Distance < RangeCentimeters
            ? Temperature * (1.0f - Distance / RangeCentimeters)
            : -1.0f;
    }

    FColor ResolveHeatColor(const float Heat)
    {
        const FColor Cold(75, 0, 200);
        const FColor Hot(255, 16, 16);
        const auto Blend = [](const FColor& From, const FColor& To, const float Alpha)
        {
            const auto Channel = [Alpha](const uint8 A, const uint8 B)
            {
                return static_cast<uint8>(FMath::Clamp(A + static_cast<int32>((B - A) * Alpha), 0, 255));
            };
            return FColor(Channel(From.R, To.R), Channel(From.G, To.G), Channel(From.B, To.B));
        };
        if (Heat > 100.0f)
        {
            return Blend(Hot, FColor::White, (Heat - 100.0f) / 30.0f);
        }
        if (Heat > 20.0f)
        {
            return Blend(Cold, Hot, (Heat - 20.0f) / 80.0f);
        }
        return Heat > 0.0f ? Blend(FColor::Black, Cold, Heat / 20.0f) : FColor::Black;
    }

    int32 Render(const FTransform& View, const int32 Width, const int32 Height,
        const TConstArrayView<FTarget> Targets, TArray<FColor>& OutPixels)
    {
        constexpr double NearPlane = 10.0;
        OutPixels.Init(FColor::Black, Width * Height);
        // Reciprocal depth; larger is nearer.
        TArray<double> Depth;
        Depth.Init(0.0, Width * Height);
        const double Focal = 0.5 * Width /
            FMath::Tan(FMath::DegreesToRadians(0.5 * HorizontalFieldOfViewDegrees));
        int32 DrawnCount = 0;

        for (const FTarget& Target : Targets)
        {
            const float Heat = ResolveHeat(View, Target.Center, Target.Radius, Target.Temperature);
            if (Heat < 0.0f)
            {
                continue;
            }
            ++DrawnCount;
            const FColor Color = ResolveHeatColor(Heat);
            for (int32 Index = 0; Index + 2 < Target.Indices.Num(); Index += 3)
            {
                FVector Source[3];
                for (int32 Corner = 0; Corner < 3; ++Corner)
                {
                    Source[Corner] = View.InverseTransformPositionNoScale(
                        Target.Vertices[Target.Indices[Index + Corner]]);
                }

                // Clip against the near plane; the result has at most four corners.
                TArray<FVector, TInlineAllocator<4>> Clipped;
                for (int32 Corner = 0; Corner < 3; ++Corner)
                {
                    const FVector& A = Source[Corner];
                    const FVector& B = Source[(Corner + 1) % 3];
                    if (A.X >= NearPlane)
                    {
                        Clipped.Add(A);
                    }
                    if ((A.X >= NearPlane) != (B.X >= NearPlane))
                    {
                        Clipped.Add(FMath::Lerp(A, B, (NearPlane - A.X) / (B.X - A.X)));
                    }
                }

                TArray<FVector, TInlineAllocator<4>> Screen;
                for (const FVector& Point : Clipped)
                {
                    Screen.Emplace(
                        0.5 * Width + Focal * Point.Y / Point.X,
                        0.5 * Height - Focal * Point.Z / Point.X,
                        1.0 / Point.X);
                }

                for (int32 Fan = 1; Fan + 1 < Screen.Num(); ++Fan)
                {
                    const FVector& A = Screen[0];
                    const FVector& B = Screen[Fan];
                    const FVector& C = Screen[Fan + 1];
                    const double Area = (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
                    if (FMath::IsNearlyZero(Area))
                    {
                        continue;
                    }
                    const int32 MinX = FMath::Max(FMath::FloorToInt32(FMath::Min3(A.X, B.X, C.X)), 0);
                    const int32 MaxX = FMath::Min(FMath::CeilToInt32(FMath::Max3(A.X, B.X, C.X)), Width - 1);
                    const int32 MinY = FMath::Max(FMath::FloorToInt32(FMath::Min3(A.Y, B.Y, C.Y)), 0);
                    const int32 MaxY = FMath::Min(FMath::CeilToInt32(FMath::Max3(A.Y, B.Y, C.Y)), Height - 1);
                    for (int32 Y = MinY; Y <= MaxY; ++Y)
                    {
                        for (int32 X = MinX; X <= MaxX; ++X)
                        {
                            const double Px = X + 0.5;
                            const double Py = Y + 0.5;
                            const double Wa = ((B.X - Px) * (C.Y - Py) - (B.Y - Py) * (C.X - Px)) / Area;
                            const double Wb = ((C.X - Px) * (A.Y - Py) - (C.Y - Py) * (A.X - Px)) / Area;
                            const double Wc = 1.0 - Wa - Wb;
                            if (Wa < 0.0 || Wb < 0.0 || Wc < 0.0)
                            {
                                continue;
                            }
                            const double InverseDepth = Wa * A.Z + Wb * B.Z + Wc * C.Z;
                            const int32 Pixel = Y * Width + X;
                            if (InverseDepth > Depth[Pixel])
                            {
                                Depth[Pixel] = InverseDepth;
                                OutPixels[Pixel] = Color;
                            }
                        }
                    }
                }
            }
        }

        // interlace64x64.tga is opaque black on every second row, clear between.
        if (DrawnCount > 0)
        {
            for (int32 Y = 1; Y < Height; Y += 2)
            {
                for (int32 X = 0; X < Width; ++X)
                {
                    OutPixels[Y * Width + X] = FColor::Black;
                }
            }
        }
        return DrawnCount;
    }
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponMonitorImageTest,
    "UnrealRed.Weapon.InfraredMonitorImage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponMonitorImageTest::RunTest(const FString& Parameters)
{
    using namespace RedFactionWeaponMonitor;
    const FTransform View = FTransform::Identity;
    TArray<FColor> Pixels;

    TestEqual(TEXT("An empty view draws no target"), Render(View, 64, 48, {}, Pixels), 0);
    TestEqual(TEXT("The launcher screen is 64x48"), Pixels.Num(), 64 * 48);
    TestFalse(TEXT("An empty screen is entirely black, never the white placeholder"),
        Pixels.ContainsByPredicate([](const FColor& Pixel) { return Pixel != FColor::Black; }));

    FTarget Body;
    Body.Center = FVector(400.0, 0.0, 0.0);
    Body.Radius = 50.0f;
    Body.Vertices = {FVector(400.0, -50.0, -50.0), FVector(400.0, 50.0, -50.0), FVector(400.0, 0.0, 50.0)};
    Body.Indices = {0, 1, 2};
    TestEqual(TEXT("A body ahead is drawn"), Render(View, 64, 48, {Body}, Pixels), 1);
    const float Heat = 90.0f * (1.0f - 350.0f / 1300.0f);
    TestEqual(TEXT("The silhouette carries its range-attenuated heat colour"),
        Pixels[24 * 64 + 32], ResolveHeatColor(Heat));
    TestEqual(TEXT("Scanlines darken alternate rows"), Pixels[25 * 64 + 32], FColor::Black);
    TestEqual(TEXT("Background stays black"), Pixels[0], FColor::Black);

    TestTrue(TEXT("Targets behind the view are skipped"),
        ResolveHeat(View, FVector(-400.0, 0.0, 0.0), 0.0f, 90.0f) < 0.0f);
    TestTrue(TEXT("Targets past thirteen meters are skipped"),
        ResolveHeat(View, FVector(1301.0, 0.0, 0.0), 0.0f, 90.0f) < 0.0f);
    TestEqual(TEXT("A fresh corpse is at body temperature"), ResolveCorpseTemperature(0.0), 90.0f);
    TestEqual(TEXT("A corpse is half as warm after 250 seconds"), ResolveCorpseTemperature(250.0), 45.0f);
    TestEqual(TEXT("A corpse is cold after 500 seconds"), ResolveCorpseTemperature(900.0), 0.0f);
    TestEqual(TEXT("Twenty degrees is pure cold violet"), ResolveHeatColor(20.0f), FColor(75, 0, 200));
    TestEqual(TEXT("One hundred degrees is pure hot red"), ResolveHeatColor(100.0f), FColor(255, 16, 16));
    TestEqual(TEXT("Heat saturates to white"), ResolveHeatColor(130.0f), FColor::White);
    return true;
}

#endif
