#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionRealLevelTestFixture.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "EngineUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealLiquidFogTest,
    "UnrealRed.Integration.Fog.UnrealLiquidRetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealLiquidFogTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    // Walk stock levels until one has a liquid room with a clear interior.
    const TCHAR* const Candidates[] = {
        TEXT("l1s1.rfl"),
        TEXT("l1s2.rfl"),
        TEXT("l1s3.rfl"),
        TEXT("l2s1.rfl"),
        TEXT("l2s2a.rfl"),
        TEXT("l2s3.rfl"),
        TEXT("l3s1.rfl"),
        TEXT("l3s2.rfl"),
        TEXT("l4s1a.rfl"),
        TEXT("l4s2.rfl"),
        TEXT("l4s3.rfl"),
        TEXT("l4s4.rfl"),
        TEXT("l5s1.rfl"),
        TEXT("l5s2.rfl"),
        TEXT("l5s3.rfl"),
        TEXT("l5s4.rfl"),
        TEXT("l6s1.rfl"),
        TEXT("l6s2.rfl"),
        TEXT("l6s3.rfl"),
        TEXT("l7s1.rfl"),
        TEXT("l7s2.rfl"),
        TEXT("l7s3.rfl"),
        TEXT("l7s4.rfl"),
        TEXT("l8s1.rfl"),
        TEXT("l8s2.rfl"),
        TEXT("l8s3.rfl"),
        TEXT("l8s4.rfl"),
        TEXT("l9s1.rfl"),
        TEXT("l9s2.rfl"),
        TEXT("l9s3.rfl"),
        TEXT("l9s4.rfl"),
        TEXT("l10s1.rfl"),
        TEXT("l10s2.rfl"),
        TEXT("l10s3.rfl"),
        TEXT("l10s4.rfl"),
        TEXT("l11s1.rfl"),
        TEXT("l11s2.rfl"),
        TEXT("l11s3.rfl"),
        TEXT("l12s1.rfl"),
        TEXT("l13s1.rfl"),
        TEXT("l13s3.rfl"),
        TEXT("l14s1.rfl"),
        TEXT("l14s2.rfl"),
        TEXT("l14s3.rfl"),
        TEXT("l15s1.rfl"),
        TEXT("l15s2.rfl"),
        TEXT("l15s4.rfl"),
        TEXT("l17s1.rfl"),
        TEXT("l17s2.rfl"),
        TEXT("l17s3.rfl"),
        TEXT("l17s4.rfl"),
        TEXT("l18s1.rfl"),
        TEXT("l18s2.rfl"),
        TEXT("l18s3.rfl"),
        TEXT("l19s1.rfl"),
        TEXT("l19s2a.rfl"),
        TEXT("l20s1.rfl"),
        TEXT("l20s2.rfl"),
        TEXT("l20s3.rfl"),
    };
    for (const TCHAR* LevelFile : Candidates)
    {
        FRedFactionRealLevelFixture Fixture;
        FString Error;
        if (!Fixture.Initialize(LevelFile, Error, false))
        {
            continue;
        }
        ARedFactionImportedLevelActor* Level = Fixture.Level;
        // The level only ticks once play has been dispatched to it.
        Level->DispatchBeginPlay();
        for (const FRedFactionRoomGeometry& Room : Level->ImportedLevel.Rooms)
        {
            if (!Room.bLiquidRoom || Room.LiquidDepth < 20.0f ||
                Room.LiquidVisibility <= 1.0f)
            {
                continue;
            }
            const FVector Submerged(
                (Room.BoundsMin.X + Room.BoundsMax.X) * 0.5f,
                (Room.BoundsMin.Y + Room.BoundsMax.Y) * 0.5f,
                Room.BoundsMin.Z + Room.LiquidDepth * 0.5f);
            const FVector Surfaced(
                Submerged.X, Submerged.Y, Room.BoundsMax.Z + 100000.0);

            // The fixture controller has no local player to drive its camera,
            // so publish the view into the camera cache directly.
            struct FCameraAccess : APlayerCameraManager
            {
                using APlayerCameraManager::SetCameraCachePOV;
            };
            const auto ViewFrom = [&](const FVector& Location)
            {
                FMinimalViewInfo View;
                View.Location = Location;
                static_cast<FCameraAccess*>(Fixture.Controller->PlayerCameraManager.Get())
                    ->SetCameraCachePOV(View);
                // A short tick, well under the light refresh interval.
                ++GFrameCounter;
                Fixture.World->Tick(LEVELTICK_All, 0.02f);
            };
            const auto VisibleFog = [&]() -> UExponentialHeightFogComponent*
            {
                for (TActorIterator<AExponentialHeightFog> It(Fixture.World); It; ++It)
                {
                    if (It->GetComponent()->IsVisible())
                    {
                        return It->GetComponent();
                    }
                }
                return nullptr;
            };

            Level->bApplyImportedEnvironmentLighting = true;
            Level->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
            ViewFrom(Submerged);
            UExponentialHeightFogComponent* Fog = VisibleFog();
            if (!Fog || Fog->FogMaxOpacity < 1.0f)
            {
                // The room's box centre lies in another room; try the next.
                continue;
            }
            TestTrue(TEXT("Volumetric fog emits the liquid color"),
                !Fog->bEnableVolumetricFog ||
                    Fog->VolumetricFogEmissive.Equals(
                        Fog->FogInscatteringLuminance * (Fog->FogDensity * 5.0f)));
            TestEqual(TEXT("Liquid fog starts at the eye"), Fog->StartDistance, 0.0f);
            TestEqual(TEXT("Liquid fog hides the sky too"), Fog->FogCutoffDistance, 0.0f);
            TestTrue(TEXT("Liquid fog follows the room visibility"),
                FMath::IsNearlyEqual(
                    Fog->FogDensity,
                    FMath::Clamp(4000.0f / Room.LiquidVisibility, 0.002f, 20.0f)));
            TestTrue(TEXT("The test camera is where it was put"),
                Fixture.Controller->PlayerCameraManager->GetCameraLocation().Equals(Submerged, 1.0));

            ViewFrom(Surfaced);
            Fog = VisibleFog();
            TestTrue(TEXT("Surfacing removes the liquid fog"),
                !Fog || (Fog->FogMaxOpacity < 1.0f && Fog->FogCutoffDistance > 0.0f));
            AddInfo(FString::Printf(TEXT("Verified %s room %d visibility %.0f"),
                LevelFile, Room.RoomIndex, Room.LiquidVisibility));
            return true;
        }
    }
    AddError(TEXT("No stock level offered a liquid room to verify."));
    return false;
}
#endif
