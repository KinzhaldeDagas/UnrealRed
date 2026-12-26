#include "RedFactionSurfaceDetail.h"

#include "RedFactionLevelOverlay.h"
#include "Async/ParallelFor.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Misc/Paths.h"

namespace RedFactionSurfaceDetailPrivate
{
    bool Contains(TConstArrayView<const TCHAR*> Names, const FString& TextureName)
    {
        const FString Name = FPaths::GetBaseFilename(TextureName);
        return Names.ContainsByPredicate([&Name](const TCHAR* Entry) { return Name.Equals(Entry, ESearchCase::IgnoreCase); });
    }

    struct FPicture
    {
        int32 Width = 0;
        int32 Height = 0;
        TArray<float> Values;

        FPicture(const int32 InWidth, const int32 InHeight) : Width(InWidth), Height(InHeight) { Values.SetNumZeroed(Width * Height); }
        float& At(const int32 X, const int32 Y) { return Values[Y * Width + X]; }
        // RF pictures repeat.
        float Get(const int32 X, const int32 Y) const
        {
            return Values[((Y % Height + Height) % Height) * Width + (X % Width + Width) % Width];
        }
    };

    bool IsUsable(const int32 Width, const int32 Height, TConstArrayView<uint8> Bgra)
    {
        return Width >= 8 && Height >= 8 && Width <= 4096 && Height <= 4096 && Bgra.Num() >= Width * Height * 4;
    }

    FPicture Brightness(const int32 Width, const int32 Height, TConstArrayView<uint8> Bgra)
    {
        FPicture Result(Width, Height);
        for (int32 Index = 0; Index < Result.Values.Num(); ++Index)
        {
            const uint8* Pixel = Bgra.GetData() + Index * 4;
            Result.Values[Index] = (0.114f * Pixel[0] + 0.587f * Pixel[1] + 0.299f * Pixel[2]) / 255.0f;
        }
        return Result;
    }

    FPicture Soften(const FPicture& Source)
    {
        FPicture Result(Source.Width, Source.Height);
        for (int32 Y = 0; Y < Source.Height; ++Y)
            for (int32 X = 0; X < Source.Width; ++X)
            {
                float Sum = 0.0f;
                for (int32 DY = -1; DY <= 1; ++DY)
                    for (int32 DX = -1; DX <= 1; ++DX) Sum += Source.Get(X + DX, Y + DY) * (DX == 0 ? 2.0f : 1.0f) * (DY == 0 ? 2.0f : 1.0f);
                Result.At(X, Y) = Sum / 16.0f;
            }
        return Result;
    }

    // The average around each texel, in time that does not depend on the reach.
    FPicture Average(const FPicture& Source, const int32 Reach)
    {
        FPicture Across(Source.Width, Source.Height), Result(Source.Width, Source.Height);
        const float Share = 1.0f / (2 * Reach + 1);
        for (int32 Y = 0; Y < Source.Height; ++Y)
        {
            float Sum = 0.0f;
            for (int32 X = -Reach; X <= Reach; ++X) Sum += Source.Get(X, Y);
            for (int32 X = 0; X < Source.Width; ++X)
            {
                Across.At(X, Y) = Sum * Share;
                Sum += Source.Get(X + Reach + 1, Y) - Source.Get(X - Reach, Y);
            }
        }
        for (int32 X = 0; X < Source.Width; ++X)
        {
            float Sum = 0.0f;
            for (int32 Y = -Reach; Y <= Reach; ++Y) Sum += Across.Get(X, Y);
            for (int32 Y = 0; Y < Source.Height; ++Y)
            {
                Result.At(X, Y) = Sum * Share;
                Sum += Across.Get(X, Y + Reach + 1) - Across.Get(X, Y - Reach);
            }
        }
        return Result;
    }

