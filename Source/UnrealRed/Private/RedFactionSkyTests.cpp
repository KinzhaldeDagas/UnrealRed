#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionRealLevelTestFixture.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/HitResult.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionSky.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionSkyMomentsTest,
    "UnrealRed.Graphics.Sky.Moments",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSkyMomentsTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    const auto KindOf = [](const TCHAR* Texture)
    {
        TArray<FRedFactionMeshSection> Sky;
        Sky.AddDefaulted_GetRef().TextureName = Texture;
        return FRedFactionSky::ResolveKind(Sky);
    };
    TestTrue(TEXT("A sandstorm is a Martian day"), KindOf(TEXT("Sandstorm_side.tga")) == ERedFactionSkyKind::MarsDay);
    TestTrue(TEXT("The tower's red sky is dusk"), KindOf(TEXT("sky_towersky.tga")) == ERedFactionSkyKind::MarsDusk);
    TestTrue(TEXT("Stars without air are space"), KindOf(TEXT("starbox1.tga")) == ERedFactionSkyKind::Space);
    TestTrue(TEXT("No sky picture, no real sky"), KindOf(TEXT("rck_red.tga")) == ERedFactionSkyKind::None);

    const ERedFactionSkyKind Mars = ERedFactionSkyKind::MarsDay;
    const FRedFactionSkyMoment Noon = FRedFactionSky::Resolve(Mars, 12.0f);
    const FRedFactionSkyMoment Dusk = FRedFactionSky::Resolve(Mars, 17.6f);
    const FRedFactionSkyMoment Night = FRedFactionSky::Resolve(Mars, 23.0f);
    TestTrue(TEXT("The sun stands high at noon"), Noon.ToSun.Z > 0.7 && !Noon.bMoonlight);
    TestTrue(TEXT("Night has moonlight and stars"), Night.bMoonlight && Night.Stars > 0.9f && Noon.Stars < 0.01f);
    TestTrue(TEXT("Light falls from noon over dusk to night"),
        Noon.Illuminance > Dusk.Illuminance && Dusk.Illuminance > Night.Illuminance && Night.Illuminance > 0.0f);
    TestTrue(TEXT("Painted light gives way most at night"),
        Night.PaintedShare < Noon.PaintedShare && Noon.PaintedShare < 0.5f && Night.PaintedShare > 0.0f);
    TestTrue(TEXT("A day is a circle"), FRedFactionSky::Resolve(Mars, 36.0f).ToSun.Equals(Noon.ToSun, 0.001));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionSkyRetailTest,
    "UnrealRed.Integration.Sky.Retail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSkyRetailTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("ctf01.rfl"), Error, false))
    {
        AddError(Error);
        return false;
    }
    const ARedFactionImportedLevelActor* Level = Fixture.Level;
    const TArray<FRedFactionMeshSection>& Sections = Level->ImportedMeshSections;
    const TSet<int32> Outdoors = FRedFactionSky::ResolveOutdoorRooms(Sections);
    TestTrue(TEXT("CTF01 has rooms under the sky"), Outdoors.Num() > 0);
    TestTrue(TEXT("CTF01 keeps rooms indoors"), Outdoors.Num() < Level->ImportedLevel.Rooms.Num());
    const TArray<FVector4> Rim = FRedFactionSky::ResolveRim(Sections);
    TestTrue(TEXT("Dust lies along the rim, within its budget"), Rim.Num() > 0 && Rim.Num() <= 160);
    TestTrue(TEXT("CTF01 loads its sky room"), Level->ImportedLevel.Rooms.ContainsByPredicate(
        [](const FRedFactionRoomGeometry& Room) { return Room.bSkyRoom; }));

    // A shot straight up through the open sky leaves nothing behind.
    // The collision of a level is built beside the game, so wait for it.
    int32 Tried = 0, Sky = 0;
    const double Deadline = FPlatformTime::Seconds() + 20.0;
    while (Tried == 0 && FPlatformTime::Seconds() < Deadline)
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, 0.02f);
        for (const FRedFactionMeshSection& Section : Sections)
        {
            if (!Section.bShowSky || Section.Indices.Num() < 3) continue;
            const FVector Center = Level->GetActorTransform().TransformPosition((Section.Positions[Section.Indices[0]] +
                Section.Positions[Section.Indices[1]] + Section.Positions[Section.Indices[2]]) / 3.0);
            const FVector Normal = Section.Normals.IsEmpty() ? FVector::DownVector : Section.Normals[0];
            // Which way a retail sky face looks does not matter to a shot from below.
            FHitResult Hit;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(SkyTest), true);
            Query.bReturnFaceIndex = true;
            UProceduralMeshComponent* Mesh = Level->ProceduralMeshComponent;
            if (!Mesh->LineTraceComponent(Hit, Center + Normal * 20.0, Center - Normal * 20.0, Query) &&
                !Mesh->LineTraceComponent(Hit, Center - Normal * 20.0, Center + Normal * 20.0, Query)) continue;
            ++Tried;
            Sky += Level->IsSkyImpact(Hit) ? 1 : 0;
        }
    }
    AddInfo(FString::Printf(TEXT("Sky faces hit %d, known as sky %d"), Tried, Sky));
    TestTrue(TEXT("Sky faces stop traces at all"), Tried > 0);
    TestEqual(TEXT("Every sky face that stops a trace is known as sky"), Sky, Tried);
    return true;
}
#endif
