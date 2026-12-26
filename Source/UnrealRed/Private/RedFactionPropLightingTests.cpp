#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionRealLevelTestFixture.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionWeaponPickupActor.h"
#include "ProceduralMeshComponent.h"
#include "EngineUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionOriginalPropLightingTest,
    "UnrealRed.Integration.Lighting.OriginalLightsPickupsAndProps",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionOriginalPropLightingTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("dm02.rfl"), Error, false))
    {
        AddError(Error);
        return false;
    }
    auto* Graphics = Fixture.World->GetGameInstance()
        ->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    Fixture.Level->DispatchBeginPlay();
    for (TActorIterator<ARedFactionImportedMeshActor> It(Fixture.World); It; ++It)
    {
        It->DispatchBeginPlay();
    }
    for (TActorIterator<ARedFactionWeaponPickupActor> It(Fixture.World); It; ++It)
    {
        It->DispatchBeginPlay();
    }

    // Counts pickups and props whose vertex colours differ from plain white.
    const auto CountShaded = [&Fixture](int32& Pickups, int32& Props)
    {
        Pickups = Props = 0;
        for (TActorIterator<AActor> It(Fixture.World); It; ++It)
        {
            const bool bPickup = It->IsA<ARedFactionWeaponPickupActor>();
            if (!bPickup && !It->IsA<ARedFactionImportedMeshActor>()) continue;
            UProceduralMeshComponent* Mesh = It->FindComponentByClass<UProceduralMeshComponent>();
            bool bShaded = false;
            for (int32 Index = 0; Mesh && Index < Mesh->GetNumSections() && !bShaded; ++Index)
            {
                for (const FProcMeshVertex& Vertex : Mesh->GetProcMeshSection(Index)->ProcVertexBuffer)
                {
                    if (Vertex.Color.R != 255 || Vertex.Color.G != 255 || Vertex.Color.B != 255)
                    {
                        bShaded = true;
                        break;
                    }
                }
            }
            if (bShaded) ++(bPickup ? Pickups : Props);
        }
    };
    const auto Tick = [&Fixture]()
    {
        for (int32 Frame = 0; Frame < 10; ++Frame)
        {
            ++GFrameCounter;
            Fixture.World->Tick(LEVELTICK_All, 0.05f);
        }
    };

    int32 Pickups = 0;
    int32 Props = 0;
    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Tick();
    CountShaded(Pickups, Props);
    TestTrue(TEXT("Original lights pickups per vertex"), Pickups > 0);
    TestTrue(TEXT("Original lights props per vertex"), Props > 0);

    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    Tick();
    CountShaded(Pickups, Props);
    TestEqual(TEXT("Unreal gets the pickups' source colours back"), Pickups, 0);
    TestEqual(TEXT("Unreal gets the props' source colours back"), Props, 0);
    return true;
}
#endif