    // How strongly each texel belongs to a long straight line that is darker
    // or lighter than both of its sides. Veins, stains and edges are neither.
    FPicture Joints(const FPicture& Source)
    {
        FPicture Result(Source.Width, Source.Height);
        const int32 Size = FMath::Min(Source.Width, Source.Height);
        const int32 Reach = FMath::Clamp(Size / 24, 3, 24);
        const int32 Side = FMath::Clamp(Size / 64, 2, 16);
        static const FIntPoint Directions[] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
        for (const FIntPoint& Along : Directions)
        {
            FPicture Line(Source.Width, Source.Height);
            for (int32 Y = 0; Y < Source.Height; ++Y)
                for (int32 X = 0; X < Source.Width; ++X)
                {
                    float Sum = 0.0f;
                    for (int32 Step = -Reach; Step <= Reach; ++Step) Sum += Source.Get(X + Along.X * Step, Y + Along.Y * Step);
                    Line.At(X, Y) = Sum / (2 * Reach + 1);
                }
            const FIntPoint Across(-Along.Y, Along.X);
            for (int32 Y = 0; Y < Source.Height; ++Y)
                for (int32 X = 0; X < Source.Width; ++X)
                    for (int32 Distance = Side; Distance <= Side * 2; Distance += Side)
                    {
                        const float Here = Line.Get(X, Y);
                        const float A = Here - Line.Get(X + Across.X * Distance, Y + Across.Y * Distance);
                        const float B = Here - Line.Get(X - Across.X * Distance, Y - Across.Y * Distance);
                        if (A * B > 0.0f) Result.At(X, Y) = FMath::Max(Result.At(X, Y), FMath::Min(FMath::Abs(A), FMath::Abs(B)));
                    }
        }
        return Result;
    }

    // Repeating cloudy noise from 0 to 1.
    float Clouds(const float U, const float V, const int32 Cells)
    {
        const auto Corner = [Cells](const int32 X, const int32 Y)
        {
            uint32 Hash = static_cast<uint32>((X % Cells + Cells) % Cells) * 374761393u +
                static_cast<uint32>((Y % Cells + Cells) % Cells) * 668265263u + static_cast<uint32>(Cells) * 69069u;
            Hash = (Hash ^ (Hash >> 13)) * 1274126177u;
            return static_cast<float>((Hash ^ (Hash >> 16)) & 0xffffu) / 65535.0f;
        };
        const float X = U * Cells, Y = V * Cells;
        const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
        const float FX = FMath::SmoothStep(0.0f, 1.0f, X - X0), FY = FMath::SmoothStep(0.0f, 1.0f, Y - Y0);
        return FMath::Lerp(FMath::Lerp(Corner(X0, Y0), Corner(X0 + 1, Y0), FX), FMath::Lerp(Corner(X0, Y0 + 1), Corner(X0 + 1, Y0 + 1), FX), FY);
    }

    uint8 ToByte(const float Value) { return static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Value, 0.0f, 1.0f) * 255.0f)); }

    void WriteNormals(const FPicture& Relief, const float Steepness, TArray<uint8>& Out)
    {
        Out.SetNumUninitialized(Relief.Values.Num() * 4);
        for (int32 Y = 0; Y < Relief.Height; ++Y)
            for (int32 X = 0; X < Relief.Width; ++X)
            {
                const FVector3f Normal = FVector3f(
                    -Steepness * 0.5f * (Relief.Get(X + 1, Y) - Relief.Get(X - 1, Y)),
                    -Steepness * 0.5f * (Relief.Get(X, Y + 1) - Relief.Get(X, Y - 1)), 1.0f).GetSafeNormal();
                uint8* Texel = Out.GetData() + (Y * Relief.Width + X) * 4;
                Texel[0] = ToByte(Normal.Z * 0.5f + 0.5f);
                Texel[1] = ToByte(Normal.Y * 0.5f + 0.5f);
                Texel[2] = ToByte(Normal.X * 0.5f + 0.5f);
                Texel[3] = 255;
            }
    }
}

