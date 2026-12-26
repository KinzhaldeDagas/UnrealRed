#include "RedFactionPushRegion.h"
#include "RedFactionRealLevelTestFixture.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionJumpPadTest,
    "UnrealRed.Integration.JumpPad.Retail", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionJumpPadTest::RunTest(const FString&)
{
    FString Error;
    FRedFactionRealLevelFixture Fixture;
    if (!Fixture.Initialize(TEXT("ctf01.rfl"), Error, false)) { AddError(Error); return false; }
    ARedFactionImportedLevelActor* Level = Fixture.Level;
    // The fixture world has no game mode to begin play for its actors.
    Level->DispatchBeginPlay();
    int32 Pads = 0, Launched = 0;
    for (int32 Frame = 0; Frame < 30; ++Frame) { ++GFrameCounter; Fixture.World->Tick(LEVELTICK_All, 1.0f / 60.0f); }
    for (const FRedFactionLevelPushRegion& Region : Level->ImportedLevel.PushRegions)
    {
        if (!(Region.RawFlags & 0x40)) continue;
        ++Pads;
        TestTrue(TEXT("Stock ctf01 pads push upward"), Region.Orientation.Forward.Z > 0.99);
        auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Region.Position, FRotator::ZeroRotator);
        if (!Player) { AddError(TEXT("spawn failed")); return false; }
        auto* Controller = Fixture.World->SpawnActor<ARedFactionBrowserPlayerController>();
        Controller->SetAsLocalPlayerController();
        Controller->Possess(Player);
        Player->DispatchBeginPlay();
        // Stand on whatever floor is under the pad, as a walking player would.
        const float HalfHeight = Player->GetSimpleCollisionHalfHeight();
        FHitResult Floor;
        FCollisionQueryParams Query; Query.AddIgnoredActor(Player);
        if (!Fixture.World->LineTraceSingleByChannel(Floor, Region.Position + FVector(0, 0, 90),
                Region.Position - FVector(0, 0, 500), ECC_Pawn, Query))
        {
            FBox Bounds = Level->GetComponentsBoundingBox(true);
            AddError(FString::Printf(TEXT("Pad %d has no floor at %s level=%s"), Region.RegionUid, *Region.Position.ToString(), *Bounds.ToString()));
            continue;
        }
        Player->SetActorLocation(Floor.ImpactPoint + FVector(0, 0, HalfHeight + 2), false, nullptr, ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        const double Start = Player->GetActorLocation().Z;
        double Peak = Start;
        for (int32 Frame = 0; Frame < 120; ++Frame)
        {
            ++GFrameCounter;
            Fixture.World->Tick(LEVELTICK_All, 1.0f / 60.0f);
            Peak = FMath::Max(Peak, Player->GetActorLocation().Z);
        }
        // Ballistic rise v^2/2g; ceilings on some pads cut it short.
        const double Expected = FMath::Square(Region.StrengthSourceUnits * 100.0) / (2.0 * 980.0);
        AddInfo(FString::Printf(TEXT("pad %d strength %.2f rose %.0f cm (free flight %.0f)"),
            Region.RegionUid, Region.StrengthSourceUnits, Peak - Start, Expected));
        Launched += Peak - Start > 200.0 ? 1 : 0;
        TestTrue(TEXT("Pad is exempt from fall damage"), Level->IsInsideJumpPad(Region.Position));
        Controller->Destroy();
        Player->Destroy();
    }
    TestTrue(TEXT("ctf01 has jump pads"), Pads > 0);
    TestEqual(TEXT("Every pad throws a standing player into the air"), Launched, Pads);
    return !HasAnyErrors();
}
#endif
