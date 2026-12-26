#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionRealLevelTestFixture.h"
#include "RedFactionImportedMeshActor.h"
#include "ProceduralMeshComponent.h"
#include "EngineUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionLampShadowTest,
    "UnrealRed.Integration.Lighting.LampFixturesCastNoShadow",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLampShadowTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error, false))
    {
        AddError(Error);
        return false;
    }
    int32 Lamps = 0;
    int32 Props = 0;
    for (TActorIterator<ARedFactionImportedMeshActor> It(Fixture.World); It; ++It)
    {
        const UProceduralMeshComponent* Mesh = It->FindComponentByClass<UProceduralMeshComponent>();
        if (!Mesh || Mesh->GetNumSections() == 0)
        {
            continue;
        }
        const FString Name = It->VirtualMeshFileName;
        if (Name.Contains(TEXT("light")))
        {
            ++Lamps;
            TestFalse(*FString::Printf(TEXT("Lamp %s casts no shadow"), *Name), Mesh->CastShadow != 0);
        }
        else
        {
            ++Props;
            TestTrue(*FString::Printf(TEXT("Prop %s still casts a shadow"), *Name), Mesh->CastShadow != 0);
        }
    }
    TestTrue(TEXT("The level has lamp fixtures"), Lamps > 0);
    TestTrue(TEXT("The level has other props"), Props > 0);
    return true;
}
#endif