bool IsRedFactionTileTextureName(const FString& TextureName)
{
    static const TCHAR* const Names[] = {
        TEXT("cem_blutiles01"), TEXT("cem_darktile01"), TEXT("cem_tile01_burnt"), TEXT("cem_tile02_burnt"),
        TEXT("cem_cinderblock01"), TEXT("mtl_merc_floor01"), TEXT("mtl_merc_floor02"), TEXT("mtl_ss_floor01"),
        TEXT("rck_castlebrick01"), TEXT("rck_castlebrick02"), TEXT("rck_stainedbrick01"), TEXT("rck_tilebrwn01"),
        TEXT("sld_adminfloor02"), TEXT("sld_adminfloor03"), TEXT("sld_adminfloor04"), TEXT("sld_adminfloor05"),
        TEXT("sld_adminfloor06"), TEXT("sld_bathroom_floor01"), TEXT("sld_bathroom_wall01"), TEXT("sld_bathroom_wall02"),
        TEXT("sld_dm17floor01"), TEXT("sld_dm17floor02"), TEXT("sld_dm17floor03"), TEXT("sld_dm17floor04"),
        TEXT("sld_marbleblkdiamond"), TEXT("sld_marbletan02_diamond"), TEXT("sld_med_floor05"), TEXT("sld_medfloor01"),
        TEXT("sld_medfloor02"), TEXT("sld_medfloor03"), TEXT("sld_medfloor04"), TEXT("sld_roof_tiles01")};
    return RedFactionSurfaceDetailPrivate::Contains(Names, TextureName);
}

bool IsRedFactionWeaponMetalTextureName(const FString& TextureName)
{
    static const TCHAR* const Names[] = {
        TEXT("aslt_bullet"), TEXT("aslt_rfl_01"), TEXT("aslt_rfl_02"), TEXT("assault_rifle_third"), TEXT("assaultclip1"),
        TEXT("assaultrifle2_3rd"), TEXT("assaultrifle2a"), TEXT("assaultrifle2b"), TEXT("fcanister1"), TEXT("flamethrower1"),
        TEXT("flamethrower2"), TEXT("flamethrower_3rd"), TEXT("gun"), TEXT("handgrenade1"), TEXT("handgrenade2"),
        TEXT("handgrenade_3rd"), TEXT("hgun1"), TEXT("hgun1a"), TEXT("hmgun_3rd"), TEXT("jeepgun1"), TEXT("machinep1"),
        TEXT("machinep2"), TEXT("machinep_3rd"), TEXT("railrifle1"), TEXT("railrifle1a"), TEXT("railrifle_3rd"),
        TEXT("railround1"), TEXT("remotecharge_3rd"), TEXT("riotshield1"), TEXT("riotshield2"), TEXT("riotshield_3rd"),
        TEXT("riotstick_3rd"), TEXT("riotstick_p01"), TEXT("riotstick_p02"), TEXT("riotstick_p03"), TEXT("riotstick_p04"),
        TEXT("rkt_rfl_01"), TEXT("rmt_det"), TEXT("rmt_explosive"), TEXT("rocket_rifle_3p"), TEXT("scope"),
        TEXT("shotgun2"), TEXT("shotgun2a"), TEXT("shotgun2_3rd"), TEXT("shouldercannon1"), TEXT("shouldercannon2"),
        TEXT("shouldercannon_3rd"), TEXT("sniper_3rd"), TEXT("sniper_bullet"), TEXT("sniperclip1"), TEXT("ultorgun1st_01"),
        TEXT("ultorgun1st_01a"), TEXT("ultorgun1st_shell"), TEXT("ultorgun_parts01")};
    return RedFactionSurfaceDetailPrivate::Contains(Names, TextureName);
}

bool IsRedFactionWornWeaponTextureName(const FString& TextureName)
{
    static const TCHAR* const Names[] = {
        TEXT("handgrenade1"), TEXT("handgrenade2"), TEXT("handgrenade_3rd"), TEXT("rkt_rfl_01"), TEXT("rocket_rifle_3p"),
        TEXT("shouldercannon1"), TEXT("shouldercannon2"), TEXT("shouldercannon_3rd")};
    return RedFactionSurfaceDetailPrivate::Contains(Names, TextureName);
}

