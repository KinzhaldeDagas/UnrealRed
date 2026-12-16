#include "RedFactionMaterialPhysics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
    const FRedFactionMaterialPhysics MaterialCatalog[] = {
        {ERedFactionMaterialId::Default, TEXT("Default"), 0.5f, 0.5f, 2500.0f, 0.0f, 1.0f},
        {ERedFactionMaterialId::Rock, TEXT("Rock"), 0.5f, 0.5f, 2500.0f, 0.8f, 1.0f},
        {ERedFactionMaterialId::Metal, TEXT("Metal"), 0.6f, 0.1f, 1500.0f, 0.5f, 1.0f},
        {ERedFactionMaterialId::Flesh, TEXT("Flesh"), 0.2f, 0.8f, 800.0f, 0.1f, 1.0f},
        {ERedFactionMaterialId::Water, TEXT("Water"), -0.2f, 0.5f, 1000.0f, 0.0f, 2.0f},
        {ERedFactionMaterialId::Lava, TEXT("Lava"), 0.2f, 1.0f, 2000.0f, 0.5f, 0.5f},
        {ERedFactionMaterialId::Solid, TEXT("Solid"), 0.5f, 0.2f, 750.0f, 0.5f, 1.0f},
        {ERedFactionMaterialId::Sand, TEXT("Sand"), 0.3f, 0.3f, 2000.0f, 0.8f, 0.6f},
        {ERedFactionMaterialId::Ice, TEXT("Ice"), 0.5f, 0.05f, 750.0f, -0.5f, 0.1f},
        {ERedFactionMaterialId::Glass, TEXT("Glass"), 0.5f, 0.2f, 750.0f, 0.5f, 0.8f},
    };
    static_assert(UE_ARRAY_COUNT(MaterialCatalog) == RedFactionMaterialCount);

    struct FMaterialPrefix
    {
        const TCHAR* Prefix;
        ERedFactionMaterialId MaterialId;
    };

    constexpr FMaterialPrefix MaterialPrefixes[] = {
        {TEXT("none"), ERedFactionMaterialId::Default},
        {TEXT("rck"), ERedFactionMaterialId::Rock},
        {TEXT("rch"), ERedFactionMaterialId::Rock},
        {TEXT("mtl"), ERedFactionMaterialId::Metal},
        {TEXT("steel"), ERedFactionMaterialId::Metal},
        {TEXT("fle"), ERedFactionMaterialId::Flesh},
        {TEXT("flesh"), ERedFactionMaterialId::Flesh},
        {TEXT("wtr"), ERedFactionMaterialId::Water},
        {TEXT("lva"), ERedFactionMaterialId::Lava},
        {TEXT("pls"), ERedFactionMaterialId::Solid},
        {TEXT("sld"), ERedFactionMaterialId::Solid},
        {TEXT("cem"), ERedFactionMaterialId::Solid},
        {TEXT("snd"), ERedFactionMaterialId::Sand},
        {TEXT("ice"), ERedFactionMaterialId::Ice},
        {TEXT("gls"), ERedFactionMaterialId::Glass},
    };
}

bool IsRedFactionMaterialIdValid(const ERedFactionMaterialId MaterialId)
{
    return static_cast<uint8>(MaterialId) < RedFactionMaterialCount;
}

const FRedFactionMaterialPhysics& GetRedFactionMaterialPhysics(
    const ERedFactionMaterialId MaterialId)
{
    return MaterialCatalog[
        IsRedFactionMaterialIdValid(MaterialId)
            ? static_cast<uint8>(MaterialId)
            : static_cast<uint8>(ERedFactionMaterialId::Default)];
}

ERedFactionMaterialId ResolveRedFactionMaterialName(const FString& MaterialName)
{
    for (const FRedFactionMaterialPhysics& Material : MaterialCatalog)
    {
        if (MaterialName.Equals(Material.Name.ToString(), ESearchCase::IgnoreCase))
        {
            return Material.MaterialId;
        }
    }
    return ERedFactionMaterialId::Default;
}

