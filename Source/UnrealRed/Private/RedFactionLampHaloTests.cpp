#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionLampHalo.h"
#include "RedFactionModelAmbience.h"
#include "RedFactionRealLevelTestFixture.h"
#include "Components/MeshComponent.h"
#include "EngineUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLampHaloTablesTest, "UnrealRed.Graphics.LampHaloTables",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLampHaloTablesTest::RunTest(const FString& Parameters)
{
    FRedFactionTableDocument Effects, Clutter;
    FString Error;
    TestTrue(TEXT("The effects fixture parses"), URedFactionImportLibrary::ParseTableText(TEXT("effects.tbl"),
        TEXT("#Glares\n$Name: \"Mine\"\n$Light Color: {255, 255, 128}\n$Corona Bitmap: \"corona.tga\"\n\t$Cone Angle: 90.0\n")
        TEXT("\t$Intensity: 0.5\n\t$Radius Distance Factor: 0.8\n\t$Radius Scale Factor: 2.0\n\t$Diminish Distance: -0.1\n")
        TEXT("$Volumetric Bitmap: \"beam.tga\"\n\t$Volumetric Height: 2.0\n\t$Volumetric Length: 7.5\n$Name: \"Plain\"\n#End\n"),
        Effects, Error));
    TMap<FString, FRedFactionLampHaloDefinition> Halos;
    FRedFactionLampHaloDefinition::ParseEffects(Effects, Halos);
    const FRedFactionLampHaloDefinition* Halo = Halos.Find(TEXT("mine"));
    if (!TestEqual(TEXT("Both halos are read"), Halos.Num(), 2) || !TestNotNull(TEXT("Halos are found by name"), Halo)) return false;
    TestEqual(TEXT("The cone is kept as half an angle"), Halo->HalfConeDegrees, 45.0f);
    TestEqual(TEXT("The corona picture is read"), Halo->CoronaTexture, FString(TEXT("corona.tga")));
    TestEqual(TEXT("The beam length is read"), Halo->BeamLength, 7.5f);

    TestEqual(TEXT("A near halo in the middle of the view has its full intensity"), Halo->CoronaOpacity(20.0f, 0.0f, 1.0f), 1.0f);
    TestEqual(TEXT("Halos fade with distance"), Halo->CoronaOpacity(80.0f, 0.0f, 1.0f), 0.25f, 0.001f);
    TestEqual(TEXT("Halos end ten degrees outside the cone"), Halo->CoronaOpacity(20.0f, 55.0f, 1.0f), 0.0f, 0.001f);
    TestEqual(TEXT("The radius follows the distance"), Halo->CoronaRadiusMetres(4.0f, 0.0f, 1.0f), 3.4f, 0.001f);
    TestEqual(TEXT("A beam is invisible when looking into the lamp"), Halo->BeamOpacity(0.0f), 0.0f);
    TestEqual(TEXT("A beam is solid from the side"), Halo->BeamOpacity(90.0f), 1.0f);

    TestTrue(TEXT("The clutter fixture parses"), URedFactionImportLibrary::ParseTableText(TEXT("clutter.tbl"),
        TEXT("#Clutter\n$Class Name: \"Bar\"\n$Glare: \"Red\"\n$Skin: \"a\" (\"a.tga\")\n+Glare: \"Cool\"\n$Skin: \"b\" (\"b.tga\")\n")
        TEXT("$Class Name: \"Crate\"\n#End\n"), Clutter, Error));
    TMap<FString, FRedFactionLampHaloClass> Classes;
    FRedFactionLampHaloClass::ParseClutter(Clutter, Classes);
    const FRedFactionLampHaloClass* Bar = Classes.Find(TEXT("bar"));
    if (!TestEqual(TEXT("Only lamps are kept"), Classes.Num(), 1) || !TestNotNull(TEXT("Lamps are found by class"), Bar)) return false;
    TestEqual(TEXT("A lamp without a skin uses its own halo"), Bar->Select(INDEX_NONE), FString(TEXT("Red")));
    TestEqual(TEXT("A skin can bring another halo"), Bar->Select(0), FString(TEXT("Cool")));
    TestEqual(TEXT("A skin without a halo keeps the lamp's"), Bar->Select(1), FString(TEXT("Red")));

    // Two halves of a lamp make one glow in the colour of its light; a wall makes none.
    FRedFactionMeshSection Panel;
    Panel.TextureName = TEXT("mtl_airceilinglite01.tga");
    Panel.Positions = {FVector(0, 0, 300), FVector(100, 0, 300), FVector(100, 40, 300), FVector(0, 40, 300)};
    Panel.Normals.Init(FVector::DownVector, 4);
    Panel.Indices = {0, 1, 2, 0, 2, 3};
    FRedFactionMeshSection Wall = Panel;
    Wall.TextureName = TEXT("cem_bunker01.tga");
    FRedFactionLevelLight Bulb;
    Bulb.Position = FVector(50, 20, 250);
    Bulb.Color = FColor(255, 0, 0);
    Bulb.bEnabled = true;
    const TArray<FRedFactionSurfaceLamp> Painted = FRedFactionSurfaceLamp::Find({Panel, Wall}, {Bulb});
    if (TestEqual(TEXT("A painted lamp glows once"), Painted.Num(), 1))
    {
        TestTrue(TEXT("The glow sits in the middle of the lamp"), Painted[0].Center.Equals(FVector(50, 20, 300), 0.5));
        TestTrue(TEXT("The glow has the colour of the light"), Painted[0].Color.R > 0.9f && Painted[0].Color.G < 0.1f);
    }

    for (const TCHAR* Name : {TEXT("mtl_airceilinglite01.tga"), TEXT("MTL_neonlite01.tga"), TEXT("minelight01.tga")})
        TestTrue(FString::Printf(TEXT("%s is a lamp"), Name), IsRedFactionLampTextureName(Name));
    for (const TCHAR* Name : {TEXT("elite_face.tga"), TEXT("satellite01.tga"), TEXT("litedebris01.tga"), TEXT("cem_bunker01.tga"), TEXT("")})
        TestFalse(FString::Printf(TEXT("'%s' is no lamp"), Name), IsRedFactionLampTextureName(Name));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionModelAmbienceTest, "UnrealRed.Graphics.ModelAmbience",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionModelAmbienceTest::RunTest(const FString& Parameters)
{
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error)) { AddError(Error); return false; }
    auto* Pipelines = Fixture.Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    const auto CountLit = [&Fixture](int32& OutCharacters)
    {
        int32 Lit = 0;
        OutCharacters = 0;
        for (TActorIterator<AActor> It(Fixture.World); It; ++It)
        {
            const UMeshComponent* Mesh = It->FindComponentByClass<UMeshComponent>();
            if (!Mesh || It->IsA<ARedFactionImportedLevelActor>()) continue;
            const TArray<float>& Data = Mesh->GetCustomPrimitiveData().Data;
            if (Data.Num() < 3 || Data[0] + Data[1] + Data[2] <= 0.001f) continue;
            ++Lit;
            if (It->IsA<ARedFactionBrowserCharacter>()) ++OutCharacters;
        }
        return Lit;
    };
    const auto Tick = [&Fixture](const int32 Frames)
    {
        for (int32 Frame = 0; Frame < Frames; ++Frame)
        {
            ++GFrameCounter;
            Fixture.World->Tick(LEVELTICK_All, 0.1f);
        }
    };

    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    Tick(12);
    int32 Characters = 0;
    TestTrue(TEXT("Models receive the light around them in the Unreal look"), CountLit(Characters) > 10);
    TestTrue(TEXT("Characters receive it too"), Characters > 0);
    const auto* Halos = Fixture.World->GetSubsystem<URedFactionLampHaloSubsystem>();
    TestTrue(TEXT("The lamps of the mine have halos"), Halos && Halos->NumLamps() > 0);

    // A new body or a dropped weapon has light in the first frame it is drawn.
    AActor* Known = nullptr;
    for (TActorIterator<ARedFactionBrowserCharacter> It(Fixture.World); It && !Known; ++It) Known = *It;
    if (Known)
    {
        auto* Newcomer = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(
            Known->GetActorLocation(), FRotator::ZeroRotator);
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, 0.001f);
        const TArray<float> Data = Newcomer->FindComponentByClass<UMeshComponent>()->GetCustomPrimitiveData().Data;
        TestTrue(TEXT("A new model is lit at once"), Data.Num() >= 3 && Data[0] + Data[1] + Data[2] > 0.001f);
        Newcomer->Destroy();
    }

    Pipelines->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Tick(4);
    TestEqual(TEXT("The Original look gets no added light"), CountLit(Characters), 0);
    return true;
}
#endif