bool BuildRedFactionTileDetail(
    const int32 Width, const int32 Height, const TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail)
{
    using namespace RedFactionSurfaceDetailPrivate;
    if (!IsUsable(Width, Height, Bgra)) return false;
    const FPicture Picture = Brightness(Width, Height, Bgra);
    const FPicture Lines = Joints(Picture);
    // Faint joints are as deep as bold ones, so measure against the picture's own strongest.
    TArray<float> Sorted = Lines.Values;
    Sorted.Sort();
    const float Strongest = Sorted[FMath::FloorToInt32((Sorted.Num() - 1) * 0.985f)];
    FPicture Depth(Width, Height);
    if (Strongest > 0.008f)
        for (int32 Index = 0; Index < Depth.Values.Num(); ++Index)
            Depth.Values[Index] = FMath::SmoothStep(0.30f, 0.85f, Lines.Values[Index] / Strongest);
    Depth = Soften(Depth);

    const FPicture Grain = Soften(Picture);
    FPicture Relief(Width, Height);
    OutDetail.Properties.SetNumUninitialized(Width * Height * 4);
    for (int32 Index = 0; Index < Relief.Values.Num(); ++Index)
    {
        const float Joint = Depth.Values[Index];
        Relief.Values[Index] = 0.35f * Grain.Values[Index] - Joint;
        uint8* Texel = OutDetail.Properties.GetData() + Index * 4;
        Texel[0] = ToByte(0.5f - 0.5f * Joint);
        Texel[1] = 0;
        Texel[2] = ToByte(FMath::Lerp(0.30f, 0.90f, Joint));
        Texel[3] = 255;
    }
    WriteNormals(Relief, 2.6f, OutDetail.Normal);
    return true;
}

bool BuildRedFactionMetalDetail(
    const int32 Width, const int32 Height, const TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail)
{
    using namespace RedFactionSurfaceDetailPrivate;
    if (!IsUsable(Width, Height, Bgra)) return false;
    const FPicture Relief = Soften(Brightness(Width, Height, Bgra));
    OutDetail.Properties.SetNumUninitialized(Width * Height * 4);
    for (int32 Index = 0; Index < Relief.Values.Num(); ++Index)
    {
        const uint8* Pixel = Bgra.GetData() + Index * 4;
        const float High = FMath::Max3(Pixel[0], Pixel[1], Pixel[2]) / 255.0f;
        const float Low = FMath::Min3(Pixel[0], Pixel[1], Pixel[2]) / 255.0f;
        // The colour of nearly black texels is only noise.
        const float Colour = (High - Low) / FMath::Max(High, 0.25f);
        const float Paint = FMath::SmoothStep(0.28f, 0.55f, Colour);
        uint8* Texel = OutDetail.Properties.GetData() + Index * 4;
        Texel[0] = 128;
        Texel[1] = ToByte(0.80f * (1.0f - Paint));
        // Gun steel is blasted and blued: it spreads light wide. Worn, bright
        // edges are a little smoother.
        Texel[2] = ToByte(FMath::Lerp(0.60f - 0.14f * Relief.Values[Index], 0.45f, Paint));
        Texel[3] = 255;
    }
    // The artist painted highlights too, and those are no dents.
    WriteNormals(Relief, 0.9f, OutDetail.Normal);
    return true;
}

ERedFactionWorldSurface ClassifyRedFactionWorldSurface(const FString& TextureName)
{
    const FString Name = FPaths::GetBaseFilename(TextureName).ToLower();
    // Lamps, screens and lettering are pictures of something else.
    for (const TCHAR* Word : {TEXT("lite"), TEXT("light"), TEXT("neon"), TEXT("screen"), TEXT("monitor"), TEXT("sign"),
        TEXT("poster"), TEXT("logo"), TEXT("arrow"), TEXT("keypad"), TEXT("_mip"), TEXT("-mip")})
        if (Name.Contains(Word)) return ERedFactionWorldSurface::None;
    if (Name.StartsWith(TEXT("mtl_")) || Name.StartsWith(TEXT("steel"))) return ERedFactionWorldSurface::Metal;
    if (Name.StartsWith(TEXT("cem_"))) return ERedFactionWorldSurface::Concrete;
    if (Name.StartsWith(TEXT("sld_")) || Name.StartsWith(TEXT("pls_"))) return ERedFactionWorldSurface::Panel;
    return ERedFactionWorldSurface::None;
}

