#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionRealLevelTestFixture.h"
#include "RedFactionRoomReflection.h"
#include "RedFactionSurfaceDetail.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace RedFactionSurfaceDetailTests
{
    constexpr int32 Side = 64;

    TArray<uint8> Paint(TFunctionRef<FColor(int32, int32)> Pixel)
    {
        TArray<uint8> Bytes;
        for (int32 Y = 0; Y < Side; ++Y)
            for (int32 X = 0; X < Side; ++X)
            {
                const FColor Color = Pixel(X, Y);
                Bytes.Append({Color.B, Color.G, Color.R, 255});
            }
        return Bytes;
    }

    uint8 At(const TArray<uint8>& Bytes, const int32 X, const int32 Y, const int32 Channel) { return Bytes[(Y * Side + X) * 4 + Channel]; }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionSurfaceDetailTest, "UnrealRed.Graphics.SurfaceDetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSurfaceDetailTest::RunTest(const FString& Parameters)
{
    using namespace RedFactionSurfaceDetailTests;
    constexpr int32 Blue = 0, Green = 1, Red = 2;
    for (const TCHAR* Name : {TEXT("gun.tga"), TEXT("Ultorgun1st_01A.tga"), TEXT("rkt_rfl_01.tga"), TEXT("aslt_bullet.tga")})
        TestTrue(FString::Printf(TEXT("%s is weapon metal"), Name), IsRedFactionWeaponMetalTextureName(Name));
    for (const TCHAR* Name : {TEXT("hand1st.tga"), TEXT("envirohand.tga"), TEXT("suithand01.tga"), TEXT("screen.tga"), TEXT("gren_light01.tga"), TEXT("")})
        TestFalse(FString::Printf(TEXT("'%s' is no weapon metal"), Name), IsRedFactionWeaponMetalTextureName(Name));
    for (const TCHAR* Name : {TEXT("rkt_rfl_01.tga"), TEXT("handgrenade2.tga"), TEXT("shouldercannon1.tga")})
        TestTrue(FString::Printf(TEXT("%s is worn weapon metal"), Name),
            IsRedFactionWornWeaponTextureName(Name) && IsRedFactionWeaponMetalTextureName(Name));
    TestFalse(TEXT("A rifle is kept clean"), IsRedFactionWornWeaponTextureName(TEXT("gun.tga")));
    TestTrue(TEXT("Bathroom tiles are tiles"), IsRedFactionTileTextureName(TEXT("SLD_bathroom_floor01.tga")));
    TestFalse(TEXT("Bare rock is not"), IsRedFactionTileTextureName(TEXT("rck_comflr01.tga")));

    // Joints sink whether they are painted darker or lighter than the tile.
    for (const uint8 Joint : {uint8(70), uint8(190)})
    {
        FRedFactionSurfaceDetail Tile;
        TestTrue(TEXT("Tiles are read"), BuildRedFactionTileDetail(Side, Side,
            Paint([Joint](const int32 X, const int32 Y) { return X % 32 == 16 || Y % 32 == 16 ? FColor(Joint, Joint, Joint) : FColor(128, 128, 128); }), Tile));
        TestTrue(TEXT("A joint lies deep"), At(Tile.Properties, 16, 2, Blue) < 90);
        TestTrue(TEXT("The tile stays level"), FMath::Abs(At(Tile.Properties, 0, 0, Blue) - 128) <= 2);
        TestTrue(TEXT("A joint is rougher than the tile"), At(Tile.Properties, 16, 2, Red) > At(Tile.Properties, 0, 0, Red) + 60);
        TestTrue(TEXT("The left wall of a joint falls to the right"), At(Tile.Normal, 15, 2, Red) > 150);
        TestTrue(TEXT("The right wall rises"), At(Tile.Normal, 17, 2, Red) < 105);
        TestEqual(TEXT("Tiles are no metal"), int32(At(Tile.Properties, 0, 0, Green)), 0);
    }
    FRedFactionSurfaceDetail Plain;
    BuildRedFactionTileDetail(Side, Side, Paint([](int32, int32) { return FColor(128, 128, 128); }), Plain);
    TestTrue(TEXT("A plain picture has no joints"), At(Plain.Properties, 16, 16, Blue) >= 126 && At(Plain.Normal, 16, 16, Blue) >= 254);

    const TArray<uint8> Gun = Paint([](const int32 X, int32) { return X < 32 ? FColor(110, 112, 115) : FColor(200, 180, 20); });
    FRedFactionSurfaceDetail Metal;
    TestTrue(TEXT("Guns are read"), BuildRedFactionMetalDetail(Side, Side, Gun, Metal));
    TestTrue(TEXT("Grey is steel"), At(Metal.Properties, 10, 10, Green) > 180);
    TestEqual(TEXT("A coloured mark is paint"), int32(At(Metal.Properties, 50, 10, Green)), 0);
    TestTrue(TEXT("Gun steel is satin and no mirror"), At(Metal.Properties, 10, 10, Red) > 115 && At(Metal.Properties, 10, 10, Red) < 170);
    TestTrue(TEXT("Guns keep their picture"), Metal.Color.IsEmpty());

    const TArray<uint8> Launcher = Paint([](int32, int32) { return FColor(120, 160, 50); });
    FRedFactionSurfaceDetail Worn;
    TestTrue(TEXT("Launchers are read"), BuildRedFactionWornDetail(Side, Side, Launcher, Worn));
    int64 Before = 0, After = 0;
    int32 Smoothest = 255, Darkest = 255, Brightest = 0;
    for (int32 Index = 0; Index < Side * Side; ++Index)
    {
        Before += Launcher[Index * 4 + Green];
        After += Worn.Color[Index * 4 + Green];
        Smoothest = FMath::Min<int32>(Smoothest, Worn.Properties[Index * 4 + Red]);
        Darkest = FMath::Min<int32>(Darkest, Worn.Color[Index * 4 + Green]);
        Brightest = FMath::Max<int32>(Brightest, Worn.Color[Index * 4 + Green]);
    }
    TestTrue(TEXT("Old paint is darker"), After < Before * 9 / 10);
    TestTrue(TEXT("It is dull everywhere"), Smoothest >= 175);
    TestTrue(TEXT("Dirt is patchy"), Brightest - Darkest > 40);

    TestTrue(TEXT("Doors are metal"), ClassifyRedFactionWorldSurface(TEXT("MTL_3piecedoor01.tga")) == ERedFactionWorldSurface::Metal);
    TestTrue(TEXT("Bunkers are concrete"), ClassifyRedFactionWorldSurface(TEXT("cem_bunker01.tga")) == ERedFactionWorldSurface::Concrete);
    TestTrue(TEXT("Offices are panels"), ClassifyRedFactionWorldSurface(TEXT("sld_admin_wall001.tga")) == ERedFactionWorldSurface::Panel);
    for (const TCHAR* Name : {TEXT("mtl_airceilinglite01.tga"), TEXT("sld_eosposter01.tga"), TEXT("rck_brown01.tga"), TEXT("gun.tga"), TEXT("")})
        TestTrue(FString::Printf(TEXT("'%s' is left alone"), Name), ClassifyRedFactionWorldSurface(Name) == ERedFactionWorldSurface::None);
    // Steel with a dark seam on the left; rust and yellow paint on the right.
    const TArray<uint8> Wall = Paint([](const int32 X, const int32 Y)
    {
        if (X < 32) return X == 16 ? FColor(40, 40, 40) : FColor(130, 130, 132);
        return Y < 32 ? FColor(120, 62, 30) : FColor(200, 170, 20);
    });
    FRedFactionSurfaceDetail World;
    TestTrue(TEXT("Walls are read"), BuildRedFactionWorldDetail(ERedFactionWorldSurface::Metal, Side, Side, Wall, World));
    TestTrue(TEXT("Clean steel is partly metal"), At(World.Properties, 6, 10, Green) > 40);
    TestTrue(TEXT("Rust is not"), At(World.Properties, 48, 16, Green) < 10);
    TestTrue(TEXT("Nor is paint"), At(World.Properties, 48, 48, Green) < 10);
    TestTrue(TEXT("Rust is rougher than steel"), At(World.Properties, 48, 16, Red) > At(World.Properties, 6, 10, Red) + 40);
    TestTrue(TEXT("The seam lies deep and is dirty"),
        At(World.Properties, 16, 10, Blue) < 100 && At(World.Properties, 16, 10, Red) > At(World.Properties, 6, 10, Red) + 30);
    TestTrue(TEXT("Its walls slope into it"), At(World.Normal, 15, 10, Red) > 150 && At(World.Normal, 17, 10, Red) < 105);
    TestTrue(TEXT("The plate is flat"), FMath::Abs(At(World.Normal, 6, 10, Red) - 128) < 8);
    TestTrue(TEXT("The picture is kept"), World.Color.IsEmpty());
    BuildRedFactionWorldDetail(ERedFactionWorldSurface::Concrete, Side, Side, Wall, World);
    TestEqual(TEXT("Concrete is no metal"), int32(At(World.Properties, 6, 10, Green)), 0);
    TestFalse(TEXT("Other surfaces are refused"), BuildRedFactionWorldDetail(ERedFactionWorldSurface::None, Side, Side, Wall, World));

    // Two rocks painted with the same stones, one boldly and one faintly.
    const auto Slope = [](const float Contrast)
    {
        TArray<uint8> Rock;
        for (int32 Y = 0; Y < Side; ++Y)
            for (int32 X = 0; X < Side; ++X)
            {
                const float Wave = FMath::Sin(X * UE_TWO_PI * 4 / Side) * FMath::Sin(Y * UE_TWO_PI * 4 / Side);
                const uint8 Grey = static_cast<uint8>(120 + Contrast * Wave);
                Rock.Append({Grey, Grey, Grey, 255});
            }
        FRedFactionSurfaceDetail Detail;
        if (!BuildRedFactionRockDetail(Side, Side, Rock, Detail)) return -1.0f;
        float Sum = 0.0f;
        for (int32 Index = 0; Index < Side * Side; ++Index)
            Sum += FMath::Abs(Detail.Normal[Index * 4 + 2] - 128) + FMath::Abs(Detail.Normal[Index * 4 + 1] - 128);
        return Sum / (Side * Side);
    };
    TestTrue(TEXT("Rock has relief"), Slope(90.0f) > 30.0f);
    TestTrue(TEXT("Pale rock has nearly as much"), Slope(20.0f) > 0.8f * Slope(90.0f));
    TestTrue(TEXT("A plain picture stays flat"), Slope(0.0f) < 1.5f);

    TestFalse(TEXT("Odd sizes are refused"), BuildRedFactionTileDetail(4, 4, Launcher, Worn));
    TestFalse(TEXT("Short data is refused"), BuildRedFactionMetalDetail(Side, Side, TConstArrayView<uint8>(Launcher.GetData(), 100), Worn));

    TestFalse(TEXT("The room is not pictured every frame"), URedFactionRoomReflectionSubsystem::IsDue(0.1, 1000.0));
    TestTrue(TEXT("It is after a few steps"), URedFactionRoomReflectionSubsystem::IsDue(0.6, 200.0));
    TestTrue(TEXT("And now and then when standing"), URedFactionRoomReflectionSubsystem::IsDue(3.1, 0.0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionWeaponMetalMaterialTest, "UnrealRed.Graphics.WeaponMetalMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponMetalMaterialTest::RunTest(const FString& Parameters)
{
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error, false)) { AddError(Error); return false; }
    auto* Pipelines = Fixture.Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    const auto Make = [&Fixture](const TCHAR* Texture)
    {
        FRedFactionMeshSection Section;
        Section.TextureName = Texture;
        Section.Positions = {FVector::ZeroVector, FVector(10, 0, 0), FVector(0, 10, 0)};
        Section.Normals = {FVector::UpVector, FVector::UpVector, FVector::UpVector};
        Section.UV0 = {FVector2D::ZeroVector, FVector2D(1, 0), FVector2D(0, 1)};
        Section.Indices = {0, 1, 2};
        UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Fixture.World);
        FString BuildError;
        if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(Fixture.World, Mesh, {Section}, false, BuildError)) return static_cast<UMaterialInstanceDynamic*>(nullptr);
        return Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
    };
    const auto Value = [](const UMaterialInstanceDynamic* Material, const TCHAR* Name)
    {
        float Result = -1.0f;
        if (Material) Material->GetScalarParameterValue(FName(Name), Result);
        return Result;
    };
    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    const bool bWasEnabled = URedFactionGraphicsPipelineSubsystem::IsPBREnabledFor(ERedFactionGraphicsPipeline::Unreal);
    Pipelines->SetPBREnabled(true);
    const TCHAR* const Reflection = TEXT("PreviewMetalReflectionStrength");
    UMaterialInstanceDynamic* Gun = Make(TEXT("gun.tga"));
    UMaterialInstanceDynamic* Launcher = Make(TEXT("rkt_rfl_01.tga"));
    UMaterialInstanceDynamic* Hand = Make(TEXT("hand1st.tga"));
    if (!TestNotNull(TEXT("A gun has its own material"), Gun) || !TestNotNull(TEXT("So has a launcher"), Launcher)) return false;
    TestEqual(TEXT("A gun reflects the room"), Value(Gun, Reflection), 1.0f);
    TestTrue(TEXT("A dirty launcher hardly does"), Value(Launcher, Reflection) > 0.0f && Value(Launcher, Reflection) < 0.5f);
    TestEqual(TEXT("A hand does not"), FMath::Max(0.0f, Value(Hand, Reflection)), 0.0f);
    TestEqual(TEXT("The launcher shows its worn picture"), Value(Launcher, TEXT("PreviewTextureCrossfade")), 0.0f);

    Pipelines->SetPBREnabled(false);
    TestEqual(TEXT("The PBR switch reaches a gun in hand"), Value(Gun, Reflection), 0.0f);
    TestEqual(TEXT("And its surface"), Value(Gun, TEXT("PreviewPBREnabled")), 0.0f);
    TestEqual(TEXT("The launcher is clean again"), Value(Launcher, TEXT("PreviewTextureCrossfade")), 1.0f);
    Pipelines->SetPBREnabled(true);
    TestEqual(TEXT("Switching back restores it"), Value(Gun, Reflection), 1.0f);

    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    TestTrue(TEXT("The Original look has no steel"), Value(Make(TEXT("gun.tga")), Reflection) <= 0.0f);
    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    Pipelines->SetPBREnabled(bWasEnabled);
    return true;
}
#endif
