#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionRealLevelTestFixture.h"
#include "Async/TaskGraphInterfaces.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealLiquidSurfaceTest,
    "UnrealRed.Integration.Liquid.UnrealSurfaceRetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealLiquidSurfaceTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FRedFactionRealLevelFixture Fixture;
    FString Error;
    if (!Fixture.Initialize(TEXT("l1s1.rfl"), Error, false))
    {
        AddError(Error);
        return false;
    }
    ARedFactionImportedLevelActor* Level = Fixture.Level;
    Level->DispatchBeginPlay();
    const auto Tick = [&]()
    {
        ++GFrameCounter;
        Fixture.World->Tick(LEVELTICK_All, 0.02f);
    };
    const auto SurfaceSections = [&]()
    {
        int32 Count = 0;
        TInlineComponentArray<UProceduralMeshComponent*> Meshes(Level);
        for (UProceduralMeshComponent* Mesh : Meshes)
        {
            UMaterialInterface* Material = Mesh->GetNumSections() > 0 ? Mesh->GetMaterial(0) : nullptr;
            if (Material && Material->GetBaseMaterial()->GetName() == TEXT("M_RFUnrealLiquid"))
            {
                Count += Mesh->GetNumSections();
            }
        }
        return Count;
    };
    const auto HiddenLevelSections = [&]()
    {
        int32 Count = 0;
        UProceduralMeshComponent* Mesh = Level->ProceduralMeshComponent;
        for (int32 Index = 0; Index < Mesh->GetNumSections(); ++Index)
        {
            Count += Mesh->GetProcMeshSection(Index) && !Mesh->IsMeshSectionVisible(Index) ? 1 : 0;
        }
        return Count;
    };

    int32 LiquidRooms = 0;
    for (const FRedFactionRoomGeometry& Room : Level->ImportedLevel.Rooms)
    {
        LiquidRooms += Room.bLiquidRoom ? 1 : 0;
    }
    TestTrue(TEXT("The stock level has flooded rooms"), LiquidRooms > 0);

    Level->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Tick();
    TestEqual(TEXT("Original draws no added surface"), SurfaceSections(), 0);
    const int32 OriginalHidden = HiddenLevelSections();

    Level->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    Tick();
    TestEqual(TEXT("Unreal draws one surface per flooded room"), SurfaceSections(), LiquidRooms);
    TestTrue(TEXT("The opaque authored faces are hidden"), HiddenLevelSections() > OriginalHidden);

    Level->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Tick();
    TestEqual(TEXT("Returning to Original removes the surface"), SurfaceSections(), 0);
    TestEqual(TEXT("Returning to Original restores the authored faces"),
        HiddenLevelSections(), OriginalHidden);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionLiquidSwimTest,
    "UnrealRed.Integration.Liquid.PlayerSwimsRetail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionLiquidSwimTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    int32 Rooms = 0;
    for (const TCHAR* File : {TEXT("l1s1.rfl"), TEXT("l5s2.rfl")})
    {
        FRedFactionRealLevelFixture Fixture;
        FString Error;
        if (!Fixture.Initialize(File, Error, false))
        {
            AddError(Error);
            return false;
        }
        ARedFactionImportedLevelActor* Level = Fixture.Level;
        UWorld* World = Fixture.World;
        Level->DispatchBeginPlay();
        const auto Tick = [&]()
        {
            ++GFrameCounter;
            World->Tick(LEVELTICK_All, 0.03f);
        };
        Tick();
        // The level mesh cooks its collision asynchronously; let it swap in.
        for (int32 Index = 0; Index < 200; ++Index)
        {
            FPlatformProcess::Sleep(0.02f);
            FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        }
        for (const FRedFactionRoomGeometry& Room : Level->ImportedLevel.Rooms)
        {
            if (!Room.bLiquidRoom) continue;
            const double Surface = Room.BoundsMin.Z + Room.LiquidDepth;
            // Open water deep enough to swim in: ignoring the surface, a player
            // capsule can sink from just above it to well below.
            FCollisionQueryParams Sink;
            TInlineComponentArray<UProceduralMeshComponent*> Meshes(Level);
            for (UProceduralMeshComponent* Mesh : Meshes)
            {
                if (Mesh != Level->ProceduralMeshComponent) Sink.AddIgnoredComponent(Mesh);
            }
            const FCollisionShape Body = FCollisionShape::MakeCapsule(45.0f, 100.0f);
            FVector Over = FVector::ZeroVector;
            bool bFound = false;
            for (double X = Room.BoundsMin.X + 100; X < Room.BoundsMax.X && !bFound; X += 150)
            {
                for (double Y = Room.BoundsMin.Y + 100; Y < Room.BoundsMax.Y && !bFound; Y += 150)
                {
                    FHitResult Hit;
                    int32 Found = INDEX_NONE;
                    Over = FVector(X, Y, Surface + 120.0);
                    bFound = World->LineTraceSingleByChannel(Hit, Over, FVector(X, Y, Surface - 50.0), ECC_Pawn) &&
                        FMath::Abs(Hit.ImpactPoint.Z - Surface) < 1.0 &&
                        Level->FindImportedGeometryRoom(FVector(X, Y, Surface - 60.0), Found) &&
                        Found == Room.RoomIndex &&
                        !World->OverlapBlockingTestByChannel(Over, FQuat::Identity, ECC_Pawn, Body, Sink) &&
                        !World->SweepTestByChannel(Over, FVector(X, Y, Surface - 90.0), FQuat::Identity,
                            ECC_Pawn, Body, Sink);
                }
            }
            if (!bFound) continue;
            FActorSpawnParameters Spawn;
            Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            auto* Character = World->SpawnActor<ARedFactionBrowserCharacter>(Over, FRotator::ZeroRotator, Spawn);
            // Only a local player simulates and supplies swim input.
            Fixture.Controller->SetAsLocalPlayerController();
            Fixture.Controller->Possess(Character);
            UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
            Movement->SetMovementMode(MOVE_Falling);
            // The fixture world does not run component ticks for spawned pawns.
            const auto Step = [&](const int32 Count)
            {
                for (int32 Index = 0; Index < Count; ++Index)
                {
                    Tick();
                    Movement->TickComponent(0.03f, LEVELTICK_All, &Movement->PrimaryComponentTick);
                }
            };
            const auto Height = [&]() { return Character->GetActorLocation().Z - Surface; };
            Step(60);
            const FString Where = FString::Printf(TEXT("%s room %d"), File, Room.RoomIndex);
            TestTrue(Where + TEXT(": the player sinks in and swims"), Movement->IsSwimming() && Height() < 5.0);
            AddInfo(FString::Printf(TEXT("%s swims at %.0f"), *Where, Height()));
            TestEqual(Where + TEXT(": falling in splashes once"), Character->LiquidSplashCount, 1);
            TestTrue(Where + TEXT(": exactly one water loop plays"), Character->bSwimLoop != Character->bUnderwaterLoop);
            Character->UpdateLiquidSounds(-100.0f, 20.0f);
            TestTrue(Where + TEXT(": eyes above the water play the swimming loop"), Character->bSwimLoop && !Character->bUnderwaterLoop);
            Character->UpdateLiquidSounds(-200.0f, -20.0f);
            TestTrue(Where + TEXT(": eyes below it play the underwater loop"), !Character->bSwimLoop && Character->bUnderwaterLoop);

            Character->bSwimAscendHeld = true;
            double Highest = Height();
            for (int32 Index = 0; Index < 60; ++Index)
            {
                Step(1);
                Highest = FMath::Max(Highest, Height());
            }
            Character->bSwimAscendHeld = false;
            TestTrue(Where + TEXT(": holding jump leaps clear of the surface"), Highest > 100.0);
            AddInfo(FString::Printf(TEXT("%s leaps to %.0f"), *Where, Highest));

            FHitResult Below;
            const FCollisionQueryParams NotSelf(NAME_None, false, Character);
            TestTrue(Where + TEXT(": traces still hit the surface"),
                World->LineTraceSingleByChannel(Below, Over, FVector(Over.X, Over.Y, Surface - 50.0),
                    ECC_Visibility, NotSelf) &&
                !Level->ResolveImpactTextureName(Below).IsEmpty());
            Character->UpdateLiquidSounds(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
            TestFalse(Where + TEXT(": no underwater loop on dry land"), Character->bUnderwaterLoop);
            Character->SetActorLocation(Over);
            Character->bLifeInitialized = true;
            Character->CurrentLife = Character->MaximumLife = 1000.0f;
            Character->CurrentArmor = 0.0f;
            FString DamageError;
            auto* Burn = URedFactionBurnWorldSubsystem::Find(Character);
            auto* Other = World->SpawnActor<ARedFactionBrowserCharacter>(Over + FVector(0.0f, 0.0f, 20.0f), FRotator::ZeroRotator, Spawn);
            for (auto* Victim : {Character, Other})
            {
                TestTrue(Where + TEXT(": the stock miner loads"), Victim->RefreshRedFactionVisual(true));
                Victim->bLifeInitialized = true;
                Victim->CurrentLife = Victim->MaximumLife = 1000.0f;
                Victim->CurrentArmor = 0.0f;
                if (Burn) Burn->RegisterBody(Victim);
                for (int32 Hit = 0; Hit < 5; ++Hit) Victim->ApplyDecodedWeaponDamage(2.0f, TEXT("electrical"), nullptr, DamageError);
                TestEqual(Where + TEXT(": repeated shocks give one jolt at a time"), Victim->ElectricJoltCount, 1);
                Victim->ApplyDecodedWeaponDamage(2.0f, TEXT("fire"), nullptr, DamageError);
                TestTrue(Where + TEXT(": the fire hit is accepted"), Victim->CurrentLife < 990.0f);
            }
            TestTrue(Where + TEXT(": fire damage sets a body burning, which starts its Burn Entity sound"),
                Burn && Burn->IsBurning(Other));
            Other->Destroy();
            Fixture.Controller->UnPossess();
            Character->Destroy();
            ++Rooms;
        }
    }
    TestTrue(TEXT("Stock flooded rooms were exercised"), Rooms >= 3);
    return true;
}
#endif
