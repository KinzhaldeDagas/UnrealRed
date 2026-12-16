#include "RedFactionImportedLevelActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionAIPipeline.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionWeaponPickupActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
    TArray<uint8> BuildDroppedOwnershipRfl()
    {
        const auto Pod = [](TArray<uint8>& Bytes, const auto Value)
        {
            const int32 Offset = Bytes.AddUninitialized(sizeof(Value));
            FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
        };
        const auto Vector = [&Pod](TArray<uint8>& Bytes, float X, float Y, float Z)
        {
            Pod(Bytes, X); Pod(Bytes, Y); Pod(Bytes, Z);
        };
        // One untextured triangle in one room, using the same v180 wire
        // layout exercised by Lighting.EventActorContinuity.
        TArray<uint8> Geometry;
        Geometry.AddZeroed(6);
        Pod(Geometry, uint32{0}); // textures
        Pod(Geometry, uint32{0}); // scroll animations
        Pod(Geometry, uint32{1}); // rooms
        Pod(Geometry, uint32{0}); // room id
        Vector(Geometry, -10, -10, -10);
        Vector(Geometry, 10, 10, 10);
        Geometry.AddZeroed(8);
        Pod(Geometry, 100.0f);
        Pod(Geometry, uint16{0}); // EAX string
        Pod(Geometry, uint32{1}); // room-link records
        Pod(Geometry, uint32{0}); // room index
        Pod(Geometry, uint32{0}); // linked rooms
        Pod(Geometry, uint32{0}); // metadata
        Pod(Geometry, uint32{3});
        Vector(Geometry, 0, 0, 0);
        Vector(Geometry, 1, 0, 0);
        Vector(Geometry, 0, 1, 0);
        Pod(Geometry, uint32{1}); // faces
        Vector(Geometry, 0, 0, 1);
        Pod(Geometry, 0.0f);
        Pod(Geometry, MAX_uint32); // texture
        Pod(Geometry, MAX_uint32); // lightmap
        Pod(Geometry, uint32{0});
        Pod(Geometry, MAX_uint32);
        Pod(Geometry, MAX_uint32);
        Pod(Geometry, uint32{0}); // portal
        Geometry.AddZeroed(4); // flags, lightmap resolution, unknown
        Pod(Geometry, uint32{0});
        Pod(Geometry, uint32{0}); // room index
        Pod(Geometry, uint32{3});
        Pod(Geometry, uint32{0}); Pod(Geometry, 0.0f); Pod(Geometry, 0.0f);
        Pod(Geometry, uint32{1}); Pod(Geometry, 1.0f); Pod(Geometry, 0.0f);
        Pod(Geometry, uint32{2}); Pod(Geometry, 0.0f); Pod(Geometry, 1.0f);
        Pod(Geometry, uint32{0}); // lightmap bindings
        Pod(Geometry, uint32{0}); // legacy tail
        check(Geometry.Num() == 220);

        TArray<uint8> Rfl;
        Pod(Rfl, uint32{0xD4BADA55}); Pod(Rfl, uint32{180});
        Pod(Rfl, uint32{0}); Pod(Rfl, uint32{0}); Pod(Rfl, uint32{0});
        Pod(Rfl, uint32{1}); Pod(Rfl, uint32{0});
        Pod(Rfl, uint16{0}); Pod(Rfl, uint16{0});
        Pod(Rfl, uint32{0x100}); Pod(Rfl, static_cast<uint32>(Geometry.Num()));
        Rfl.Append(Geometry);
        Pod(Rfl, uint32{0}); Pod(Rfl, uint32{0});
        return Rfl;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionDroppedWeaponOwnershipRuntimeTest,
    "UnrealRed.AI.DroppedWeaponOwnershipRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionDroppedWeaponOwnershipRuntimeTest::RunTest(const FString& Parameters)
{
    // The deliberately untextured face can be rebuilt several times; only
    // its specific fallback-texture diagnostic is expected by this fixture.
    AddExpectedError(TEXT("Preview texture 'empty-material-slot'"),
        EAutomationExpectedErrorFlags::Contains, 0);
    struct FScopedWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        FString InstallRoot;
        FString ReverseDirectory;
        ~FScopedWorld()
        {
            if (World) { World->EndPlay(EEndPlayReason::Quit); }
            if (Instance) { Instance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
            if (!InstallRoot.IsEmpty()) { IFileManager::Get().DeleteDirectory(*InstallRoot, false, true); }
            if (!ReverseDirectory.IsEmpty()) { IFileManager::Get().DeleteDirectory(*ReverseDirectory, false, true); }
        }
    } Fixture;
    const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString LogicalName = TEXT("drop_ownership_") + Token + TEXT(".rfl");
    Fixture.InstallRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(
        FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("DropOwnership_") + Token));
    Fixture.ReverseDirectory = FPaths::Combine(FPaths::ProjectDir(), TEXT("reversed"),
        FPaths::GetBaseFilename(LogicalName));
    const TArray<uint8> Rfl = BuildDroppedOwnershipRfl();
    TArray<uint8> Vpp;
    Vpp.SetNumZeroed(0x800 * 3);
    const uint32 Header[] = {0x51890ACEu, 1u, 1u, static_cast<uint32>(Vpp.Num())};
    FMemory::Memcpy(Vpp.GetData(), Header, sizeof(Header));
    const FTCHARToUTF8 MemberName(*LogicalName);
    if (!TestTrue(TEXT("The synthetic level name fits the VPP entry"), MemberName.Length() < 60)) { return false; }
    FMemory::Memcpy(Vpp.GetData() + 0x800, MemberName.Get(), MemberName.Length());
    const uint32 MemberSize = Rfl.Num();
    FMemory::Memcpy(Vpp.GetData() + 0x800 + 60, &MemberSize, sizeof(MemberSize));
    FMemory::Memcpy(Vpp.GetData() + 0x1000, Rfl.GetData(), Rfl.Num());
    if (!TestTrue(TEXT("An isolated physical VPP source is created"),
            IFileManager::Get().MakeDirectory(*Fixture.InstallRoot, true) &&
            FFileHelper::SaveArrayToFile(Vpp, *FPaths::Combine(Fixture.InstallRoot, TEXT("levels1.vpp")))))
    {
        return false;
    }
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_drop_ownership_") + Token)));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("The ownership fixture has a real game world"), Fixture.World)) { return false; }
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!TestNotNull(TEXT("The fixture has its own install subsystem"), Install) ||
        !TestTrue(TEXT("The synthetic VPP overrides command-line install selection locally"),
            Install->SetRuntimeInstallRootOverride(Fixture.InstallRoot, Error)))
    {
        AddError(Error);
        return false;
    }
    auto* Graphics = Fixture.Instance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* OtherLevel = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(TEXT("The real level owner spawns"), Level) ||
        !TestNotNull(TEXT("An unrelated level owner spawns"), OtherLevel)) { return false; }
    Level->VirtualLevelFileName = LogicalName;
    Level->bCreateCollision = false;
    Level->bSpawnWeaponPickups = false;
    Level->bSpawnClutterActors = false;
    Level->bSpawnLevelLights = false;
    Level->bSpawnAmbientSounds = false;
    Level->bBuildImportedSceneInteractions = false;
    Level->bBuildNavMeshOnImport = false;
    Level->bEnableUnrealGeo = false;
    Level->bApplyImportedEnvironmentLighting = false;
    if (!TestTrue(TEXT("The first real import publishes the source generation"), Level->ImportNow(Error)))
    {
        AddError(Error);
        return false;
    }
    const int64 FirstGeneration = Level->GetImportedLevelGeneration();
    TestTrue(TEXT("The import published a nonzero generation"), FirstGeneration > 0);
    FRedFactionDroppedWeaponPickup Description;
    Description.WeaponName = TEXT("12mm handgun");
    Description.ItemClassName = TEXT("12mm handgun");
    Description.PickupCount = 5;
    Description.SpawnTransform.SetLocation(FVector(1000, 1000, 1000));
    auto* Drop = Level->SpawnDroppedWeaponPickup(Description);
    if (!TestNotNull(TEXT("The production factory creates a registered dynamic drop"), Drop)) { return false; }
    TestTrue(TEXT("A registered begun drop belongs to the current level"),
        Drop->HasActorBegunPlay() && Level->IsCurrentDroppedWeaponPickup(Drop));
    TestFalse(TEXT("Another level cannot accept the drop"), OtherLevel->IsCurrentDroppedWeaponPickup(Drop));
    Drop->SetOwner(OtherLevel);
    TestFalse(TEXT("Registry membership cannot override a mismatched live owner"), Level->IsCurrentDroppedWeaponPickup(Drop));
    Drop->SetOwner(Level);
    TestTrue(TEXT("Exact owner identity restores the legitimate membership"), Level->IsCurrentDroppedWeaponPickup(Drop));
    FActorSpawnParameters ForgedParameters;
    ForgedParameters.Owner = Level;
    auto* ForgedDrop = Fixture.World->SpawnActor<ARedFactionWeaponPickupActor>(ForgedParameters);
    if (!TestNotNull(TEXT("An unregistered lookalike pickup spawns"), ForgedDrop)) { return false; }
    ForgedDrop->ConfigureDroppedWeaponPickup(TEXT("12mm handgun"), TEXT("12mm handgun"), FString(), 5, false);
    TestFalse(TEXT("Owner and dynamic flags alone cannot forge level membership"), Level->IsCurrentDroppedWeaponPickup(ForgedDrop));
    ForgedDrop->Destroy();

    Level->RebuildSpawnedWeaponPickups();
    Level->OnRep_RuntimePickupStates();
    TestTrue(TEXT("Authored pickup rebuild and ordinary overlays preserve dynamic drops"), Level->IsCurrentDroppedWeaponPickup(Drop));
    Level->SetImportedWorldPaused(true);
    TestTrue(TEXT("Owned dynamic drops obey imported-world pause"), Drop->IsPickupPaused());
    Level->SetImportedWorldPaused(false);
    TestFalse(TEXT("Unpause preserves and reactivates the same dynamic drop"), Drop->IsPickupPaused());
    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    Graphics->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Level->RefreshGraphicsPipelineState(true);
    auto* AI = Fixture.Instance->GetSubsystem<URedFactionAIPipelineSubsystem>();
    AI->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    AI->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestTrue(TEXT("Graphics, material reconciliation and AI toggles preserve drop identity"),
        Level->IsCurrentDroppedWeaponPickup(Drop) && Drop->PickupCount == 5 && Drop->IsPickupActive());
    TestEqual(TEXT("Presentation changes do not publish a replacement generation"), Level->GetImportedLevelGeneration(), FirstGeneration);

    if (!TestTrue(TEXT("A second real import replaces the level generation"), Level->ImportNow(Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Reimport advances the published generation exactly once"), Level->GetImportedLevelGeneration(), FirstGeneration + 1);
    TestTrue(TEXT("Reimport destroys the old drop and routes its EndPlay"), Drop->IsActorBeingDestroyed() && !Drop->HasActorBegunPlay());
    TestFalse(TEXT("An old-generation drop is immediately ineligible"), Level->IsCurrentDroppedWeaponPickup(Drop));
    auto* ClearedDrop = Level->SpawnDroppedWeaponPickup(Description);
    if (!TestNotNull(TEXT("The replacement level creates its own drop"), ClearedDrop)) { return false; }
    Level->ReleaseRuntimeMemory();
    Level->ReleaseRuntimeMemory();
    TestTrue(TEXT("Idempotent level clear destroys drops and completes EndPlay"), ClearedDrop->IsActorBeingDestroyed() && !ClearedDrop->HasActorBegunPlay());
    TestFalse(TEXT("Explicit clear revokes membership"), Level->IsCurrentDroppedWeaponPickup(ClearedDrop));

    auto* StreamDrop = OtherLevel->SpawnDroppedWeaponPickup(Description);
    if (!TestNotNull(TEXT("A streaming owner creates a real drop"), StreamDrop)) { return false; }
    OtherLevel->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    TestTrue(TEXT("Streaming removal retires dependent drops through EndPlay"), StreamDrop->IsActorBeingDestroyed() && !StreamDrop->HasActorBegunPlay());
    TestFalse(TEXT("An owner retained for reentry cannot expose an old drop"), OtherLevel->IsCurrentDroppedWeaponPickup(StreamDrop));
    auto* DestroyedOwner = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(TEXT("A separately destroyed owner spawns"), DestroyedOwner)) { return false; }
    auto* DestroyedOwnerDrop = DestroyedOwner->SpawnDroppedWeaponPickup(Description);
    if (!TestNotNull(TEXT("The final owner has a live dependent drop"), DestroyedOwnerDrop)) { return false; }
    DestroyedOwner->Destroy();
    TestTrue(TEXT("Actual owner destruction retires its drop through EndPlay"),
        DestroyedOwnerDrop->IsActorBeingDestroyed() && !DestroyedOwnerDrop->HasActorBegunPlay());
    TestFalse(TEXT("A pending-kill owner cannot validate a dependent source"),
        DestroyedOwner->IsCurrentDroppedWeaponPickup(DestroyedOwnerDrop));
    Level->Destroy();
    OtherLevel->Destroy();
    return !HasAnyErrors();
}
#endif