bool BuildRedFactionWorldDetail(const ERedFactionWorldSurface Surface,
    const int32 Width, const int32 Height, const TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail)
{
    using namespace RedFactionSurfaceDetailPrivate;
    if (Surface == ERedFactionWorldSurface::None || !IsUsable(Width, Height, Bgra)) return false;
    const bool bMetal = Surface == ERedFactionWorldSurface::Metal;
    const bool bConcrete = Surface == ERedFactionWorldSurface::Concrete;
    const FPicture Relief = Soften(Brightness(Width, Height, Bgra));
    // Large stains and shading are no shape, so only what stands out nearby counts.
    const FPicture Around = Average(Average(Relief, FMath::Clamp(FMath::Min(Width, Height) / 32, 2, 16)),
        FMath::Clamp(FMath::Min(Width, Height) / 32, 2, 16));
    FPicture Shape(Width, Height);
    OutDetail.Properties.SetNumUninitialized(Width * Height * 4);
    OutDetail.Color.Reset();
    for (int32 Y = 0; Y < Height; ++Y)
        for (int32 X = 0; X < Width; ++X)
        {
            const int32 Index = Y * Width + X;
            const uint8* Pixel = Bgra.GetData() + Index * 4;
            const float Blue = Pixel[0] / 255.0f, Green = Pixel[1] / 255.0f, Red = Pixel[2] / 255.0f;
            const float High = FMath::Max3(Red, Green, Blue), Low = FMath::Min3(Red, Green, Blue);
            const float Colour = (High - Low) / FMath::Max(High, 0.20f);
            const float Rust = bMetal && Red >= Green && Green >= Blue
                ? FMath::SmoothStep(0.25f, 0.50f, Colour) * FMath::SmoothStep(1.15f, 1.40f, Red / FMath::Max(Green, 0.02f)) : 0.0f;
            const float Paint = FMath::SmoothStep(0.18f, 0.42f, Colour) * (1.0f - Rust);
            const float Raised = Relief.Values[Index] - Around.Values[Index];
            // Bold paint is flat however bright it is, and no seam is a cliff.
            const float Bounded = Raised / (1.0f + FMath::Abs(Raised) / 0.10f);
            Shape.Values[Index] = Bounded * (1.0f - 0.7f * Paint);
            // Dirt gathers in seams and corners.
            const float Dirt = FMath::SmoothStep(0.015f, 0.10f, -Raised);
            const float Rubbed = FMath::SmoothStep(0.015f, 0.08f, Raised);
            const float U = (X + 0.5f) / Width, V = (Y + 0.5f) / Height;
            const float Smudge = 0.10f * (0.6f * Clouds(U, V, 5) + 0.4f * Clouds(U, V, 17) - 0.5f);

            float Rough = bConcrete ? 0.86f - 0.06f * Rubbed : 0.64f - 0.10f * Rubbed;
            float Steel = 0.0f;
            if (bMetal)
            {
                Steel = (1.0f - Paint) * (1.0f - Rust) * (1.0f - 0.8f * Dirt);
                Rough = FMath::Lerp(0.60f, 0.52f - 0.10f * Rubbed, Steel);
                Rough = FMath::Lerp(Rough, 0.90f, Rust);
            }
            Rough = FMath::Lerp(Rough + Smudge, 0.90f, 0.75f * Dirt);
            uint8* Texel = OutDetail.Properties.GetData() + Index * 4;
            Texel[0] = ToByte(0.5f + 4.0f * FMath::Min(Shape.Values[Index], 0.0f));
            // Old steel under a film of dirt is only partly a mirror.
            Texel[1] = ToByte(0.30f * Steel);
            Texel[2] = ToByte(Rough);
            Texel[3] = 255;
        }
    WriteNormals(Shape, bMetal ? 10.0f : (bConcrete ? 7.0f : 8.0f), OutDetail.Normal);
    return true;
}