ERedFactionMaterialId ResolveRedFactionBitmapMaterialId(const FString& BitmapName)
{
    int32 SeparatorIndex = INDEX_NONE;
    if (!BitmapName.FindChar(TEXT('_'), SeparatorIndex) || SeparatorIndex <= 0)
    {
        return ERedFactionMaterialId::Default;
    }

    const FString Prefix = BitmapName.Left(SeparatorIndex);
    for (const FMaterialPrefix& Entry : MaterialPrefixes)
    {
        if (Prefix.Equals(Entry.Prefix, ESearchCase::IgnoreCase))
        {
            return Entry.MaterialId;
        }
    }
    return ERedFactionMaterialId::Default;
}

float ResolveRedFactionGeomodDebrisSoundSizeFactor(
    const float DebrisRadiusRfUnits)
{
    if (!FMath::IsFinite(DebrisRadiusRfUnits))
    {
        return 0.0f;
    }
    return FMath::Min(
        1.0f,
        FMath::Sqrt(FMath::Max(DebrisRadiusRfUnits, 0.0f) / 20.0f));
}

int32 ResolveRedFactionMaterialHitSoundIndex(
    const int32 SoundCount,
    const float SizeFactor)
{
    if (SoundCount <= 0 || !FMath::IsFinite(SizeFactor))
    {
        return INDEX_NONE;
    }

    const float ClampedSizeFactor = FMath::Clamp(SizeFactor, 0.0f, 1.0f);
    return FMath::Clamp(
        FMath::FloorToInt(
            static_cast<float>(SoundCount) * (1.0f - ClampedSizeFactor)),
        0,
        SoundCount - 1);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionMaterialPhysicsContractTest,
    "UnrealRed.UnrealGeo.MaterialPhysics.RetailContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionMaterialPhysicsContractTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);

    struct FExpectedMaterial
    {
        ERedFactionMaterialId MaterialId;
        const TCHAR* Name;
        float Elasticity;
        float Friction;
        float Density;
        float Buoyancy;
        float Traction;
    };
    const FExpectedMaterial ExpectedMaterials[] = {
        {ERedFactionMaterialId::Default, TEXT("Default"), 0.5f, 0.5f, 2500.0f, 0.0f, 1.0f},
        {ERedFactionMaterialId::Rock, TEXT("Rock"), 0.5f, 0.5f, 2500.0f, 0.8f, 1.0f},
        {ERedFactionMaterialId::Metal, TEXT("Metal"), 0.6f, 0.1f, 1500.0f, 0.5f, 1.0f},
        {ERedFactionMaterialId::Flesh, TEXT("Flesh"), 0.2f, 0.8f, 800.0f, 0.1f, 1.0f},
        {ERedFactionMaterialId::Water, TEXT("Water"), -0.2f, 0.5f, 1000.0f, 0.0f, 2.0f},
        {ERedFactionMaterialId::Lava, TEXT("Lava"), 0.2f, 1.0f, 2000.0f, 0.5f, 0.5f},
        {ERedFactionMaterialId::Solid, TEXT("Solid"), 0.5f, 0.2f, 750.0f, 0.5f, 1.0f},
        {ERedFactionMaterialId::Sand, TEXT("Sand"), 0.3f, 0.3f, 2000.0f, 0.8f, 0.6f},
        {ERedFactionMaterialId::Ice, TEXT("Ice"), 0.5f, 0.05f, 750.0f, -0.5f, 0.1f},
        {ERedFactionMaterialId::Glass, TEXT("Glass"), 0.5f, 0.2f, 750.0f, 0.5f, 0.8f},
    };
    static_assert(UE_ARRAY_COUNT(ExpectedMaterials) == RedFactionMaterialCount);

    for (int32 MaterialIndex = 0; MaterialIndex < RedFactionMaterialCount; ++MaterialIndex)
    {
        const FExpectedMaterial& Expected = ExpectedMaterials[MaterialIndex];
        const FRedFactionMaterialPhysics& Actual =
            GetRedFactionMaterialPhysics(Expected.MaterialId);
        TestEqual(TEXT("Material id remains executable ordered"), static_cast<int32>(Actual.MaterialId), MaterialIndex);
        TestEqual(TEXT("Material name remains executable ordered"), Actual.Name, FName(Expected.Name));
        TestEqual(TEXT("Material elasticity matches retail materials.tbl"), Actual.Elasticity, Expected.Elasticity);
        TestEqual(TEXT("Material friction matches retail materials.tbl"), Actual.Friction, Expected.Friction);
        TestEqual(TEXT("Material density matches retail materials.tbl"), Actual.DensityKilogramsPerCubicMeter, Expected.Density);
        TestEqual(TEXT("Material buoyancy matches retail materials.tbl"), Actual.Buoyancy, Expected.Buoyancy);
        TestEqual(TEXT("Material traction matches retail materials.tbl"), Actual.Traction, Expected.Traction);
    }

    TestEqual(TEXT("Executable id 7 remains Sand"), GetRedFactionMaterialPhysics(ERedFactionMaterialId::Sand).Name, FName(TEXT("Sand")));
    TestEqual(TEXT("Executable id 8 remains Ice"), GetRedFactionMaterialPhysics(ERedFactionMaterialId::Ice).Name, FName(TEXT("Ice")));
    TestEqual(TEXT("Executable id 9 remains Glass"), GetRedFactionMaterialPhysics(ERedFactionMaterialId::Glass).Name, FName(TEXT("Glass")));
    TestEqual(TEXT("Unknown direct names use Default"), ResolveRedFactionMaterialName(TEXT("wood")), ERedFactionMaterialId::Default);
    TestEqual(TEXT("Direct names are case insensitive"), ResolveRedFactionMaterialName(TEXT("gLaSs")), ERedFactionMaterialId::Glass);
    TestEqual(TEXT("Rock bitmap prefixes resolve exactly"), ResolveRedFactionBitmapMaterialId(TEXT("RCK_wall01.tga")), ERedFactionMaterialId::Rock);
    TestEqual(TEXT("Long Metal prefix resolves exactly"), ResolveRedFactionBitmapMaterialId(TEXT("steel_panel.tga")), ERedFactionMaterialId::Metal);
    TestEqual(TEXT("Sand bitmap prefix keeps executable id 7"), ResolveRedFactionBitmapMaterialId(TEXT("snd_floor.tga")), ERedFactionMaterialId::Sand);
    TestEqual(TEXT("Glass bitmap prefix keeps executable id 9"), ResolveRedFactionBitmapMaterialId(TEXT("gls_window.tga")), ERedFactionMaterialId::Glass);
    TestEqual(TEXT("A missing underscore follows RF's Default fallback"), ResolveRedFactionBitmapMaterialId(TEXT("rck01.tga")), ERedFactionMaterialId::Default);
    TestEqual(TEXT("An unmatched prefix follows RF's Default fallback"), ResolveRedFactionBitmapMaterialId(TEXT("wood_wall.tga")), ERedFactionMaterialId::Default);

    TestTrue(TEXT("Five-RF-unit debris produces size factor 0.5"), FMath::IsNearlyEqual(ResolveRedFactionGeomodDebrisSoundSizeFactor(5.0f), 0.5f));
    TestEqual(TEXT("Large debris selects the first sound"), ResolveRedFactionMaterialHitSoundIndex(3, 1.0f), 0);
    TestEqual(TEXT("Mid-size debris selects the second sound"), ResolveRedFactionMaterialHitSoundIndex(3, 0.5f), 1);
    TestEqual(TEXT("Small debris selects the final sound"), ResolveRedFactionMaterialHitSoundIndex(3, 0.0f), 2);
    TestEqual(TEXT("An empty sound vector returns INDEX_NONE"), ResolveRedFactionMaterialHitSoundIndex(0, 0.5f), INDEX_NONE);
    return !HasAnyErrors();
}
#endif