bool BuildRedFactionRockDetail(
    const int32 Width, const int32 Height, const TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail)
{
    using namespace RedFactionSurfaceDetailPrivate;
    if (!IsUsable(Width, Height, Bgra)) return false;
    const FPicture Grit = Soften(Brightness(Width, Height, Bgra));
    const int32 Size = FMath::Min(Width, Height);
    const auto Blur = [](const FPicture& Source, const int32 Reach) { return Average(Average(Source, Reach), Reach); };
    const FPicture Stones = Blur(Grit, FMath::Clamp(Size / 85, 1, 6));
    const FPicture Ledges = Blur(Grit, FMath::Clamp(Size / 28, 2, 18));
    // Patches larger than that are colour, and as shapes they would show how often the picture repeats.
    const FPicture Patches = Blur(Grit, FMath::Clamp(Size / 9, 4, 56));
    FPicture Shape(Width, Height);
    for (int32 Index = 0; Index < Shape.Values.Num(); ++Index)
    {
        Shape.Values[Index] = 0.8f * (Grit.Values[Index] - Stones.Values[Index]) +
            2.0f * (Stones.Values[Index] - Ledges.Values[Index]) +
            2.5f * (Ledges.Values[Index] - Patches.Values[Index]);
    }
    double Slopes = 0.0, Heights = 0.0;
    for (int32 Y = 0; Y < Height; ++Y)
        for (int32 X = 0; X < Width; ++X)
        {
            Slopes += FMath::Square(0.5f * (Shape.Get(X + 1, Y) - Shape.Get(X - 1, Y))) +
                FMath::Square(0.5f * (Shape.Get(X, Y + 1) - Shape.Get(X, Y - 1)));
            Heights += FMath::Square(Shape.Get(X, Y));
        }
    // The usual slope of bare rock. A picture with next to nothing in it stays nearly flat.
    constexpr float UsualSlope = 0.50f;
    const float Steepness = FMath::Min(UsualSlope / FMath::Max(FMath::Sqrt(Slopes / Shape.Values.Num()), 1.e-4), 40.0f);
    const float Deviation = FMath::Max(FMath::Sqrt(Heights / Shape.Values.Num()), 0.01);
    OutDetail.Properties.SetNumUninitialized(Width * Height * 4);
    OutDetail.Color.Reset();
    for (int32 Index = 0; Index < Shape.Values.Num(); ++Index)
    {
        uint8* Texel = OutDetail.Properties.GetData() + Index * 4;
        Texel[0] = ToByte(0.5f + 0.2f * Shape.Values[Index] / Deviation);
        Texel[1] = 0;
        Texel[2] = ToByte(0.97f);
        Texel[3] = 255;
    }
    WriteNormals(Shape, Steepness, OutDetail.Normal);
    return true;
}

bool BuildRedFactionWornDetail(
    const int32 Width, const int32 Height, const TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail)
{
    using namespace RedFactionSurfaceDetailPrivate;
    if (!IsUsable(Width, Height, Bgra)) return false;
    const FPicture Sharp = Brightness(Width, Height, Bgra);
    const FPicture Relief = Soften(Sharp);
    FPicture Around = Relief;
    for (int32 Pass = 0; Pass < 10; ++Pass) Around = Soften(Around);
    OutDetail.Properties.SetNumUninitialized(Width * Height * 4);
    OutDetail.Color.SetNumUninitialized(Width * Height * 4);
    for (int32 Y = 0; Y < Height; ++Y)
        for (int32 X = 0; X < Width; ++X)
        {
            const int32 Index = Y * Width + X;
            const float U = (X + 0.5f) / Width, V = (Y + 0.5f) / Height;
            const float Broad = 0.6f * Clouds(U, V, 5) + 0.4f * Clouds(U, V, 13);
            const float Fine = 0.5f * Clouds(U, V, 37) + 0.5f * Clouds(U, V, 83);
            // Dirt gathers beside raised parts, and paint rubs off on them.
            const float Raised = Relief.Values[Index] - Around.Values[Index];
            const float Grime = FMath::Clamp(FMath::SmoothStep(0.42f, 0.66f, 0.70f * Broad + 0.30f * Fine) * 0.80f +
                FMath::SmoothStep(0.015f, 0.09f, -Raised) * 0.7f, 0.0f, 1.0f);
            const float Bare = FMath::SmoothStep(0.03f, 0.10f, Raised) * FMath::SmoothStep(0.46f, 0.58f, Fine);
            const float Rust = FMath::SmoothStep(0.56f, 0.70f, 0.5f * Clouds(U + 0.31f, V + 0.17f, 7) + 0.5f * Fine);
            const float Dust = 0.22f * FMath::SmoothStep(0.52f, 0.70f, 0.6f * Clouds(U, V, 9) + 0.4f * Fine);

            const uint8* Pixel = Bgra.GetData() + Index * 4;
            FLinearColor Color(Pixel[2] / 255.0f, Pixel[1] / 255.0f, Pixel[0] / 255.0f);
            const float Grey = Sharp.Values[Index];
            // Old paint fades, and its glints are gone.
            Color = FMath::Lerp(Color, FLinearColor(Grey, Grey, Grey), 0.30f) * (0.84f - 0.26f * Grey);
            Color = FMath::Lerp(Color, FLinearColor(0.40f, 0.35f, 0.27f) * (0.25f + 0.75f * Grey), Dust);
            Color = FMath::Lerp(Color, FLinearColor(0.32f, 0.19f, 0.11f) * (0.35f + 0.65f * Grey), Rust * 0.65f);
            // Grime is only ever darker than what it covers.
            Color = FMath::Lerp(Color, FLinearColor(Color.R * 0.36f, Color.G * 0.31f, Color.B * 0.26f), Grime * 0.85f);
            Color = FMath::Lerp(Color, FLinearColor(0.46f, 0.44f, 0.41f), Bare * 0.75f * (1.0f - 0.6f * Grime));
            uint8* Out = OutDetail.Color.GetData() + Index * 4;
            Out[0] = ToByte(Color.B);
            Out[1] = ToByte(Color.G);
            Out[2] = ToByte(Color.R);
            Out[3] = Pixel[3];

            uint8* Texel = OutDetail.Properties.GetData() + Index * 4;
            Texel[0] = 128;
            Texel[1] = ToByte(0.45f * Bare * (1.0f - Grime));
            Texel[2] = ToByte(FMath::Lerp(0.95f, 0.70f, Bare));
            Texel[3] = 255;
        }
    WriteNormals(Relief, 1.1f, OutDetail.Normal);
    return true;
}

bool BuildRedFactionSandbagDetail(const bool bTop,
    const int32 Width, const int32 Height, const TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail)
{
    using namespace RedFactionSurfaceDetailPrivate;
    if (!IsUsable(Width, Height, Bgra)) return false;
    // The cloth takes its colour from the lit parts of the original picture.
    FVector3f Cloth(0.0f);
    float Share = 0.0f;
    for (int32 Index = 0; Index < Width * Height; ++Index)
    {
        const uint8* Pixel = Bgra.GetData() + Index * 4;
        const FVector3f Color(Pixel[2] / 255.0f, Pixel[1] / 255.0f, Pixel[0] / 255.0f);
        const float Weight = FMath::SmoothStep(0.45f, 0.65f, Color.GetMax());
        Cloth += Color * Weight;
        Share += Weight;
    }
    Cloth = Share > 1.0f ? Cloth / Share : FVector3f(0.68f, 0.58f, 0.44f);

    constexpr int32 Wide = 1024, High = 512;
    OutDetail.Size = FIntPoint(Wide, High);
    FPicture Relief(Wide, High);
    OutDetail.Properties.SetNumUninitialized(Wide * High * 4);
    OutDetail.Color.SetNumUninitialized(Wide * High * 4);
    // Threads are as thick on every face: the picture spans 1.14 by 0.43 m.
    constexpr int32 Across = 170, Down = 64;
    ParallelFor(High, [&](const int32 Y)
    {
        for (int32 X = 0; X < Wide; ++X)
        {
            const float U = (X + 0.5f) / Wide, V = (Y + 0.5f) / High;
            const FRedFactionSandbagPlace Place = ResolveRedFactionSandbag(FVector2D(U, V), bTop);
            const int32 Bag = Place.Bag, Row = Place.Row;
            const float S = 0.5f + 0.5f * static_cast<float>(Place.Along), T = 0.5f + 0.5f * static_cast<float>(Place.Across);
            const float Along = Bag + S;
            // The shape without the size that every bag has for itself.
            const float Bulge = FMath::Sqrt(FMath::Max(1.0f - FMath::Pow(FMath::Abs(2.0f * S - 1.0f), 4.5f) -
                FMath::Pow(FMath::Abs(2.0f * T - 1.0f), 2.8f), 0.0f));
            const float Own = Clouds(((Bag % 2 + 2) % 2) * 0.5f + 0.13f, Row * 0.5f + 0.21f, 7);

            // Plain weave: warp and weft take turns on top, and no thread is even.
            const float Uneven = 0.35f * (Clouds(U, V, 31) - 0.5f);
            const float WarpPlace = U * Across + Uneven, WeftPlace = V * Down + Uneven;
            const int32 Warp = FMath::FloorToInt32(WarpPlace), Weft = FMath::FloorToInt32(WeftPlace);
            const float WarpRound = FMath::Sin(UE_PI * (WarpPlace - Warp)), WeftRound = FMath::Sin(UE_PI * (WeftPlace - Weft));
            const bool bWarpUp = ((Warp + Weft) & 1) == 0;
            const float Thread = bWarpUp
                ? WarpRound * (0.55f + 0.45f * WeftRound) : WeftRound * (0.55f + 0.45f * WarpRound);
            const float ThreadTone = Clouds(static_cast<float>(bWarpUp ? Warp : Weft) / (bWarpUp ? Across : Down),
                bWarpUp ? 0.3f : 0.7f, bWarpUp ? Across : Down);

            // Folds run in from the tied ends.
            const float ToEnd = FMath::Min(S, 1.0f - S);
            const float Fold = FMath::Sin(T * 34.0f + 5.0f * Clouds(U, V, 9)) * FMath::Exp(-ToEnd * 14.0f);
            // One stitched seam along the lower side.
            const float SeamPlace = (T - (0.70f + 0.02f * FMath::Sin(S * 9.0f + Own * 6.0f))) * (bTop ? 2.0f : 1.0f);
            const float Seam = FMath::Exp(-FMath::Square(SeamPlace / 0.028f)) * FMath::SmoothStep(0.02f, 0.10f, ToEnd);
            const float Stitch = Seam * (FMath::Frac(Along * 26.0f) < 0.55f ? 1.0f : 0.0f);

            Relief.At(X, Y) = 0.55f * Thread + 1.4f * Fold - 1.6f * Seam + 2.4f * Stitch;

            const float Crease = 1.0f - FMath::SmoothStep(0.0f, 0.55f, Bulge);
            const float Dirt = FMath::SmoothStep(0.42f, 0.75f, 0.6f * Clouds(U, V, 6) + 0.4f * Clouds(U, V, 23));
            const float Dust = FMath::SmoothStep(0.45f, 0.05f, T) * 0.10f;
            float Tone = (0.70f + 0.22f * Thread + 0.16f * (ThreadTone - 0.5f)) * (0.80f + 0.55f * Own);
            Tone *= (1.0f - 0.22f * Dirt) * (1.0f - 0.78f * Crease) * (1.0f - 0.30f * Seam + 0.40f * Stitch) *
                (1.0f + 0.10f * FMath::Min(Fold, 0.5f)) + Dust;
            const FVector3f Color = Cloth * FVector3f(1.0f, 1.0f - 0.03f * Dirt, 1.0f - 0.10f * Dirt - 0.05f * Own) * Tone;
            const int32 Index = (Y * Wide + X) * 4;
            OutDetail.Color[Index] = ToByte(Color.Z);
            OutDetail.Color[Index + 1] = ToByte(Color.Y);
            OutDetail.Color[Index + 2] = ToByte(Color.X);
            OutDetail.Color[Index + 3] = 255;
            OutDetail.Properties[Index] = ToByte(0.5f - 0.35f * Crease);
            OutDetail.Properties[Index + 1] = 0;
            OutDetail.Properties[Index + 2] = ToByte(0.93f + 0.05f * Dirt);
            OutDetail.Properties[Index + 3] = 255;
        }
    });
    WriteNormals(Relief, 1.3f, OutDetail.Normal);
    return true;
}

UTextureRenderTargetCube* GetRedFactionRoomReflection()
{
    static TWeakObjectPtr<UTextureRenderTargetCube> Room;
    if (!Room.IsValid())
    {
        UTextureRenderTargetCube* Target = NewObject<UTextureRenderTargetCube>(
            GetTransientPackage(), TEXT("RedFactionRoomReflection"), RF_Transient);
        // Materials of every world share it.
        Target->AddToRoot();
        Target->ClearColor = FLinearColor::Black;
        Target->bAutoGenerateMips = true;
        Target->MipsSamplerFilter = TF_Bilinear;
        Target->Init(128, PF_FloatRGBA);
        Room = Target;
    }
    return Room.Get();
}
