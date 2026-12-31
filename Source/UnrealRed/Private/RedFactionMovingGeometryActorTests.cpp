#include "RedFactionMovingGeometryActor.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionWeaponPickupActor.h"
#include "Sound/SoundWaveProcedural.h"
#include "TimerManager.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionInstallSubsystem.h"
#include "PhysicsEngine/BodySetup.h"
#include "RedFactionRealLevelTestFixture.h"

namespace
{
    struct FMovingGeometryWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        bool Initialize(FString& Error)
        {
            FString InstallRoot;
            if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
            { Error = TEXT("Moving geometry tests require RFInstallDir."); return false; }
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FString::Printf(TEXT("rf_moving_world_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
            World = Instance->GetWorld();
            if (!World) { Error = TEXT("No standalone fixture world."); return false; }
            return Instance->GetSubsystem<URedFactionInstallSubsystem>()->SetRuntimeInstallRootOverride(InstallRoot, Error);
        }
        ~FMovingGeometryWorld()
        {
            if (World) World->EndPlay(EEndPlayReason::Quit);
            if (Instance) Instance->Shutdown();
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World);
            }
        }
    };
    FRedFactionLevelMovingGroup MakeWorldMover(int64 Uid = 101, bool bRotating = false)
    {
        FRedFactionLevelMovingGroup Group;
        Group.RawMovementMode = 1; Group.RawBehaviorBooleans = {0,uint8(bRotating),0,0,0,0};
        for (int32 I = 0; I < (bRotating ? 1 : 2); ++I)
        {
            auto& Key = Group.Keys.AddDefaulted_GetRef(); Key.Transform.ObjectUid = Uid + I;
            Key.Transform.RawPosition = FVector(10 * I,0,0);
            Key.Transform.RawBasis = {0,0,1,1,0,0,0,1,0};
            Key.RawFloatParameters = {0,1,1,0,0}; Key.RawIntegerParameters = {-1,-1,-1}; Key.RawRotationDegrees = 90;
        }
        Group.LinkedObjectUids1 = {301}; return Group;
    }
    FRedFactionLevelGeometry MakeWorldGeometry()
    {
        FRedFactionLevelGeometry Level; Level.LogicalFileName = TEXT("moving_geometry_fixture.rfl");
        Level.MovingGroups.Add(MakeWorldMover());
        auto& Solid = Level.MovingSolids.AddDefaulted_GetRef(); Solid.ObjectUid = 301;
        Solid.RawBasis = {0,0,1,1,0,0,0,1,0}; Solid.TextureNames = {TEXT("rock01.tga")};
        Solid.RawVertices = {FVector(-1,0,-1),FVector(1,0,-1),FVector(1,0,1),FVector(-1,0,1)};
        auto& Face = Solid.Faces.AddDefaulted_GetRef(); Face.RawPlane = FVector4(0,1,0,0);
        Face.TextureIndex = 0; Face.VertexIndices = {0,1,2,3}; Face.RawUV0 = {{0,0},{1,0},{1,1},{0,1}};
        return Level;
    }
    bool TraceSolid(UWorld* World, const FVector& Center, UProceduralMeshComponent* Mesh)
    {
        FHitResult Hit; FCollisionQueryParams Params(SCENE_QUERY_STAT(RfMovingSolidTest), true);
        return World->LineTraceSingleByChannel(Hit, Center + FVector(0,0,100), Center - FVector(0,0,100), ECC_Visibility, Params) && Hit.GetComponent() == Mesh;
    }
}

// Synthetic mover fixtures carry no native type9 birth receipt, which the
// Original pipeline requires; mover mechanics are shared, so they use Unreal.
// MovingGeometryRetailImport covers the Original birth path on a real level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionOriginalMovingShadowReceiverWorldTest,
    "UnrealRed.Graphics.OriginalProjectedShadowMovingReceiverWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionOriginalMovingShadowReceiverWorldTest::RunTest(const FString& Parameters)
{
    TGuardValue<uint64> FrameCounterGuard(GFrameCounter, GFrameCounter);
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->ImportedLevel = MakeWorldGeometry();
    auto& Source = Level->ImportedLevel.MovingSolids[0];
    const auto Face = Source.Faces[0];
    Source.Faces.Add(Face); Source.Faces.Last().Flags = 0x04;
    Source.Faces.Add(Face); Source.Faces.Last().PortalValue = 1;
    Source.Faces.Add(Face); Source.Faces.Last().RawPlane.Y = 0.05; // Normalizing would wrongly admit it.
    auto& Room = Level->ImportedLevel.Rooms.AddDefaulted_GetRef();
    Room.BoundsMin = FVector(-500); Room.BoundsMax = FVector(500); Room.Center = FVector::ZeroVector;
    auto& OtherRoom = Level->ImportedLevel.Rooms.AddDefaulted_GetRef();
    OtherRoom.BoundsMin = FVector(501,-500,-500); OtherRoom.BoundsMax = FVector(2000,500,500); OtherRoom.Center = FVector(1250,0,0);
    Level->AppliedImportedLevelDescriptor.Generation = 1;
    if (!TestTrue(TEXT("Production solid owner builds"), Level->RebuildMovingGeometry(Error))) { AddError(Error); return false; }
    auto* Host = Level->MovingGeometryActor.Get();
    TArray<FRedFactionShadowReceiverState> States;
    Level->GatherOriginalShadowReceiverStates(States);
    TestTrue(TEXT("Uncommitted generation is not a shadow registration"), States.IsEmpty());
    Host->BindLevelGeneration(1);
    Level->GatherOriginalShadowReceiverStates(States);
    if (!TestEqual(TEXT("One solid is registered independently of its mover"), States.Num(), 1)) return false;
    const auto InitialState = States[0];
    auto* Mesh = Host->FindSolid(301);
    FRedFactionOriginalProjectedShadowReceiverMesh Receiver;
    const auto Query = [&](const FVector& Position, const FVector& Root)
    {
        return Level->BuildOriginalProjectedShadowReceiverMesh(Position, Root, FVector::ForwardVector,
            100, 3, 2.5, 0.75f, Receiver, Error);
    };
    if (!TestTrue(TEXT("Moving-only level supplies receiver topology"), Query(FVector::ZeroVector, FVector(0,0,100))))
    { AddError(Error); return false; }
    TestEqual(TEXT("Full quad survives as one ring, not two triangles"), Receiver.Positions.Num(), 4);
    TestEqual(TEXT("One moving source face emitted"), Receiver.ClippedMovingPolygonCount, 1);
    TestEqual(TEXT("Portal admission retained"), Receiver.RejectedPortalCount, 1);
    TestEqual(TEXT("Source face flags retained"), Receiver.RejectedFaceFlagCount, 1);
    TestEqual(TEXT("Local raw normal excludes the fourth ring"), Receiver.ClippedPolygonCount, 1);
    TestTrue(TEXT("Projection carries supplied vertex alpha"), Receiver.VertexColors.Num() == 4 && Receiver.VertexColors[0].A == 0.75f);
    TestFalse(TEXT("Invalid extents fail even when no room matches"),
        Level->BuildOriginalProjectedShadowReceiverMesh(FVector(9000), FVector(9000), FVector::ForwardVector,
            -1,3,2.5,1,Receiver,Error));
    // The static packet must survive appending independent-solid polygons.
    TArray<FRedFactionShadowReceiverView> Views; Host->GatherOriginalShadowReceivers(Views);
    Level->UnrealGeoTopologySnapshot = *Views[0].Topology;
    for (auto& Vertex : Level->UnrealGeoTopologySnapshot.Vertices) Vertex.Position.Z -= 50;
    for (auto& Polygon : Level->UnrealGeoTopologySnapshot.Polygons) Polygon.Bounds = Polygon.Bounds.ShiftBy(FVector(0,0,-50));
    TestTrue(TEXT("Static and moving receivers compose"), Query(FVector::ZeroVector, FVector(0,0,100)));
    TestEqual(TEXT("Static polygons are retained before moving polygons"), Receiver.ClippedPolygonCount, 2);
    TestEqual(TEXT("Moving count remains independently observable"), Receiver.ClippedMovingPolygonCount, 1);
    TestEqual(TEXT("Appended index base is correct"), Receiver.Indices.Last(), 6);
    Level->UnrealGeoTopologySnapshot = FUnrealGeoTopologySnapshot();
    TestTrue(TEXT("Production mover activates"), Host->ActivateMover(101,-1,1));
    Host->AdvanceMotion(0.25f);
    Level->GatherOriginalShadowReceiverStates(States);
    TestFalse(TEXT("Stationary projector observes new solid transform"), States[0].WorldTransform.Equals(InitialState.WorldTransform));
    TestTrue(TEXT("Moving out of fixed projector still queries successfully"), Query(FVector::ZeroVector, FVector(0,0,100)));
    TestTrue(TEXT("No stale ring remains at previous location"), Receiver.Positions.IsEmpty());
    const FVector MovedCenter = Mesh->GetComponentLocation();
    TestTrue(TEXT("New location supplies receiver geometry"), Query(MovedCenter, MovedCenter + FVector(0,0,100)));
    TestEqual(TEXT("Moved source ring is clipped"), Receiver.ClippedMovingPolygonCount, 1);
    Host->SetSolidMissionInactive(301,true);
    TestTrue(TEXT("Shadow list membership is independent of collision and common inactivity"), Query(MovedCenter, MovedCenter + FVector(0,0,100)));
    TestEqual(TEXT("Native solid pass has no inactive gate"), Receiver.ClippedMovingPolygonCount, 1);
    Host->SetSolidMissionInactive(301,false);
    Host->AdvanceMotion(0.5f);
    const FVector OtherCenter = Mesh->GetComponentLocation();
    TestTrue(TEXT("Room mismatch is a successful empty receiver query"), Query(FVector::ZeroVector, OtherCenter + FVector(0,0,100)));
    TestEqual(TEXT("Solid from another containing room is excluded"), Receiver.MatchedMovingSolidCount, 0);
    TestTrue(TEXT("Same-room source admits moved solid"), Query(OtherCenter, OtherCenter + FVector(0,0,100)));
    TestEqual(TEXT("New room can supply moving receiver"), Receiver.ClippedMovingPolygonCount, 1);
    // Exercise rotation and the complete imported-level host transform.
    Mesh->SetRelativeRotation(FRotator(35,20,0));
    Level->SetActorTransform(FTransform(FRotator(0,25,0), FVector(200,300,400)));
    const FVector RotatedCenter = Mesh->GetComponentLocation();
    TestTrue(TEXT("Rotated instance resolves in transformed level"), Query(RotatedCenter, RotatedCenter + FVector(0,0,100)));
    if (TestTrue(TEXT("Rotated full ring produces vertices"), !Receiver.Positions.IsEmpty()))
    {
        const FVector Normal = Mesh->GetComponentTransform().TransformVectorNoScale(FVector::UpVector);
        for (int32 I = 0; I < Receiver.Positions.Num(); ++I)
        {
            TestTrue(TEXT("Receiver remains on current solid plane"), FMath::Abs(FVector::DotProduct(Receiver.Positions[I]-RotatedCenter, Normal)) < 0.01);
            TestTrue(TEXT("Normal follows instance rotation"), Receiver.Normals[I].Equals(Normal,0.001));
            const double Denominator = 2.0 * 550.0 * (3.0 - 2.0 * FMath::Sqrt(2.0));
            const double ExpectedU = (Receiver.Positions[I].X - RotatedCenter.X) * 1.65 / Denominator + 0.5;
            TestTrue(TEXT("UV remains in source projector frame after solid rotation"), FMath::IsNearlyEqual(Receiver.UV0[I].X,ExpectedU,0.0001));
        }
    }
    Mesh->UnregisterComponent();
    Level->GatherOriginalShadowReceiverStates(States);
    TestTrue(TEXT("Unregistered component leaves receiver set immediately"), States.IsEmpty());
    Mesh->RegisterComponent();
    Level->GatherOriginalShadowReceiverStates(States);
    TestEqual(TEXT("Re-registration restores one instance"), States.Num(),1);
    Level->AppliedImportedLevelDescriptor.Generation = 2;
    Level->GatherOriginalShadowReceiverStates(States);
    TestTrue(TEXT("Old-generation receiver cannot enter replacement scene"), States.IsEmpty());
    Level->AppliedImportedLevelDescriptor.Generation = 1;
    Level->ClearMovingGeometry();
    Level->GatherOriginalShadowReceiverStates(States);
    TestTrue(TEXT("Unload removes all receiver identities"), States.IsEmpty());
    TestFalse(TEXT("Unloaded topology cannot report fabricated success"), Query(RotatedCenter,RotatedCenter+FVector(0,0,100)));
    TestTrue(TEXT("Unload clears output geometry"), Receiver.Positions.IsEmpty());
    if (!TestTrue(TEXT("Same-UID scene can rebuild"),Level->RebuildMovingGeometry(Error))) { AddError(Error); return false; }
    Level->MovingGeometryActor->BindLevelGeneration(1);
    Level->GatherOriginalShadowReceiverStates(States);
    TestTrue(TEXT("Rebuilt same-UID source has new instance identity"), States.Num()==1 && States[0].Component != InitialState.Component);
    // Use a real imported character and the production projector with frozen
    // animation time. Only the independent receiver changes between Tick(0)s.
    Host = Level->MovingGeometryActor.Get();
    Mesh = Host->FindSolid(301);
    Fixture.World->InitializeActorsForPlay(FURL()); Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    const FVector Foot = Mesh->GetComponentLocation();
    auto* Character = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Foot+FVector(0,0,96),FRotator::ZeroRotator);
    Character->GetCharacterMovement()->DisableMovement();
    TestTrue(TEXT("Real character visual loads"),Character->RefreshRedFactionVisual());
    ++GFrameCounter; Character->TickActor(0,LEVELTICK_All,Character->PrimaryActorTick);
    UProceduralMeshComponent* Shadow = nullptr;
    TArray<UProceduralMeshComponent*> CharacterMeshes; Character->GetComponents(CharacterMeshes);
    for (auto* Component : CharacterMeshes) if (Component->GetFName()==TEXT("OriginalProjectedShadow")) Shadow=Component;
    if (!TestNotNull(TEXT("Real character owns source shadow mesh"),Shadow)) return false;
    TestFalse(TEXT("Production character projects onto moving-only receiver"),Shadow->bHiddenInGame);
    const auto& Prerequisites=Character->PrimaryActorTick.GetPrerequisites();
    TestTrue(TEXT("Projector depends on current geometry-owner tick"),Prerequisites.ContainsByPredicate([Host](const auto& P){return P.Get()==&Host->PrimaryActorTick;}));
    const auto WorldShadowVertices = [Shadow]()
    {
        TArray<FVector> Result;
        if (const auto* Section=Shadow->GetProcMeshSection(0))
            for (const auto& Vertex : Section->ProcVertexBuffer) Result.Add(Shadow->GetComponentTransform().TransformPosition(Vertex.Position));
        return Result;
    };
    const auto BeforeVertices=WorldShadowVertices(); const auto CharacterPose=Character->GetActorTransform();
    Host->ActivateMover(101,-1,1); Host->AdvanceMotion(0.1f);
    ++GFrameCounter; Character->TickActor(0,LEVELTICK_All,Character->PrimaryActorTick);
    TestFalse(TEXT("Partial receiver remains visible after movement"),Shadow->bHiddenInGame);
    const auto AfterVertices=WorldShadowVertices();
    TestFalse(TEXT("Frozen source updates clipped geometry when only receiver moves"),BeforeVertices==AfterVertices);
    TestTrue(TEXT("Character placement remained fixed"),Character->GetActorTransform().Equals(CharacterPose));
    const auto StreamPose=Mesh->GetRelativeTransform();
    Host->RouteEndPlay(EEndPlayReason::RemovedFromWorld); Host->UnregisterAllComponents();
    ++GFrameCounter; Character->TickActor(0,LEVELTICK_All,Character->PrimaryActorTick);
    TestTrue(TEXT("Streaming unregister removes receiver from character output"),Shadow->bHiddenInGame);
    Host->RegisterAllComponents(); Host->PreInitializeComponents(); Host->InitializeComponents(); Host->PostInitializeComponents(); Host->DispatchBeginPlay(true);
    ++GFrameCounter; Character->TickActor(0,LEVELTICK_All,Character->PrimaryActorTick);
    TestFalse(TEXT("Streaming reentry restores receiver output"),Shadow->bHiddenInGame);
    TestTrue(TEXT("Streaming reentry preserves moved surface pose"),Mesh->GetRelativeTransform().Equals(StreamPose));
    Level->ClearMovingGeometry();
    ++GFrameCounter; Character->TickActor(0,LEVELTICK_All,Character->PrimaryActorTick);
    TestTrue(TEXT("Permanent unload hides real character receiver geometry"),Shadow->bHiddenInGame);
    UE_LOG(LogTemp,Display,TEXT("RF_MOVING_SHADOW_CHARACTER fixed_source=verified cache_update=verified tick_prerequisite=verified streaming_reentry=verified"));
    UE_LOG(LogTemp,Display,TEXT("RF_MOVING_SHADOW_WORLD motion=verified rotation=verified unload=verified replacement=verified"));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMovingGeometryWorldLifecycleTest,
    "UnrealRed.Mission.MovingGeometryWorldLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMovingGeometryWorldLifecycleTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Actor = Fixture.World->SpawnActor<ARedFactionMovingGeometryActor>();
    auto Level = MakeWorldGeometry();
    Level.MovingGroups[0].Keys[0].RawIntegerParameters[1] = 701;
    Level.MovingGroups[0].Keys[1].RawIntegerParameters[0] = 801;
    if (!TestTrue(TEXT("Source solid builds in world"), Actor->Initialize(Level, true, ERedFactionGraphicsPipeline::Unreal, Error)))
    { AddError(Error); return false; }
    auto* Mesh = Actor->FindSolid(301);
    if (!TestNotNull(TEXT("UID resolves live mesh"), Mesh)) return false;
    TestTrue(TEXT("Collision mesh registered"), Mesh->IsRegistered());
    TestEqual(TEXT("Moving surface retains authored triangles"), Mesh->GetProcMeshSection(0)->ProcIndexBuffer.Num(), 6);
    TestTrue(TEXT("Authored surface blocks trace at initial pose"), TraceSolid(Fixture.World, FVector::ZeroVector, Mesh));
    TestEqual(TEXT("Geometry owns pre-physics tick"), Actor->PrimaryActorTick.TickGroup, TG_PrePhysics);
    TestEqual(TEXT("Mesh is a dynamic movement base"), Mesh->Mobility, EComponentMobility::Movable);
    TestFalse(TEXT("No independent rigid-body simulation"), Mesh->IsSimulatingPhysics());
    TestFalse(TEXT("Activation requires committed generation"), Actor->ActivateMover(101, 401, 7));
    Actor->BindLevelGeneration(7); Actor->BindLevelGeneration(8);
    TestEqual(TEXT("Old scene cannot be relabeled with new generation"), Actor->GetLevelGeneration(), int64(7));
    TArray<FRedFactionOwnedMoverEffect> Effects;
    TestFalse(TEXT("Stale drain cannot consume initial gates"), Actor->TakePendingEffects(8, Effects));
    TestTrue(TEXT("Current drain receives initial gates"), Actor->TakePendingEffects(7, Effects));
    TestTrue(TEXT("Initial pickup gate retains source mover and UID"), Effects.Num() == 1 && Effects[0].MoverUid == 101 && Effects[0].Effect.Uid == 701 && !Effects[0].Effect.bForward);
    TestFalse(TEXT("Stale occupancy cannot affect replacement scene"), Actor->SetTriggerOccupancy(401,true,true,6));
    TestTrue(TEXT("Current occupancy accepted"), Actor->SetTriggerOccupancy(401,false,false,7));
    TestFalse(TEXT("Stale activation rejected"), Actor->ActivateMover(101,401,6));
    TestTrue(TEXT("Current activation admitted by motion owner"), Actor->ActivateMover(101,401,7));
    Actor->AdvanceMotion(0.5f);
    TestTrue(TEXT("Half-time updates component transform in centimetres"), Mesh->GetRelativeLocation().Equals(FVector(500,0,0),0.001));
    TestTrue(TEXT("Collision follows moved surface"), TraceSolid(Fixture.World, FVector(500,0,0), Mesh));
    TestFalse(TEXT("Old collision pose retired"), TraceSolid(Fixture.World, FVector::ZeroVector, Mesh));
    TestTrue(TEXT("Base velocity records world displacement per second"), Mesh->GetComponentVelocity().Equals(FVector(1000,0,0),0.01));
    const auto* Body = Mesh->GetBodySetup(); const FTransform BeforeRefresh = Mesh->GetRelativeTransform();
    if (!TestTrue(TEXT("Live graphics refresh"), Actor->RefreshMaterials(ERedFactionGraphicsPipeline::Unreal, Error))) AddError(Error);
    TestTrue(TEXT("Graphics switch preserves collision body"), Mesh->GetBodySetup() == Body);
    {
        FRedFactionMeshSection Baked; Baked.Positions = {FVector::ZeroVector}; Baked.VertexColors = {FColor(90, 90, 90)};
        FRedFactionMeshSection Bare; Bare.Positions = {FVector::ZeroVector};
        using AMover = ARedFactionMovingGeometryActor;
        TestTrue(TEXT("Baked doors are shielded in Original"), AMover::IsShieldedFromCompatibilityLights({Baked}, ERedFactionGraphicsPipeline::Original));
        TestFalse(TEXT("Baked doors stay lit in Unreal"), AMover::IsShieldedFromCompatibilityLights({Baked}, ERedFactionGraphicsPipeline::Unreal));
        TestFalse(TEXT("Doors without baked light still need lights"), AMover::IsShieldedFromCompatibilityLights({Bare}, ERedFactionGraphicsPipeline::Original));
        auto LitLevel = MakeWorldGeometry();
        auto& Light = LitLevel.Lightmaps.AddDefaulted_GetRef();
        Light.LightmapIndex = 0; Light.Width = Light.Height = 8; Light.RgbPixels.Init(90, 8 * 8 * 3);
        auto& LitSolid = LitLevel.MovingSolids[0];
        auto& Binding = LitSolid.LightmapBindings.AddDefaulted_GetRef();
        Binding.BindingIndex = Binding.LightmapIndex = Binding.FaceIndex = 0;
        LitSolid.Faces[0].LightmapDescriptorIndex = 0; LitSolid.Faces[0].RawUV1 = LitSolid.Faces[0].RawUV0;
        auto* Door = Fixture.World->SpawnActor<AMover>();
        if (!TestTrue(TEXT("Baked door builds"), Door->Initialize(LitLevel, false, ERedFactionGraphicsPipeline::Unreal, Error))) { AddError(Error); return false; }
        const FLightingChannels& Channels = Door->FindSolid(301)->LightingChannels;
        TestTrue(TEXT("Unreal door sits on the lit channel"), Channels.bChannel0 && !Channels.bChannel1);
        if (!Door->RefreshMaterials(ERedFactionGraphicsPipeline::Original, Error)) AddError(Error);
        TestTrue(TEXT("Switching to Original leaves the lit channel"), !Channels.bChannel0 && Channels.bChannel1);
        if (!Door->RefreshMaterials(ERedFactionGraphicsPipeline::Unreal, Error)) AddError(Error);
        TestTrue(TEXT("Switching back restores the lit channel"), Channels.bChannel0 && !Channels.bChannel1);
        Door->Destroy();
    }
    TestTrue(TEXT("Graphics switch preserves movement pose"), Mesh->GetRelativeTransform().Equals(BeforeRefresh));
    TestTrue(TEXT("Graphics switch preserves progress"), FMath::IsNearlyEqual(Actor->FindMover(101)->ElapsedSeconds, 0.5f));
    Actor->SetImportedWorldPaused(true); Actor->AdvanceMotion(5);
    TestEqual(TEXT("Pause freezes motion clock"), Actor->GetMotionTimeSeconds(), 0.5);
    TestTrue(TEXT("Pause clears stale platform velocity"), Mesh->GetComponentVelocity().IsZero());
    Actor->SetImportedWorldPaused(false); Actor->AdvanceMotion(0.5f); Actor->AdvanceMotion(0.01f);
    Actor->TakePendingEffects(7, Effects);
    TestEqual(TEXT("Endpoint event survives collision update"), Effects.FilterByPredicate([](const auto& E) { return E.Effect.Kind == ERedFactionMoverEffect::ActivateKeyEvent && E.Effect.Uid == 801; }).Num(), 1);
    auto Invalid = Level; Invalid.MovingSolids[0].RawBasis[0] = 2;
    TestFalse(TEXT("Malformed replacement rejected"), Actor->Initialize(Invalid, true, ERedFactionGraphicsPipeline::Unreal, Error));
    TestTrue(TEXT("Failed preparation preserves existing component"), Actor->FindSolid(301) == Mesh && Mesh->IsRegistered());
    TestEqual(TEXT("Failed preparation preserves generation"), Actor->GetLevelGeneration(), int64(7));
    TestTrue(TEXT("Failed preparation preserves collision"), TraceSolid(Fixture.World, FVector(1000,0,0), Mesh));
    TestTrue(TEXT("Valid replacement succeeds"), Actor->Initialize(Level, true, ERedFactionGraphicsPipeline::Unreal, Error));
    TestFalse(TEXT("Replacement unregisters old mesh"), Mesh->IsRegistered());
    TestEqual(TEXT("Replacement frees old mesh storage immediately"), Mesh->GetNumSections(), 0);
    TestEqual(TEXT("Replacement awaits new generation"), Actor->GetLevelGeneration(), int64(0));
    Actor->BindLevelGeneration(8); Actor->ClearRuntime(); Actor->ClearRuntime();
    TestEqual(TEXT("Repeated cleanup releases solid registry"), Actor->GetSolidCount(), 0);
    TestEqual(TEXT("Repeated cleanup releases mover registry"), Actor->GetMoverCount(), 0);
    TestFalse(TEXT("Cleared generation rejects delayed activation"), Actor->ActivateMover(101,401,8));
    TestFalse(TEXT("Cleanup retires collision"), Fixture.World->LineTraceTestByChannel(FVector(0,0,100),FVector(0,0,-100),ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(RfMoverCleanupTest),true)));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMovingGeometryCompositionWorldTest,
    "UnrealRed.Mission.MovingGeometryCompositionWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMovingGeometryCompositionWorldTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Actor = Fixture.World->SpawnActor<ARedFactionMovingGeometryActor>();
    auto Level = MakeWorldGeometry(); Level.MovingSolids[0].RawPosition = FVector(3,0,0);
    Level.MovingGroups[0].InitialKeyIndex = 1;
    Level.MovingGroups.Add(MakeWorldMover(201,true));
    Level.MovingGroups[0].LinkedObjectUids1.Add(999999); // retail drops missing links
    if (!TestTrue(TEXT("Two controllers bind one solid"), Actor->Initialize(Level,true,ERedFactionGraphicsPipeline::Unreal,Error)))
    { AddError(Error); return false; }
    auto* Mesh = Actor->FindSolid(301);
    TestTrue(TEXT("Selected initial key contributes offset once"), Mesh->GetRelativeLocation().Equals(FVector(1300,0,0),0.001));
    Actor->BindLevelGeneration(1); Actor->ActivateMover(201,-1,1); Actor->AdvanceMotion(1);
    TestTrue(TEXT("Rotor uses authored offset, not translated current pose"), Mesh->GetRelativeLocation().Equals(FVector(1000,300,0),0.01));
    TestTrue(TEXT("World mesh orientation reflects RF axis-angle"), Mesh->GetRelativeRotation().Quaternion().Equals(FQuat(FVector::UpVector,PI/2),0.0001));
    TestTrue(TEXT("Rotated collision reaches composed location"), TraceSolid(Fixture.World,FVector(1000,300,0),Mesh));
    TestFalse(TEXT("Original offset no longer collides"), TraceSolid(Fixture.World,FVector(1300,0,0),Mesh));
    // Common-list type-9 edges and repeated references are contributors too.
    Level.MovingGroups.SetNum(1); Level.MovingGroups[0].LinkedObjectUids0 = {301};
    TestTrue(TEXT("Common list can resolve a solid"), Actor->Initialize(Level,true,ERedFactionGraphicsPipeline::Unreal,Error));
    TestTrue(TEXT("Repeated cross-list edges are not deduplicated"), Actor->FindSolid(301)->GetRelativeLocation().Equals(FVector(2300,0,0),0.01));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMovingGeometryWorldTickTest,
    "UnrealRed.Mission.MovingGeometryWorldTick", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMovingGeometryWorldTickTest::RunTest(const FString& Parameters)
{
    // Independent manual world frames need distinct tick-scheduler counters.
    // Restore only after the fixture world has been destroyed.
    TGuardValue<uint64> FrameCounterGuard(GFrameCounter, GFrameCounter);
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* LevelOwner = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    FActorSpawnParameters Params; Params.Owner = LevelOwner;
    auto* Actor = Fixture.World->SpawnActor<ARedFactionMovingGeometryActor>(Params);
    Actor->AttachToComponent(LevelOwner->GetRootComponent(), FAttachmentTransformRules::SnapToTargetNotIncludingScale);
    if (!TestTrue(TEXT("Tick scene builds"), Actor->Initialize(MakeWorldGeometry(),true,ERedFactionGraphicsPipeline::Unreal,Error)))
    { AddError(Error); return false; }
    auto* Mesh = Actor->FindSolid(301); Actor->BindLevelGeneration(1);
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Rider = Fixture.World->SpawnActor<ACharacter>(FVector(0,0,96),FRotator::ZeroRotator);
    Rider->GetCharacterMovement()->bRunPhysicsWithNoController = true;
    Rider->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Rider->SetBase(Mesh);
    const auto& Prerequisites = Rider->GetCharacterMovement()->PrimaryComponentTick.GetPrerequisites();
    TestTrue(TEXT("Rider depends on actual pre-physics geometry owner"), Prerequisites.ContainsByPredicate([Actor](const auto& P) { return P.Get() == &Actor->PrimaryActorTick; }));
    TestFalse(TEXT("Rider does not inherit imported level's post-physics lighting tick"), Prerequisites.ContainsByPredicate([LevelOwner](const auto& P) { return P.Get() == &LevelOwner->PrimaryActorTick; }));
    TestTrue(TEXT("World registered mover tick"), Actor->PrimaryActorTick.IsTickFunctionRegistered());
    Actor->ActivateMover(101,-1,1);
    ++GFrameCounter; Fixture.World->Tick(LEVELTICK_All,0.1f);
    TestTrue(TEXT("Engine world tick advances the surface"), Mesh->GetRelativeLocation().X > 0);
    TestTrue(TEXT("Character rides the moving collision surface"), Rider->GetActorLocation().X > 0);
    TestTrue(TEXT("Rider stays in pre-physics"), Rider->GetCharacterMovement()->PrimaryComponentTick.GetActualTickGroup() == TG_PrePhysics);
    TestTrue(TEXT("Tick finishes before physics"), Actor->PrimaryActorTick.GetActualTickGroup() == TG_PrePhysics);
    const auto Pose = Mesh->GetRelativeTransform();
    Actor->SetImportedWorldPaused(true); ++GFrameCounter; Fixture.World->Tick(LEVELTICK_All,0.1f);
    TestTrue(TEXT("Engine tick honors imported pause"), Mesh->GetRelativeTransform().Equals(Pose));
    const float BeforeReentry = Actor->FindMover(101)->ElapsedSeconds;
    Actor->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    Actor->UnregisterAllComponents();
    TestEqual(TEXT("Streaming removal retains source state"), Actor->GetLevelGeneration(),int64(1));
    TestTrue(TEXT("Streaming removal retains exact component"), Actor->FindSolid(301) == Mesh);
    Actor->RegisterAllComponents();
    Actor->PreInitializeComponents();
    Actor->InitializeComponents();
    Actor->PostInitializeComponents();
    Actor->DispatchBeginPlay(true);
    TestTrue(TEXT("Reentry initializes actor and registers tick"), Actor->IsActorInitialized() && Actor->PrimaryActorTick.IsTickFunctionRegistered());
    TestTrue(TEXT("Reentry preserves pose"), Mesh->GetRelativeTransform().Equals(Pose));
    Actor->SetImportedWorldPaused(false);
    ++GFrameCounter; Fixture.World->Tick(LEVELTICK_All,0.1f);
    TestTrue(TEXT("Reentry resumes retained progress"), Actor->FindMover(101)->ElapsedSeconds > BeforeReentry);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMovingGeometryRetailImportTest,
    "UnrealRed.Mission.MovingGeometryRetailImport", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMovingGeometryRetailImportTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->VirtualLevelFileName = TEXT("l3s2.rfl");
    Level->bSpawnWeaponPickups = false; Level->bSpawnClutterActors = false;
    Level->bSpawnLevelLights = false; Level->bSpawnAmbientSounds = false;
    Level->bBuildImportedSceneInteractions = false; Level->bBuildNavMeshOnImport = false;
    Level->bApplyImportedEnvironmentLighting = false; Level->bEnableUnrealGeo = false;
    Level->GraphicsPipeline = ERedFactionGraphicsPipeline::Original;
    Level->SetActorTransform(FTransform(FRotator(0,25,0), FVector(200,300,400), FVector(2)));
    if (!TestTrue(TEXT("Retail campaign level imports"), Level->ImportNow(Error))) { AddError(Error); return false; }
    auto* Geometry = Level->MovingGeometryActor.Get();
    if (!TestNotNull(TEXT("Retail import creates moving geometry owner"), Geometry)) return false;
    TestTrue(TEXT("Retail fixture has moving solids"), Geometry->GetSolidCount() > 0);
    TestEqual(TEXT("Every parsed live solid owns a component"), Geometry->GetSolidCount(), Level->ImportedLevel.MovingSolids.Num());
    TestEqual(TEXT("Every retail mover owns motion state"), Geometry->GetMoverCount(), Level->ImportedLevel.MovingGroups.Num());
    TestTrue(TEXT("Owner generation published only after successful import"), Geometry->GetLevelGeneration() > 0 && Geometry->GetLevelGeneration() == Level->GetImportedLevelGeneration());
    TestTrue(TEXT("Geometry inherits complete level transform"), Geometry->GetActorTransform().Equals(Level->GetActorTransform(),0.001));
    TestTrue(TEXT("Source diagnostics were released"), Level->ImportedLevel.Lightmaps.IsEmpty());
    for (const auto& Source : Level->ImportedLevel.MovingSolids)
    {
        auto* Mesh = Geometry->FindSolid(Source.ObjectUid);
        TestTrue(TEXT("Retail solid mesh remains registered after diagnostics release"), Mesh && Mesh->IsRegistered());
    }
    TArray<FRedFactionShadowReceiverState> ReceiverStates;
    Level->GatherOriginalShadowReceiverStates(ReceiverStates);
    TestEqual(TEXT("Every imported live solid enters receiver registration"), ReceiverStates.Num(),Geometry->GetSolidCount());
    int32 RetailClippedFaces = 0;
    for (const auto& SourceSolid : Level->ImportedLevel.MovingSolids)
    {
        auto* SolidMesh = Geometry->FindSolid(SourceSolid.ObjectUid);
        for (const auto& Face : SourceSolid.Faces)
        {
            if (Face.RawPlane.Y < 0.1 || Face.Flags & 0x44 || int16(uint16(Face.PortalValue)) > 0) continue;
            FVector LocalCenter = FVector::ZeroVector;
            for (int32 Index : Face.VertexIndices)
            { const auto P = SourceSolid.RawVertices[Index]; LocalCenter += FVector(P.X,-P.Z,P.Y)*100.0; }
            LocalCenter /= Face.VertexIndices.Num();
            const FVector WorldCenter = SolidMesh->GetComponentTransform().TransformPosition(LocalCenter);
            FRedFactionOriginalProjectedShadowReceiverMesh Packet;
            if (!Level->BuildOriginalProjectedShadowReceiverMesh(SolidMesh->GetComponentLocation(),
                WorldCenter+FVector(0,0,100),FVector::ForwardVector,200,3,2.5,1,Packet,Error)) continue;
            RetailClippedFaces = Packet.ClippedMovingPolygonCount;
            if (RetailClippedFaces > 0)
            {
                UE_LOG(LogTemp,Display,TEXT("RF_MOVING_SHADOW_RETAIL uid=%lld registered=%d matched=%d moving_faces=%d vertices=%d"),
                    SourceSolid.ObjectUid,Packet.RegisteredMovingSolidCount,Packet.MatchedMovingSolidCount,RetailClippedFaces,Packet.Positions.Num());
                break;
            }
        }
        if (RetailClippedFaces > 0) break;
    }
    TestTrue(TEXT("Real imported solid rings produce projected receivers"), RetailClippedFaces>0);
    const int64 Generation = Geometry->GetLevelGeneration();
    Level->SetImportedWorldPaused(true); Geometry->AdvanceMotion(1);
    TestEqual(TEXT("Level pause reaches motion host"), Geometry->GetMotionTimeSeconds(), 0.0);
    Level->SetImportedWorldPaused(false);
    const auto* MovableGroup = Level->ImportedLevel.MovingGroups.FindByPredicate([](const auto& G) { return G.IsRotating() || G.Keys.Num() > 1; });
    if (!TestNotNull(TEXT("Retail fixture has an activatable group"), MovableGroup)) return false;
    const auto& Group = *MovableGroup;
    TestTrue(TEXT("Committed retail mover can be exercised through owner"), Geometry->ActivateMover(Group.GetMoverUid(),-1,Generation));
    Geometry->AdvanceMotion(0.1f);
    const float Elapsed = Geometry->FindMover(Group.GetMoverUid())->ElapsedSeconds;
    Level->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);
    TestTrue(TEXT("Level graphics switch retains the motion owner"), Level->MovingGeometryActor == Geometry);
    TestEqual(TEXT("Level graphics switch retains source progress"), Geometry->FindMover(Group.GetMoverUid())->ElapsedSeconds,Elapsed);
    Level->ClearMovingGeometry();
    TestNull(TEXT("Explicit teardown clears the level reference"), Level->MovingGeometryActor.Get());
    TestEqual(TEXT("Teardown releases source meshes before GC"), Geometry->GetSolidCount(),0);
    TestFalse(TEXT("Late retail generation cannot reactivate old scene"), Geometry->ActivateMover(Group.GetMoverUid(),-1,Generation));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverEffectDeliveryTest,
    "UnrealRed.Mission.MoverEffectDelivery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverEffectDeliveryTest::RunTest(const FString& Parameters)
{
    TGuardValue<uint64> FrameGuard(GFrameCounter,GFrameCounter);
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("Effect world initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    Fixture.World->InitializeActorsForPlay(FURL()); Fixture.World->BeginPlay(); Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->ImportedLevel = MakeWorldGeometry();
    Level->ImportedLevel.MovingGroups[0].Keys[0].RawIntegerParameters[1] = 701;
    Level->ImportedLevel.MovingGroups[0].Keys[1].RawIntegerParameters[0] = 801;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    // Native item construction needs a live, published level.
    Level->bImportedLevelReadyForNetworkGameplay = Level->bRuntimeGeometryPublished = true;
    Level->RuntimeGeometryLevelGeneration = 1;
    auto& Event = Level->ImportedLevel.Events.AddDefaulted_GetRef();
    Event.EventUid = 801; Event.Kind = ERedFactionLevelEventKind::Message; Event.TypeName = TEXT("Message");
    Event.RawFloatParameter0 = -1; Event.ResolvedMessageText = TEXT("Lift arrived");
    Level->ImportedLightingEventIndexByUid.Add(801,0);
    if (!TestTrue(TEXT("Production mover owner builds"),Level->RebuildMovingGeometry(Error))) { AddError(Error); return false; }
    auto* Host = Level->MovingGeometryActor.Get();
    TestFalse(TEXT("Initial gate exists before pickups finish spawning"),Host->IsLinkedPickupEnabled(701));
    auto* Pickup = Fixture.World->SpawnActorDeferred<ARedFactionWeaponPickupActor>(ARedFactionWeaponPickupActor::StaticClass(),FTransform(FVector(2000,0,50)),Level);
    Pickup->bRestoresLife = true; Pickup->bRespawns = false; Pickup->bSpinAndHover = false; Pickup->PickupCount = 10;
    Pickup->ConfigureImportedPickup(0,701); Pickup->SetMoverPickupEnabled(Host->IsLinkedPickupEnabled(701));
    Pickup->FinishSpawning(FTransform(FVector(2000,0,50))); Level->SpawnedWeaponPickups.Add(Pickup);
    Host->BindLevelGeneration(1);
    auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(FVector(2000,0,96),FRotator::ZeroRotator);
    auto* Controller = Fixture.World->SpawnActor<APlayerController>(); Controller->Possess(Player);
    Player->SetPlayerState(Fixture.World->SpawnActor<APlayerState>());
    if (!TestTrue(TEXT("Pickup fixture owns a player-controlled pawn"),Player->IsPlayerControlled())) return false;
    if (!TestTrue(TEXT("Player loads entity-derived health owner"),Player->RefreshRedFactionVisual(true))) return false;
    Player->MaximumLife = 100; Player->CurrentLife = 50;
    Player->GetCapsuleComponent()->SetGenerateOverlapEvents(true); Pickup->PickupSphereComponent->UpdateOverlaps();
    TestTrue(TEXT("Player remains physically inside disabled pickup"),Pickup->PickupSphereComponent->IsOverlappingActor(Player));
    Pickup->HandlePickupOverlap(Pickup->PickupSphereComponent,Player,nullptr,0,false,FHitResult());
    TestEqual(TEXT("Disabled receipt grants no life"),Player->CurrentLife,50.0f);
    TestTrue(TEXT("Gate leaves logical activity and presentation intact"),Pickup->IsPickupActive() && !Pickup->IsHidden());
    Pickup->SetPickupPaused(true); Pickup->SetPickupPaused(false);
    TestFalse(TEXT("Unpausing cannot bypass mover gate"),Pickup->IsMoverPickupEnabled());
    Host->ActivateMover(101,-1,1); Host->AdvanceMotion(1); Host->AdvanceMotion(0.01f);
    FString Text,Persona,Audio; float Remaining=0,Total=0;
    TestTrue(TEXT("Arrival dispatches real mission event"),Level->GetActiveImportedMissionMessageState(Text,Persona,Audio,Remaining,Total));
    TestEqual(TEXT("Arrival selects linked event text"),Text,FString(TEXT("Lift arrived")));
    TestTrue(TEXT("Forward arrival enables collection"),Pickup->IsMoverPickupEnabled());
    TestEqual(TEXT("Flag update does not grant during event callback"),Player->CurrentLife,50.0f);
    ++GFrameCounter; Fixture.World->GetTimerManager().Tick(0.1f);
    ++GFrameCounter; Fixture.World->GetTimerManager().Tick(0.1f);
    TestEqual(TEXT("Existing occupant collects on next frame without reentry"),Player->CurrentLife,60.0f);
    Host->ActivateMover(101,-1,1); Host->AdvanceMotion(1); Host->AdvanceMotion(0.01f);
    TestFalse(TEXT("Reverse arrival retains disabled item gate"),Host->IsLinkedPickupEnabled(701));
    auto& Item = Level->ImportedLevel.Items.AddDefaulted_GetRef(); Item.ItemUid=701; Item.ClassName=TEXT("Handgun"); Item.Position=FVector(5000,0,0);
    Level->RebuildSpawnedWeaponPickups();
    if (TestEqual(TEXT("Real pickup factory rebuilds linked item"),Level->SpawnedWeaponPickups.Num(),1))
    {
        auto* Rebuilt = Level->SpawnedWeaponPickups[0].Get();
        TestFalse(TEXT("Rebuild preserves runtime collection gate"),Rebuilt->IsMoverPickupEnabled());
        Level->ConsumeImportedMoverEffect(2,101,{ERedFactionMoverEffect::SetLinkedPickupEnabled,701,true});
        TestFalse(TEXT("Stale generation cannot enable rebuilt pickup"),Rebuilt->IsMoverPickupEnabled());
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverEffectReentrancyTest,
    "UnrealRed.Mission.MoverEffectReentrancy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverEffectReentrancyTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"),Fixture.Initialize(Error))) return false;
    auto* Host=Fixture.World->SpawnActor<ARedFactionMovingGeometryActor>(); auto Source=MakeWorldGeometry();
    Source.MovingGroups[0].Keys[0].RawIntegerParameters[1]=701; Source.MovingGroups[0].Keys[1].RawIntegerParameters[0]=801;
    if (!TestTrue(TEXT("Source initializes"),Host->Initialize(Source,false,ERedFactionGraphicsPipeline::Unreal,Error))) return false;
    TArray<ERedFactionMoverEffect> Order;
    Host->OnEffect.BindLambda([&](int64 Generation,int64 Uid,const FRedFactionMoverEffect& Effect)
    {
        Order.Add(Effect.Kind);
        if (Effect.Kind==ERedFactionMoverEffect::ActivateKeyEvent)
        {
            TestFalse(TEXT("Later pickup effect cannot run ahead of key event"),Host->IsLinkedPickupEnabled(701));
            Host->ClearRuntime(); // callback invalidates every original array reference
        }
    });
    Host->BindLevelGeneration(1); Host->ActivateMover(101,-1,1); Host->AdvanceMotion(1); Host->AdvanceMotion(0.01f);
    TestTrue(TEXT("Key callback was reached"),Order.Contains(ERedFactionMoverEffect::ActivateKeyEvent));
    TestEqual(TEXT("Callback replacement retires host generation"),Host->GetLevelGeneration(),int64(0));
    TestEqual(TEXT("No obsolete post-key pickup effect delivered"),Order.FilterByPredicate([](auto K){return K==ERedFactionMoverEffect::SetLinkedPickupEnabled;}).Num(),1);
    TestEqual(TEXT("No collision iteration survives callback cleanup"),Host->GetSolidCount(),0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverAudioDeliveryTest,
    "UnrealRed.Mission.MoverAudioDelivery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverAudioDeliveryTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("Audio world initialized"),Fixture.Initialize(Error))) return false;
    auto Source=MakeWorldGeometry(); Source.LogicalFileName=TEXT("l14s2.rfl");
    auto& Group=Source.MovingGroups[0]; Group.RawBehaviorBooleans[0]=1; Group.Sounds.SetNum(4);
    for(auto& Sound:Group.Sounds) { Sound.Name=TEXT("player_respawn.wav"); Sound.Volume=0.4f; }
    auto* Host=Fixture.World->SpawnActor<ARedFactionMovingGeometryActor>();
    if (!TestTrue(TEXT("Audio source initializes"),Host->Initialize(Source,false,ERedFactionGraphicsPipeline::Unreal,Error))) return false;
    Host->BindLevelGeneration(1);
    TestFalse(TEXT("Stale audio callback rejected"),Host->PresentAudioEffect(101,{ERedFactionMoverEffect::DepartAudio,-1,true,1},2,Error));
    if (!TestTrue(TEXT("Departure decodes actual retail WAV"),Host->PresentAudioEffect(101,{ERedFactionMoverEffect::DepartAudio,-1,true,1},1,Error))) { AddError(Error); return false; }
    auto* Voice=Host->AudioVoices.FindByPredicate([](const auto& V){return V.Slot==1;});
    if (!TestNotNull(TEXT("Movement sound has retained voice"),Voice)) return false;
    TestFalse(TEXT("Retained movement voice is not forced to loop"),Voice->Wave->bLooping);
    TestTrue(TEXT("Real PCM was queued"),Voice->Wave->GetAvailableAudioByteCount()>0);
    TestEqual(TEXT("L14S2 doubles RF minimum distance in centimetres"),Voice->Component->AttenuationOverrides.AttenuationShapeExtents.X,1000.0);
    auto* Old=Voice->Component.Get();
    Host->SetImportedWorldPaused(true); TestTrue(TEXT("Pause reaches owned sound"),Old->bIsPaused);
    Host->SetImportedWorldPaused(false);
    TestTrue(TEXT("Arrival stops movement and starts stop slot"),Host->PresentAudioEffect(101,{ERedFactionMoverEffect::StopAudio},1,Error));
    TestFalse(TEXT("Stopped movement component is unregistered"),Old->IsRegistered());
    TestTrue(TEXT("Stop effect starts slot2"),Host->AudioVoices.ContainsByPredicate([](const auto& V){return V.Slot==2;}));
    Host->PresentAudioEffect(101,{ERedFactionMoverEffect::StopLoopAudio},1,Error);
    TestTrue(TEXT("Movement-only stop preserves stop sound"),Host->AudioVoices.ContainsByPredicate([](const auto& V){return V.Slot==2;}));
    Group.Sounds[1].Name=TEXT("DoorLoop_01.wav");
    Host->Initialize(Source,false,ERedFactionGraphicsPipeline::Unreal,Error); Host->BindLevelGeneration(2);
    TestTrue(TEXT("Metadata-looped movement starts"),Host->PresentAudioEffect(101,{ERedFactionMoverEffect::DepartAudio,-1,true,1},2,Error));
    auto* Looped=Host->AudioVoices.FindByPredicate([](const auto& V){return V.Slot==1;});
    TestTrue(TEXT("Bluebeard metadata owns looping"),Looped && Looped->Wave->bLooping);
    Group.Sounds[1].Name.Reset(); Host->Initialize(Source,false,ERedFactionGraphicsPipeline::Unreal,Error); Host->BindLevelGeneration(2);
    TestTrue(TEXT("Door closing sound dispatches"),Host->PresentAudioEffect(101,{ERedFactionMoverEffect::DepartAudio,-1,false,0},2,Error));
    TestTrue(TEXT("Closing direction selects slot3"),Host->AudioVoices.ContainsByPredicate([](const auto& V){return V.Slot==3;}));
    Host->ClearRuntime(); TestTrue(TEXT("Cleanup releases all wave/voice references"),Host->AudioVoices.IsEmpty());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionSoundLoopMetadataTest,
    "UnrealRed.Audio.SoundLoopMetadata",EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionSoundLoopMetadataTest::RunTest(const FString& Parameters)
{
    TMap<FString,bool> Sounds; FString Error;
    const FString Text=TEXT("// +Looping Sound is not a record\n$Sound: \"data\\audio\\Door.wav\"\n$Folder: \"Foley\"\n+Looping Sound\n+Loop Start: 12\n$Sound: \"End.wav\"\n$Folder: \"Foley\"\n");
    TestTrue(TEXT("Bluebeard loop records parse"),FRedFactionGlobalSoundRuntime::ParseLoopingMetadata(Text,Sounds,Error));
    TestTrue(TEXT("Filename comparison ignores Windows directory/case"),Sounds.FindRef(TEXT("door.wav")));
    TestTrue(TEXT("Following record is independently nonlooping"),Sounds.Contains(TEXT("end.wav")) && !Sounds.FindRef(TEXT("end.wav")));
    TestFalse(TEXT("Contradictory basename metadata cannot silently select a value"),FRedFactionGlobalSoundRuntime::ParseLoopingMetadata(Text+TEXT("$Sound: \"other\\Door.wav\"\n"),Sounds,Error));
    TestTrue(TEXT("Failed parse publishes no partial metadata"),Sounds.IsEmpty());
    TestFalse(TEXT("Loop without a sound cannot bind stale identity"),FRedFactionGlobalSoundRuntime::ParseLoopingMetadata(TEXT("+Looping Sound\n"),Sounds,Error));
    TestFalse(TEXT("Unquoted filename rejected"),FRedFactionGlobalSoundRuntime::ParseLoopingMetadata(TEXT("$Sound: file.wav\n"),Sounds,Error));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverMissionActivationTest,
    "UnrealRed.Mission.MoverMissionActivation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverMissionActivationTest::RunTest(const FString& Parameters)
{
    TGuardValue<uint64> FrameGuard(GFrameCounter, GFrameCounter);
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->ImportedLevel = MakeWorldGeometry();
    auto SecondMover = MakeWorldMover(201); SecondMover.LinkedObjectUids1.Reset();
    Level->ImportedLevel.MovingGroups.Add(SecondMover);
    Level->ImportedLevel.MovingGroups[0].Keys[1].RawIntegerParameters[0] = 804;
    auto AddEvent = [Level](int64 Uid, ERedFactionLevelEventKind Kind, TArray<int64> Targets, float Delay = 0)
    {
        auto& Event = Level->ImportedLevel.Events.AddDefaulted_GetRef();
        Event.EventUid = Uid; Event.Kind = Kind; Event.TargetUids = MoveTemp(Targets); Event.DelaySeconds = Delay;
        Level->ImportedLightingEventIndexByUid.Add(Uid, Level->ImportedLevel.Events.Num()-1);
    };
    AddEvent(801, ERedFactionLevelEventKind::Delay, {101});
    AddEvent(802, ERedFactionLevelEventKind::Delay, {101}, 0.25f);
    AddEvent(803, ERedFactionLevelEventKind::Switch, {101});
    AddEvent(804, ERedFactionLevelEventKind::Message, {201});
    Level->ImportedLevel.Events.Last().ResolvedMessageText = TEXT("Mission lift arrived");
    Level->ImportedLevel.Events.Last().RawFloatParameter0 = -1;
    AddEvent(805, ERedFactionLevelEventKind::Switch, {802});
    Level->ImportedLevel.Events.Last().RawState = 0;
    Level->ImportedLevel.Events.Last().RawBooleanParameter0 = 1;
    Level->ImportedLevel.Events[2].RawState = 0;
    Level->ImportedLevel.Events[2].RawBooleanParameter0 = 1;
    auto& Trigger = Level->ImportedLevel.Triggers.AddDefaulted_GetRef();
    Trigger.TriggerUid = 901; Trigger.ClassName = TEXT("Trigger Event"); Trigger.bNpcActivates = true; Trigger.NpcActivationMode = 1;
    Trigger.bUseBoxVolume = true; Trigger.BoxExtent = FVector(200); Trigger.LinkedIds = {802};
    Trigger.ResetsCount = -1;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    if (!TestTrue(TEXT("World host prepared"), Level->RebuildMovingGeometry(Error))) { AddError(Error); return false; }
    auto* Host = Level->MovingGeometryActor.Get(); Host->BindLevelGeneration(1);
    TestTrue(TEXT("Pass-through event admits current mover"), Level->ActivateImportedMissionEvent(801));
    TestTrue(TEXT("Event activated actual motion state"), Host->FindMover(101)->IsActive());
    Host->AdvanceMotion(0.25f);
    TestTrue(TEXT("Mission activation moves collision mesh"), Host->FindSolid(301)->GetComponentLocation().X > 0);
    TestFalse(TEXT("Stale stop cannot affect mover"), Host->StopMover(101,2));
    TestTrue(TEXT("Switch off is dispatched"), Level->ActivateImportedMissionEvent(803));
    TestFalse(TEXT("Switch off stops instead of reversing"), Host->FindMover(101)->IsActive());
    const FVector3f StoppedPosition = Host->FindMover(101)->RawPosition;
    TestTrue(TEXT("Switch on is dispatched"), Level->ActivateImportedMissionEvent(803));
    TestTrue(TEXT("Switch on resumes motion"), Host->FindMover(101)->IsActive());
    TestTrue(TEXT("Restart keeps current position"), Host->FindMover(101)->RawPosition.Equals(StoppedPosition));
    Host->StopMover(101,1);
    Level->RebuildImportedSceneInteractions();
    const int32 Interaction = Level->SceneInteractions.IndexOfByPredicate([](const auto& I) { return I.SourceTriggerIndex == 0; });
    if (!TestTrue(TEXT("Real trigger has spatial interaction"), Interaction != INDEX_NONE)) return false;
    auto* Npc = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    TestTrue(TEXT("Trigger routes delayed mission link"), Level->ActivateImportedTriggerMissionLinks(Interaction,Npc,false));
    TestFalse(TEXT("Delay has not moved the lift"), Host->FindMover(101)->IsActive());
    Level->UpdatePendingImportedLightingEvents(0.1f);
    TestFalse(TEXT("Authored delay remains pending"), Host->FindMover(101)->IsActive());
    Level->UpdatePendingImportedLightingEvents(0.2f);
    TestTrue(TEXT("Delayed trigger starts mover"), Host->FindMover(101)->IsActive());
    TestEqual(TEXT("Delay retained originating trigger identity"), Host->FindMover(101)->TriggerUid,int64(901));
    // RF stop preserves elapsed time but clears speed; restart follows the
    // source minimum-speed branch, rather than restarting the segment clock.
    Host->AdvanceMotion(30); Host->AdvanceMotion(0.01f);
    FString Text, Persona, Audio; float Remaining=0,Total=0;
    TestTrue(TEXT("Mission-driven arrival reaches linked event"),Level->GetActiveImportedMissionMessageState(Text,Persona,Audio,Remaining,Total));
    TestEqual(TEXT("Correct arrival message"),Text,FString(TEXT("Mission lift arrived")));
    TestEqual(TEXT("Arrival event forwards originating mover UID"),Host->FindMover(201)->TriggerUid,int64(101));
    Level->SceneInteractions[Interaction].LinkedIds = {101,101}; ++GFrameCounter;
    TestTrue(TEXT("Direct duplicate mover links commit trigger"),Level->ActivateImportedTriggerMissionLinks(Interaction,Npc,false));
    TestEqual(TEXT("Direct links preserve trigger context"),Host->FindMover(101)->TriggerUid,int64(901));
    TestEqual(TEXT("One trigger activation for duplicate links"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,2);
    Host->StopMover(101,1);
    TestTrue(TEXT("Switch off accepts delayed reverse chain"), Level->ActivateImportedMissionEvent(805));
    Level->UpdatePendingImportedLightingEvents(0.3f);
    TestFalse(TEXT("Generic reverse through Delay cannot start or reverse mover"),Host->FindMover(101)->IsActive());
    TestTrue(TEXT("Switch on accepts delayed forward chain"), Level->ActivateImportedMissionEvent(805));
    Level->UpdatePendingImportedLightingEvents(0.3f);
    TestTrue(TEXT("Forward direction survives delayed resume"),Host->FindMover(101)->IsActive());
    TestTrue(TEXT("Switch off while mover active remains an admitted chain"), Level->ActivateImportedMissionEvent(805));
    Level->UpdatePendingImportedLightingEvents(0.3f);
    TestTrue(TEXT("Generic reverse suppression does not stop active mover"),Host->FindMover(101)->IsActive());
    Host->StopMover(101,1);
    Level->AppliedImportedLevelDescriptor.Generation = 2;
    FString ValidationError;
    TestFalse(TEXT("Replaced host cannot admit mission activation"),Level->ValidateImportedMissionEventGraph(0,ValidationError));
    ++GFrameCounter;
    TestFalse(TEXT("Stale direct trigger owner rejected before commit"),Level->ActivateImportedTriggerMissionLinks(Interaction,Npc,false));
    TestFalse(TEXT("Stale scene stays stopped"),Host->FindMover(101)->IsActive());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverStopRuntimeTest,
    "UnrealRed.Mission.MoverStopRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverStopRuntimeTest::RunTest(const FString& Parameters)
{
    FString Error; FRedFactionMoverRuntime State; TArray<FRedFactionMoverEffect> Effects;
    TestFalse(TEXT("Uninitialized stop rejected"),State.Stop());
    auto Group = MakeWorldMover(); State.Initialize(Group,Error); State.Activate(901,Effects);
    State.Step({0.25f,250},Effects);
    const FVector3f Position = State.RawPosition; const float Distance = State.TravelledDistance;
    const uint32 Flags = State.Flags; const float Elapsed = State.ElapsedSeconds;
    TestTrue(TEXT("Stop accepted"),State.Stop());
    TestFalse(TEXT("Non-ramped stop clears target"),State.IsActive());
    TestEqual(TEXT("Stop clears speed"),State.Speed,0.0f);
    TestEqual(TEXT("Stop retains direction flags"),State.Flags,Flags);
    TestEqual(TEXT("Stop retains elapsed"),State.ElapsedSeconds,Elapsed);
    TestEqual(TEXT("Stop retains travelled distance"),State.TravelledDistance,Distance);
    TestTrue(TEXT("Stop retains position"),State.RawPosition.Equals(Position));
    State.Activate(902,Effects); TestEqual(TEXT("Restart stores new trigger"),State.TriggerUid,int64(902));
    Group = MakeWorldMover(201,true); Group.RawMovementMode=5;
    Group.Keys[0].RawFloatParameters={0,10,10,1,2};
    State.Initialize(Group,Error); State.Activate(901,Effects); State.Step({0.25f,250},Effects);
    State.Stop();
    TestTrue(TEXT("Ramped stop keeps target while setting ramp-down"),State.IsActive() && (State.Flags&0x20));
    TestTrue(TEXT("Stop does not clear an unfinished ramp-up"),(State.Flags&0x10)!=0);
    TestEqual(TEXT("Stop resets ramp clock"),State.RampSeconds,0.0f);
    State.Step({1.0f,1250},Effects);
    TestTrue(TEXT("RF ramp-up branch takes precedence for this frame"),State.IsActive() && !(State.Flags&0x10));
    State.Step({1.0f,2250},Effects);
    TestFalse(TEXT("Ramp-down eventually clears target"),State.IsActive());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverOccupancyWorldTest,
    "UnrealRed.Mission.MoverOccupancyWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverOccupancyWorldTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) return false;
    Fixture.World->InitializeActorsForPlay(FURL()); Fixture.World->BeginPlay(); Fixture.World->GetWorldSettings()->NotifyBeginPlay();
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->ImportedLevel = MakeWorldGeometry();
    auto& Group = Level->ImportedLevel.MovingGroups[0]; Group.RawMovementMode = 2; Group.RawBehaviorBooleans[0] = 1;
    Group.Keys[1].RawFloatParameters[0] = 0.5f;
    auto& Trigger = Level->ImportedLevel.Triggers.AddDefaulted_GetRef();
    Trigger.TriggerUid = 901; Trigger.Position = FVector(2000,0,100); Trigger.SphereRadius = 100;
    Trigger.bDisabled = true; Trigger.bNpcActivates = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    if (!TestTrue(TEXT("Production geometry owner initializes"), Level->RebuildMovingGeometry(Error))) { AddError(Error); return false; }
    auto* Host = Level->MovingGeometryActor.Get(); Host->BindLevelGeneration(1); Host->ActivateMover(101,901,1);
    FActorSpawnParameters SpawnParameters; SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto SpawnBody = [&]() { return Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(
        ARedFactionBrowserCharacter::StaticClass(), Trigger.Position, FRotator::ZeroRotator, SpawnParameters); };
    auto* Entity = SpawnBody();
    if (!TestNotNull(TEXT("Entity body spawned"),Entity)) return false;
    auto PlaceEntity = [Entity](const FVector& SourcePoint)
    { Entity->SetActorLocation(SourcePoint + FVector::UpVector * Entity->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()); };
    PlaceEntity(Trigger.Position); Entity->SetActorEnableCollision(false); Entity->SetActorHiddenInGame(true);
    auto Query = [Level](bool Endpoint = true) { return Level->QueryImportedMoverOccupancy(1,101,901,Endpoint); };
    TestTrue(TEXT("Disabled trigger, hidden entity and collision-off still occupy"), Query().bClosingOccupied);
    Trigger.SphereRadius = 10;
    TestTrue(TEXT("UE capsule center lies outside the small RF volume"),
        FVector::Distance(Entity->GetActorLocation(), Trigger.Position) > Trigger.SphereRadius);
    TestTrue(TEXT("RF foot origin occupies even with capsule center outside"),Query().bClosingOccupied);
    Trigger.SphereRadius = 100;
    PlaceEntity(Trigger.Position + FVector(100,0,0));
    TestFalse(TEXT("Sphere surface is excluded"), Query().bEndpointOccupied);
    PlaceEntity(Trigger.Position + FVector(99.99,0,0));
    TestTrue(TEXT("Point just inside sphere is included"), Query().bEndpointOccupied);
    PlaceEntity(Trigger.Position + FVector(101,0,0));
    TestFalse(TEXT("Capsule overlap cannot substitute for common-object origin"), Query().bClosingOccupied);
    PlaceEntity(Trigger.Position + FVector(72,72,0));
    TestTrue(TEXT("Fast distance includes diagonal outside Euclidean sphere"), Query().bClosingOccupied);
    PlaceEntity(Trigger.Position + FVector(76,64,0));
    TestFalse(TEXT("Fast distance excludes diagonal inside Euclidean sphere"), Query().bClosingOccupied);
    PlaceEntity(Trigger.Position);
    Host->AdvanceMotion(1); Host->AdvanceMotion(0.01f);
    TestTrue(TEXT("Door waits at forward endpoint"), (Host->FindMover(101)->Flags & 1) != 0);
    const int64 BeforeHold = Host->FindMover(101)->WaitDeadlineMilliseconds;
    Host->AdvanceMotion(0.5f);
    TestTrue(TEXT("World occupancy extends authored wait"), Host->FindMover(101)->WaitDeadlineMilliseconds > BeforeHold);
    PlaceEntity(Trigger.Position + FVector(500,0,0)); Host->AdvanceMotion(0.5f);
    TestEqual(TEXT("Empty volume permits closing segment"), Host->FindMover(101)->TargetKey,0);
    PlaceEntity(Trigger.Position); Host->AdvanceMotion(0.1f);
    TestTrue(TEXT("Entity in closing trigger reverses mover"), (Host->FindMover(101)->Flags & 0x2000) != 0);
    TestEqual(TEXT("Closing reversal targets open key"),Host->FindMover(101)->TargetKey,1);
    Entity->bCombatDead = true;
    TestTrue(TEXT("Dying source entity still participates"), Query().bClosingOccupied);
    Entity->bDeathPresentationFinalized = true;
    TestFalse(TEXT("Finalized unowned respawn body no longer blocks"), Query().bClosingOccupied);
    auto* Corpse = SpawnBody(); if (!TestNotNull(TEXT("Corpse body spawned"),Corpse)) return false; Corpse->bCombatDead = true;
    TestTrue(TEXT("Actual corpse conversion succeeds"),Corpse->ConvertToMultiplayerCorpse()); Corpse->SetActorLocation(Trigger.Position + FVector::UpVector * Corpse->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    TestFalse(TEXT("Closing check excludes corpses"), Query(false).bClosingOccupied);
    TestFalse(TEXT("Closing query cannot retire corpse"),Corpse->IsDecodedCorpseRetiring());
    Entity->bDeathPresentationFinalized = false;
    TestTrue(TEXT("Entity is preferred over co-located corpse"),Query().bEndpointOccupied);
    TestFalse(TEXT("Entity presence suppresses corpse retirement"),Corpse->IsDecodedCorpseRetiring());
    PlaceEntity(Trigger.Position+FVector(500,0,0));
    TestTrue(TEXT("Corpse alone holds endpoint open"),Query().bEndpointOccupied);
    TestTrue(TEXT("Endpoint schedules existing retirement owner"),Corpse->IsDecodedCorpseRetiring());
    const double RetirementStart = Corpse->RetainedCorpseRetirementStartServerTimeSeconds;
    TestTrue(TEXT("Fading corpse remains an endpoint occupant"),Query().bEndpointOccupied);
    TestEqual(TEXT("Repeated holds do not restart corpse retirement"),Corpse->RetainedCorpseRetirementStartServerTimeSeconds,RetirementStart);
    Fixture.World->TimeSeconds = RetirementStart + 2;
    TestFalse(TEXT("Expired corpse shell no longer holds door"),Query().bEndpointOccupied);
    auto* EarlyRagdoll = SpawnBody(); if (!TestNotNull(TEXT("Early visual body spawned"),EarlyRagdoll)) return false; EarlyRagdoll->bCombatDead = true;
    TestTrue(TEXT("Second corpse converts"),EarlyRagdoll->ConvertToMultiplayerCorpse()); EarlyRagdoll->SetActorLocation(Trigger.Position + FVector::UpVector * EarlyRagdoll->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    EarlyRagdoll->DeathRagdollSourceActor = Entity;
    TestFalse(TEXT("Early Unreal ragdoll does not become RF corpse before handoff"),Query().bEndpointOccupied);
    TestFalse(TEXT("Early visual body is not retired by doorway"),EarlyRagdoll->IsDecodedCorpseRetiring());
    Entity->bDeathPresentationFinalized = true;
    TestTrue(TEXT("Finalization admits the retained type-7 body"),Query().bEndpointOccupied);
    EarlyRagdoll->Destroy(); Corpse->Destroy(); Entity->bDeathPresentationFinalized = false;
    Trigger.bUseBoxVolume = true; Trigger.BoxExtent = FVector(100,20,30); Trigger.Orientation.Rotation = FRotator(0,90,0);
    PlaceEntity(Trigger.Position + Trigger.Orientation.Rotation.RotateVector(FVector(0,20,0)));
    TestTrue(TEXT("Oriented box face is included"),Query().bClosingOccupied);
    PlaceEntity(Trigger.Position + Trigger.Orientation.Rotation.RotateVector(FVector(0,20.01,0)));
    TestFalse(TEXT("No padded trigger extent in mover test"),Query().bClosingOccupied);
    const FTransform Placement(FRotator(0,30,0),FVector(500,200,50),FVector(2,3,1)); Host->SetActorTransform(Placement);
    PlaceEntity(Placement.TransformPosition(Trigger.Position));
    TestTrue(TEXT("Occupancy follows placed level transform"),Query().bClosingOccupied);
    TestFalse(TEXT("Stale generation query rejected"),Level->QueryImportedMoverOccupancy(2,101,901,true).bEndpointOccupied);
    TestFalse(TEXT("Different trigger context rejected"),Level->QueryImportedMoverOccupancy(1,101,902,true).bEndpointOccupied);
    Entity->bPreviewEnemyHasOriginalSourceEntity = true; Entity->PreviewEnemySourceEntityUid = 501;
    Level->ImportedLevel.Entities.AddDefaulted_GetRef().EntityUid = 501;
    TestTrue(TEXT("Authored character registers common lifetime"),Level->RegisterRuntimeCharacterForImportedEntity(501,Entity,1));
    Entity->bDeathPresentationFinalized = true;
    TestTrue(TEXT("Source common object remains until retirement"),Query().bClosingOccupied);
    Level->QueueImportedEntityCommonObjectRemoval(501,Entity,1);
    TestTrue(TEXT("Pending removal still occupies"),Query().bClosingOccupied);
    Level->DrainImportedEntityCommonObjectRemovals(0);
    TestFalse(TEXT("Retired source identity no longer occupies"),Query().bClosingOccupied);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverOccupancyReentrancyTest,
    "UnrealRed.Mission.MoverOccupancyReentrancy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverOccupancyReentrancyTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"),Fixture.Initialize(Error))) return false;
    auto Source = MakeWorldGeometry(); Source.MovingGroups[0].RawMovementMode=2;
    Source.MovingGroups[0].RawBehaviorBooleans[0]=1; Source.MovingGroups[0].Keys[1].RawFloatParameters[0]=0.5f;
    auto* Host=Fixture.World->SpawnActor<ARedFactionMovingGeometryActor>();
    if (!TestTrue(TEXT("Host initializes"),Host->Initialize(Source,false,ERedFactionGraphicsPipeline::Unreal,Error))) return false;
    Host->BindLevelGeneration(1); Host->ActivateMover(101,901,1); int32 Calls=0;
    Host->QueryOccupancy.BindLambda([&](int64 Generation,int64 MoverUid,int64 TriggerUid,bool Endpoint)
    {
        ++Calls; TestTrue(TEXT("Only expired endpoint requests corpse checks"),Endpoint);
        TestEqual(TEXT("Query receives retained trigger"),TriggerUid,int64(901));
        Host->ClearRuntime(); return FRedFactionMoverOccupancyState{true,true};
    });
    Host->AdvanceMotion(1); Host->AdvanceMotion(0.01f); Host->AdvanceMotion(0.2f);
    TestEqual(TEXT("No corpse query while wait deadline remains"),Calls,0);
    Host->SetImportedWorldPaused(true); Host->AdvanceMotion(1);
    TestEqual(TEXT("Paused host never queries occupancy"),Calls,0);
    Host->SetImportedWorldPaused(false); Host->AdvanceMotion(0.3f);
    TestEqual(TEXT("Endpoint queries after wait expiration"),Calls,1);
    TestEqual(TEXT("Callback cleanup invalidates old state safely"),Host->GetLevelGeneration(),int64(0));
    TestFalse(TEXT("Cleanup removes occupancy consumer"),Host->QueryOccupancy.IsBound());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMoverSpecializedEventsTest,
    "UnrealRed.Mission.MoverSpecializedEvents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMoverSpecializedEventsTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"),Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Level=Fixture.World->SpawnActor<ARedFactionImportedLevelActor>(); Level->ImportedLevel=MakeWorldGeometry();
    auto Rotor=MakeWorldMover(201,true); Rotor.LinkedObjectUids1.Reset(); Rotor.Keys[0].RawFloatParameters={0,4,8,0,0};
    Level->ImportedLevel.MovingGroups.Add(Rotor);
    auto AddEvent=[Level](int64 Uid,ERedFactionLevelEventKind Kind,TArray<int64> Targets)->FRedFactionLevelEvent&
    {
        auto& Event=Level->ImportedLevel.Events.AddDefaulted_GetRef(); Event.EventUid=Uid; Event.Kind=Kind; Event.TargetUids=MoveTemp(Targets);
        Level->ImportedLightingEventIndexByUid.Add(Uid,Level->ImportedLevel.Events.Num()-1); return Event;
    };
    AddEvent(801,ERedFactionLevelEventKind::ReverseMover,{101,101,805,999}).RawState=0;
    AddEvent(802,ERedFactionLevelEventKind::ReverseMover,{101}).RawState=7;
    AddEvent(803,ERedFactionLevelEventKind::MoverPause,{101,804,901,701,999});
    AddEvent(804,ERedFactionLevelEventKind::Delay,{805}).DelaySeconds=0.1f;
    auto& Message=AddEvent(805,ERedFactionLevelEventKind::Message,{});
    Message.ResolvedMessageText=TEXT("Pause forwarded"); Message.RawFloatParameter0=-1;
    auto& Resume=AddEvent(806,ERedFactionLevelEventKind::Switch,{803}); Resume.RawState=0; Resume.RawBooleanParameter0=1;
    auto& Modify=AddEvent(807,ERedFactionLevelEventKind::ModifyRotatingMover,{201,201,999});
    Modify.RawStringParameter0=TEXT("iNcReAsE"); Modify.RawFloatParameter0=25;
    auto& ModifyOff=AddEvent(809,ERedFactionLevelEventKind::Switch,{807}); ModifyOff.RawState=0; ModifyOff.RawBooleanParameter0=1;
    AddEvent(810,ERedFactionLevelEventKind::ReverseMover,{810});
    auto& Trigger=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Trigger.TriggerUid=901; Trigger.ClassName=TEXT("Trigger Event"); Trigger.bDisabled=true;
    auto& Ambient=Level->ImportedLevel.AmbientSounds.AddDefaulted_GetRef(); Ambient.SoundUid=701;
    Level->AppliedImportedLevelDescriptor=Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay=true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    if (!TestTrue(TEXT("World host builds"),Level->RebuildMovingGeometry(Error))) { AddError(Error); return false; }
    auto* Host=Level->MovingGeometryActor.Get(); Host->BindLevelGeneration(1);
    TestTrue(TEXT("Idle reverse accepted"),Level->ActivateImportedMissionEvent(801));
    TestFalse(TEXT("Reverse suppresses generic mover start"),Host->FindMover(101)->IsActive());
    TestTrue(TEXT("Local-only self target is not a graph cycle"),Level->ActivateImportedMissionEvent(810));
    Host->ActivateMover(101,55,1); Host->AdvanceMotion(0.25f);
    const FVector Before=Host->FindSolid(301)->GetComponentLocation();
    TestTrue(TEXT("Directional reverse dispatches"),Level->ActivateImportedMissionEvent(801));
    TestEqual(TEXT("Duplicate reversal does not undo direction"),Host->FindMover(101)->TargetKey,0);
    FString Text,Persona,Audio;
    TestFalse(TEXT("Reverse does not forward linked message"),Level->GetActiveImportedMissionMessage(Text,Persona,Audio));
    Host->AdvanceMotion(0.1f);
    TestTrue(TEXT("Actual collision mesh travels back"),Host->FindSolid(301)->GetComponentLocation().X<Before.X);
    TestTrue(TEXT("Any nonzero state selects reverse-going mover"),Level->ActivateImportedMissionEvent(802));
    TestEqual(TEXT("Nonzero direction selection flips it forward"),Host->FindMover(101)->TargetKey,1);
    Level->SetRuntimeAmbientSoundEnabledByUid(701,false);
    TestTrue(TEXT("Pause handler and generic targets admitted"),Level->ActivateImportedMissionEvent(803));
    const FVector Paused=Host->FindSolid(301)->GetComponentLocation(); Host->AdvanceMotion(0.2f);
    TestTrue(TEXT("Pause freezes world geometry"),Host->FindSolid(301)->GetComponentLocation().Equals(Paused));
    TestFalse(TEXT("Pause forwards trigger enable"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    bool AmbientEnabled=false; Level->GetRuntimeAmbientSoundEnabledByUid(701,AmbientEnabled);
    TestTrue(TEXT("Pause forwards ambient enable"),AmbientEnabled);
    Level->UpdatePendingImportedLightingEvents(0.11f);
    TestTrue(TEXT("Pause forwards delayed event"),Level->GetActiveImportedMissionMessage(Text,Persona,Audio));
    TestEqual(TEXT("Forwarded message is correct"),Text,FString(TEXT("Pause forwarded")));
    Level->ImportedLevel.Events[*Level->ImportedLightingEventIndexByUid.Find(803)].DelaySeconds=0.2f;
    TestTrue(TEXT("Switch-off schedules reverse pause handler"),Level->ActivateImportedMissionEvent(806));
    TestTrue(TEXT("Resume waits for authored delay"),(Host->FindMover(101)->Flags&0x80)!=0);
    Level->UpdatePendingImportedLightingEvents(0.21f);
    TestFalse(TEXT("Delayed reverse resumes mover"),(Host->FindMover(101)->Flags&0x80)!=0);
    TestTrue(TEXT("Reverse pause forwards trigger disable"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    Level->GetRuntimeAmbientSoundEnabledByUid(701,AmbientEnabled); TestFalse(TEXT("Reverse pause forwards ambient disable"),AmbientEnabled);
    Host->AdvanceMotion(0.1f); TestFalse(TEXT("Resumed collision moves"),Host->FindSolid(301)->GetComponentLocation().Equals(Paused));
    TestTrue(TEXT("Modify dispatches duplicate targets"),Level->ActivateImportedMissionEvent(807));
    TestEqual(TEXT("Duplicate Increase compounds travel time"),Host->FindMover(201)->GetSource().Keys[0].RawFloatParameters[1],2.25f);
    TestEqual(TEXT("Backward duration modified too"),Host->FindMover(201)->GetSource().Keys[0].RawFloatParameters[2],4.5f);
    TestFalse(TEXT("Modify does not start idle rotor"),Host->FindMover(201)->IsActive());
    TestTrue(TEXT("Modify reverse branch admitted"),Level->ActivateImportedMissionEvent(809));
    TestEqual(TEXT("Reverse Modify neither modifies nor forwards"),Host->FindMover(201)->GetSource().Keys[0].RawFloatParameters[1],2.25f);
    auto& ModifyAgain=Level->ImportedLevel.Events[*Level->ImportedLightingEventIndexByUid.Find(807)];
    ModifyAgain.RawStringParameter0=TEXT(" Increase"); ModifyAgain.RawFloatParameter0=100; ModifyAgain.TargetUids={201};
    TestTrue(TEXT("Nonmatching string takes fallback"),Level->ActivateImportedMissionEvent(807));
    TestEqual(TEXT("Fallback adds percentage without trimming"),Host->FindMover(201)->GetSource().Keys[0].RawFloatParameters[1],4.5f);
    Host->StopMover(101,1); Level->ImportedLevel.Events[*Level->ImportedLightingEventIndexByUid.Find(803)].DelaySeconds=0;
    TestTrue(TEXT("Pause on idle mover still forwards activation"),Level->ActivateImportedMissionEvent(803));
    TestTrue(TEXT("Idle mover is now active but paused"),Host->FindMover(101)->IsActive() && (Host->FindMover(101)->Flags&0x80));
    TestFalse(TEXT("Stale direct control rejected"),Host->SetMoverPausedForEvent(101,false,2));
    Level->AppliedImportedLevelDescriptor.Generation=2;
    TestFalse(TEXT("Stale host cannot admit specialized event"),Level->ValidateImportedMissionEventGraph(0,Error));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionLevelStartupTest,
    "UnrealRed.Mission.LevelStartup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionLevelStartupTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"),Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Level=Fixture.World->SpawnActor<ARedFactionImportedLevelActor>(); Level->ImportedLevel=MakeWorldGeometry();
    Level->ImportedLevel.LogicalFileName=TEXT("L20S2.rfl");
    auto Rotor=MakeWorldMover(201,true); Level->ImportedLevel.MovingGroups.Add(Rotor);
    auto DelayedMover=MakeWorldMover(401); DelayedMover.LinkedObjectUids1.Reset(); Level->ImportedLevel.MovingGroups.Add(DelayedMover);
    auto AddEvent=[Level](int64 Uid,ERedFactionLevelEventKind Kind,TArray<int64> Targets)->FRedFactionLevelEvent&
    {
        auto& E=Level->ImportedLevel.Events.AddDefaulted_GetRef(); E.EventUid=Uid; E.Kind=Kind; E.TargetUids=MoveTemp(Targets);
        Level->ImportedLightingEventIndexByUid.Add(Uid,Level->ImportedLevel.Events.Num()-1); return E;
    };
    AddEvent(801,ERedFactionLevelEventKind::Delay,{401,804}).DelaySeconds=0.25f;
    AddEvent(803,ERedFactionLevelEventKind::ReverseMover,{201}).RawState=0;
    auto& Message=AddEvent(804,ERedFactionLevelEventKind::Message,{}); Message.ResolvedMessageText=TEXT("Startup delay"); Message.RawFloatParameter0=-1;
    auto AddTrigger=[Level](int64 Uid,TArray<int32> Links,bool Disabled=false)->FRedFactionLevelTrigger&
    {
        auto& T=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); T.TriggerUid=Uid; T.LinkedIds=MoveTemp(Links);
        T.bActivateOnLevelStart=true; T.bDisabled=Disabled; T.ResetsCount=-1; return T;
    };
    auto& First=AddTrigger(901,{902,801,101,101,701}); First.ResetsCount=0; First.bUseKeyRequired=true;
    First.KeyName=TEXT("absent_key"); First.InsideTimeSeconds=999; First.ButtonActiveTimeSeconds=3.25f;
    AddTrigger(902,{201,803},true); AddTrigger(903,{101},true);
    auto& Auto=AddTrigger(904,{101}); Auto.bActivateOnLevelStart=false; Auto.bAutoTrigger=true;
    AddTrigger(905,{999}); AddTrigger(18344,{});
    auto& Ambient=Level->ImportedLevel.AmbientSounds.AddDefaulted_GetRef(); Ambient.SoundUid=701;
    Level->AppliedImportedLevelDescriptor=Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay=true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    Level->SetRuntimeAmbientSoundEnabledByUid(701,false);
    if (!TestTrue(TEXT("Mover preparation defers child binding"),Level->RebuildMovingGeometry(Error,true))) { AddError(Error); return false; }
    auto* Host=Level->MovingGeometryActor.Get(); Host->BindLevelGeneration(1);
    TestFalse(TEXT("No child composition before startup"),Host->AreChildrenBound());
    Host->AdvanceMotion(1); TestEqual(TEXT("No pre-startup clock advance"),Host->GetMotionTimeSeconds(),0.0);
    TestFalse(TEXT("Startup waits for entity initialization"),Level->FinalizeImportedStartup());
    TestFalse(TEXT("No early motion activation"),Host->FindMover(101)->IsActive());
    auto Consumer=Host->OnEffect; int32 DeparturesBeforeBinding=0;
    Host->OnEffect.BindLambda([&,Consumer](int64 Gen,int64 Uid,const FRedFactionMoverEffect& Effect)
    {
        if (Effect.Kind==ERedFactionMoverEffect::DepartAudio && !Host->AreChildrenBound()) ++DeparturesBeforeBinding;
        if (Consumer.IsBound()) Consumer.Execute(Gen,Uid,Effect);
    });
    TestTrue(TEXT("Entity completion runs finalization"),Level->CompleteImportedEntityInitialization(1));
    TestTrue(TEXT("Child binding follows startup"),Host->AreChildrenBound());
    TestEqual(TEXT("Both direct movers activate before child binding"),DeparturesBeforeBinding,2);
    TestTrue(TEXT("Startup bypasses ordinary limit/use/key/inside eligibility"),Host->FindMover(101)->IsActive());
    TestEqual(TEXT("Startup retains source trigger identity"),Host->FindMover(101)->TriggerUid,int64(901));
    TestEqual(TEXT("Duplicate mover links do not double-commit trigger"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    TestEqual(TEXT("Startup stamps authored cooldown"),Level->RuntimeTriggerStatePayload.States[0].CooldownRemainingSeconds,3.25f);
    TestEqual(TEXT("Earlier startup enables later startup in source order"),Level->RuntimeTriggerStatePayload.States[1].ActivationCount,1);
    TestEqual(TEXT("Still-disabled startup is skipped"),Level->RuntimeTriggerStatePayload.States[2].ActivationCount,0);
    TestEqual(TEXT("Auto-use does not run at startup"),Level->RuntimeTriggerStatePayload.States[3].ActivationCount,0);
    TestEqual(TEXT("Unknown-link startup still commits"),Level->RuntimeTriggerStatePayload.States[4].ActivationCount,1);
    TestEqual(TEXT("Empty-link startup still commits"),Level->RuntimeTriggerStatePayload.States[5].ActivationCount,1);
    TestTrue(TEXT("L20S2 correction runs after startup"),Level->RuntimeTriggerStatePayload.States[5].bForwardDisabled);
    bool Enabled=false; Level->GetRuntimeAmbientSoundEnabledByUid(701,Enabled); TestTrue(TEXT("Startup enables ambient fallback"),Enabled);
    TestEqual(TEXT("Post-startup binding sees reversed rotor and flips its authored angle"),Host->FindMover(201)->GetSource().Keys[0].RawRotationDegrees,-90.0f);
    TestFalse(TEXT("Delayed target stays inactive during binding"),Host->FindMover(401)->IsActive());
    Level->UpdatePendingImportedLightingEvents(0.26f);
    TestTrue(TEXT("Startup delay later activates its target"),Host->FindMover(401)->IsActive());
    TestEqual(TEXT("Deferred action retains startup origin"),Host->FindMover(401)->TriggerUid,int64(901));
    FString Text,Persona,Audio; TestTrue(TEXT("Delayed startup message appears"),Level->GetActiveImportedMissionMessage(Text,Persona,Audio));
    TestEqual(TEXT("Correct delayed startup message"),Text,FString(TEXT("Startup delay")));
    const FVector Before=Host->FindSolid(301)->GetComponentLocation(); Host->AdvanceMotion(0.1f);
    TestFalse(TEXT("Finalized startup moves real solid"),Host->FindSolid(301)->GetComponentLocation().Equals(Before));
    TestTrue(TEXT("Repeated entity completion is idempotent"),Level->CompleteImportedEntityInitialization(1));
    TestEqual(TEXT("Startup is not replayed"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    TestEqual(TEXT("Binding correction is not repeated"),Host->FindMover(201)->GetSource().Keys[0].RawRotationDegrees,-90.0f);
    TestFalse(TEXT("Stale completion rejected"),Level->CompleteImportedEntityInitialization(2));
    Host->OnEffect=Consumer;
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionInvertTest,
    "UnrealRed.Mission.Invert", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionInvertTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) { AddError(Error); return false; }
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>(); Level->ImportedLevel = MakeWorldGeometry();
    auto AddEvent = [Level](int64 Uid, ERedFactionLevelEventKind Kind, TArray<int64> Targets)->FRedFactionLevelEvent&
    {
        auto& E = Level->ImportedLevel.Events.AddDefaulted_GetRef(); E.EventUid=Uid; E.Kind=Kind; E.TargetUids=MoveTemp(Targets);
        Level->ImportedLightingEventIndexByUid.Add(Uid,Level->ImportedLevel.Events.Num()-1); return E;
    };
    AddEvent(801, ERedFactionLevelEventKind::Invert, {101,901,701,601,999});
    auto& Off = AddEvent(802, ERedFactionLevelEventKind::Switch, {801}); Off.RawState=0; Off.RawBooleanParameter0=1;
    AddEvent(803, ERedFactionLevelEventKind::Invert, {804});
    AddEvent(804, ERedFactionLevelEventKind::Invert, {101,901,701,805,805}).DelaySeconds=0.2f;
    auto& Count = AddEvent(805, ERedFactionLevelEventKind::Switch, {701}); Count.RawState=2; Count.RawBooleanParameter0=1;
    AddEvent(806, ERedFactionLevelEventKind::Invert, {807});
    AddEvent(807, ERedFactionLevelEventKind::Delay, {101,901,701}).DelaySeconds=0.1f;
    AddEvent(808, ERedFactionLevelEventKind::Invert, {});
    AddEvent(809, ERedFactionLevelEventKind::Invert, {809});
    auto& Terminating=AddEvent(810, ERedFactionLevelEventKind::Switch, {811}); Terminating.RawState=1; Terminating.RawBooleanParameter0=1;
    AddEvent(811, ERedFactionLevelEventKind::Invert, {810});
    auto& Trigger=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Trigger.TriggerUid=901; Trigger.ResetsCount=-1;
    auto& Startup=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Startup.TriggerUid=902; Startup.ResetsCount=-1;
    Startup.bActivateOnLevelStart=true; Startup.LinkedIds={801};
    auto& Ambient=Level->ImportedLevel.AmbientSounds.AddDefaulted_GetRef(); Ambient.SoundUid=701;
    auto& Light=Level->ImportedLevel.Lights.AddDefaulted_GetRef(); Light.LightUid=601;
    Level->ImportedLevel.Lights.AddDefaulted_GetRef().LightUid=809;
    Level->AppliedImportedLevelDescriptor=Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay=true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    if (!TestTrue(TEXT("Mover host initializes"),Level->RebuildMovingGeometry(Error,true))) { AddError(Error); return false; }
    auto* Host=Level->MovingGeometryActor.Get(); Host->BindLevelGeneration(1);
    TestTrue(TEXT("Startup admits Invert"),Level->CompleteImportedEntityInitialization(1));
    TestEqual(TEXT("Startup Invert commits once"),Level->RuntimeTriggerStatePayload.States[1].ActivationCount,1);
    TestTrue(TEXT("Startup Invert disables spatial trigger"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    bool Enabled=true; Level->GetRuntimeAmbientSoundEnabledByUid(701,Enabled); TestFalse(TEXT("Startup disables ambient"),Enabled);
    bool LightEnabled=false; TestTrue(TEXT("Direct-light UID still resolves"),Level->GetRuntimeLightEnabledByUid(601,LightEnabled));
    TestTrue(TEXT("Invert does not act as a direct-light switch"),LightEnabled);
    TestTrue(TEXT("Empty Invert is handled"),Level->ActivateImportedMissionEvent(808));
    TestFalse(TEXT("Event lookup takes precedence over a colliding auxiliary light and rejects its cycle"),Level->ValidateImportedMissionEventGraph(*Level->ImportedLightingEventIndexByUid.Find(809),Error));
    TestTrue(TEXT("A structural back edge ending at reverse Switch is not an execution cycle"),Level->ActivateImportedMissionEvent(810));
    TestEqual(TEXT("Terminating reverse Switch does not repeat its forward handler"),Level->RuntimeMissionStatePayload.SwitchStates[*Level->RuntimeSwitchStateIndexByEventUid.Find(810)].ActivationCount,1);
    Level->ActiveMissionTriggerUid=902;
    TestTrue(TEXT("Reverse input enables targets"),Level->ActivateImportedMissionEvent(802));
    TestTrue(TEXT("Reverse Invert starts mover"),Host->FindMover(101)->IsActive());
    TestEqual(TEXT("Reverse Invert retains represented input trigger context"),Host->FindMover(101)->TriggerUid,int64(902));
    TestFalse(TEXT("Reverse Invert enables trigger without activating it"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    TestEqual(TEXT("Enable does not increment activation count"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,0);
    Host->AdvanceMotion(0.2f); const FVector Moving=Host->FindSolid(301)->GetComponentLocation();
    TestTrue(TEXT("Forward input stops direct mover"),Level->ActivateImportedMissionEvent(801));
    TestFalse(TEXT("Direct reverse router has no mover suppression"),Host->FindMover(101)->IsActive());
    Host->AdvanceMotion(0.2f); TestTrue(TEXT("Stopped solid remains at its pose"),Host->FindSolid(301)->GetComponentLocation().Equals(Moving));
    TestTrue(TEXT("Forward Invert disables trigger"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    Level->GetRuntimeAmbientSoundEnabledByUid(701,Enabled); TestFalse(TEXT("Forward Invert disables ambient"),Enabled);
    TestTrue(TEXT("Double Invert schedules reverse input"),Level->ActivateImportedMissionEvent(803));
    TestFalse(TEXT("Authored nested delay is honored"),Host->FindMover(101)->IsActive());
    Level->UpdatePendingImportedLightingEvents(0.21f);
    TestTrue(TEXT("Delayed reverse Invert starts mover"),Host->FindMover(101)->IsActive());
    TestEqual(TEXT("Forward Invert clears nested context before delay"),Host->FindMover(101)->TriggerUid,int64(-1));
    TestEqual(TEXT("Ordered duplicate target activations are retained"),Level->RuntimeMissionStatePayload.SwitchStates[*Level->RuntimeSwitchStateIndexByEventUid.Find(805)].ActivationCount,2);
    TestEqual(TEXT("Dispatch restores caller context"),Level->ActiveMissionTriggerUid,int64(902));
    TestTrue(TEXT("Invert can disable through delayed generic propagation"),Level->ActivateImportedMissionEvent(806));
    Level->UpdatePendingImportedLightingEvents(0.11f);
    TestTrue(TEXT("Generic reverse suppresses indirect mover stop"),Host->FindMover(101)->IsActive());
    TestTrue(TEXT("Generic reverse still disables trigger"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    Level->GetRuntimeAmbientSoundEnabledByUid(701,Enabled); TestFalse(TEXT("Generic reverse still disables ambient"),Enabled);
    Level->AppliedImportedLevelDescriptor.Generation=2;
    TestFalse(TEXT("Stale mover rejects Invert graph"),Level->ValidateImportedMissionEventGraph(0,Error));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionProtectionTest,
    "UnrealRed.Mission.Protection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionProtectionTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"),Fixture.Initialize(Error))) return false;
    auto* Level=Fixture.World->SpawnActor<ARedFactionImportedLevelActor>(); Level->ImportedLevel=MakeWorldGeometry();
    auto AddEvent=[Level](int64 Uid,ERedFactionLevelEventKind Kind,TArray<int64> Targets)->FRedFactionLevelEvent&
    {
        auto& E=Level->ImportedLevel.Events.AddDefaulted_GetRef(); E.EventUid=Uid; E.Kind=Kind; E.TargetUids=MoveTemp(Targets); return E;
    };
    auto& Main=AddEvent(900,ERedFactionLevelEventKind::MakeInvulnerable,{5001,501,101,901,701,802,999}); Main.RawFloatParameter0=0.00149f;
    auto& Counter=AddEvent(802,ERedFactionLevelEventKind::Switch,{701}); Counter.RawState=1; Counter.RawBooleanParameter0=1;
    AddEvent(903,ERedFactionLevelEventKind::MakeInvulnerable,{5001});
    AddEvent(904,ERedFactionLevelEventKind::Invert,{900});
    auto& PlayerEvent=AddEvent(905,ERedFactionLevelEventKind::MakeInvulnerable,{}); PlayerEvent.ScriptName=TEXT("pLaYeR"); PlayerEvent.RawFloatParameter0=3;
    auto& T=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); T.TriggerUid=901; T.ResetsCount=-1; T.bDisabled=true;
    auto& Startup=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Startup.TriggerUid=902; Startup.ResetsCount=-1; Startup.bActivateOnLevelStart=true; Startup.LinkedIds={900};
    auto& A=Level->ImportedLevel.AmbientSounds.AddDefaulted_GetRef(); A.SoundUid=701;
    auto& C=Level->ImportedLevel.Clutters.AddDefaulted_GetRef(); C.ClutterUid=501; C.ClassName=TEXT("counter"); C.Position=FVector(1000,0,0);
    Level->AppliedImportedLevelDescriptor=Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay=true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    auto SpawnCharacter=[&](int64 Uid)
    {
        auto* Character=Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        auto& E=Level->ImportedLevel.Entities.AddDefaulted_GetRef(); E.EntityUid=Uid;
        Character->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Original); Character->ConfigureOriginalAIFromSourceEntity(E);
        Character->bLifeInitialized=true; Character->MaximumLife=100; Character->CurrentLife=100; Character->CurrentArmor=0;
        TestTrue(TEXT("Authored character registered"),Level->RegisterRuntimeCharacterForImportedEntity(Uid,Character,1)); return Character;
    };
    auto* Character=SpawnCharacter(5001); auto* Player=SpawnCharacter(5002);
    auto* Controller=Fixture.World->SpawnActor<APlayerController>();
    auto* LocalPlayer=NewObject<ULocalPlayer>(GEngine); Fixture.Instance->AddLocalPlayer(LocalPlayer,FPlatformUserId::CreateFromInternalId(0));
    Controller->SetPlayer(LocalPlayer); Controller->Possess(Player);
    if (!TestTrue(TEXT("Fixture owns the actual local-player query"),UGameplayStatics::GetPlayerCharacter(Level,0)==Player)) return false;
    Level->RebuildSpawnedClutterActors();
    if (!TestEqual(TEXT("Retail clutter spawned"),Level->SpawnedClutterActors.Num(),1)) return false;
    auto* Clutter=Level->SpawnedClutterActors[0].Get();
    if (!TestTrue(TEXT("Mover host builds"),Level->RebuildMovingGeometry(Error))) return false;
    Level->MovingGeometryActor->BindLevelGeneration(1);
    auto Event=[Level](int64 Uid)->FRedFactionLevelEvent& { return Level->ImportedLevel.Events[*Level->ImportedLightingEventIndexByUid.Find(Uid)]; };
    TestTrue(TEXT("Startup dispatches protection after character readiness"),Level->CompleteImportedEntityInitialization(1));
    TestTrue(TEXT("Character common flag set"),Character->IsMissionDamageProtected());
    TestTrue(TEXT("Clutter common flag set"),Clutter->IsMissionDamageProtected());
    TestTrue(TEXT("Mover common flag retained"),Level->MissionCommonProtectionOverrides.FindRef(101));
    TestFalse(TEXT("Unknown UID does not acquire a common flag"),Level->MissionCommonProtectionOverrides.Contains(999));
    TestTrue(TEXT("Generic forward still activates mover"),Level->MovingGeometryActor->FindMover(101)->IsActive());
    TestFalse(TEXT("Generic forward enables trigger"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    const float ClutterLife=Clutter->CurrentClutterLife;
    TestTrue(TEXT("Protected character hit is handled"),Character->ApplyDecodedWeaponDamage(10,TEXT("energy"),nullptr,Error));
    TestEqual(TEXT("Protected character loses no life"),Character->CurrentLife,100.0f);
    TestTrue(TEXT("Protected clutter hit is handled"),Clutter->ApplyDecodedWeaponDamage(10,TEXT("energy"),nullptr,FVector::ZeroVector,Error));
    TestEqual(TEXT("Protected clutter loses no life"),Clutter->CurrentClutterLife,ClutterLife);
    TestTrue(TEXT("Forced damage bypasses the common flag"),Character->ApplyDecodedWeaponDamage(10,TEXT("energy"),nullptr,FRedFactionDecodedDamageContext::ContinuousDamageEvent(),Error));
    TestEqual(TEXT("Forced damage reaches life"),Character->CurrentLife,90.0f);
    TestTrue(TEXT("Forced hit does not clear protection"),Character->IsMissionDamageProtected());
    Level->UpdateImportedMissionProtection(0.0005f); TestTrue(TEXT("Duration uses rounded integer milliseconds"),Character->IsMissionDamageProtected());
    Level->bImportedWorldPaused=true; Level->UpdateImportedMissionProtection(10); TestTrue(TEXT("Paused clock cannot expire protection"),Character->IsMissionDamageProtected());
    Level->bImportedWorldPaused=false; Level->UpdateImportedMissionProtection(0.0006f);
    TestFalse(TEXT("Deadline clears character flag"),Character->IsMissionDamageProtected());
    TestFalse(TEXT("Deadline clears clutter flag"),Clutter->IsMissionDamageProtected());
    TestEqual(TEXT("Expiry does not forward Switch again"),Level->RuntimeMissionStatePayload.SwitchStates[0].ActivationCount,1);
    TestTrue(TEXT("Untimed event can set protection"),Level->ActivateImportedMissionEvent(903));
    Level->UpdateImportedMissionProtection(0);
    TestFalse(TEXT("Expired timer keeps clearing another event's later protection"),Character->IsMissionDamageProtected());
    Level->ResetImportedMissionProtection(); Event(900).RawFloatParameter0=1;
    TestTrue(TEXT("Generic timer arms"),Level->ActivateImportedMissionEvent(900)); Level->UpdateImportedMissionProtection(0.6f);
    TestTrue(TEXT("Generic timer rearms"),Level->ActivateImportedMissionEvent(900)); Level->UpdateImportedMissionProtection(0.9f);
    TestTrue(TEXT("Generic rearm extends protection"),Character->IsMissionDamageProtected());
    TestTrue(TEXT("Invert invokes protection reverse handler"),Level->ActivateImportedMissionEvent(904));
    TestFalse(TEXT("Reverse clears immediately"),Character->IsMissionDamageProtected());
    TestTrue(TEXT("Reverse retains the armed deadline"),Level->MissionProtectionDeadlines.Contains(900));
    TestTrue(TEXT("Another untimed event sets flag after reverse"),Level->ActivateImportedMissionEvent(903));
    Level->UpdateImportedMissionProtection(0.11f); TestFalse(TEXT("Original deadline still clears the flag"),Character->IsMissionDamageProtected());
    Level->ResetImportedMissionProtection();
    TestTrue(TEXT("Case-insensitive player name resolves local character"),Level->ActivateImportedMissionEvent(905));
    TestTrue(TEXT("Named player protected"),Player->IsMissionDamageProtected());
    const int64 Deadline=Level->MissionProtectionDeadlines.FindRef(905); Level->UpdateImportedMissionProtection(1);
    TestTrue(TEXT("Repeated named-player activation accepted"),Level->ActivateImportedMissionEvent(905));
    TestEqual(TEXT("Already-protected named player does not rearm"),Level->MissionProtectionDeadlines.FindRef(905),Deadline);
    Level->UpdateImportedMissionProtection(2); TestFalse(TEXT("Named player expires on original deadline"),Player->IsMissionDamageProtected());
    Level->ResetImportedMissionProtection(); Event(905).TargetUids={5002};
    TestTrue(TEXT("Named player can also be a linked common target"),Level->ActivateImportedMissionEvent(905));
    TestFalse(TEXT("Target-list protection precedes player timer condition"),Level->MissionProtectionDeadlines.Contains(905));
    Level->ResetImportedMissionProtection(); Event(905).TargetUids.Reset(); Event(905).DelaySeconds=0.5f; Event(905).RawFloatParameter0=1;
    TestTrue(TEXT("Authored delay schedules protection"),Level->ActivateImportedMissionEvent(905));
    TestFalse(TEXT("Protection does not start during authored delay"),Player->IsMissionDamageProtected());
    Level->AdvanceImportedMissionProtectionClock(0.5f); Level->UpdatePendingImportedLightingEvents(0.5f); Level->UpdateImportedMissionProtection(0);
    TestEqual(TEXT("Deferred handler arms from current frame clock"),Level->MissionProtectionDeadlines.FindRef(905),int64(1500));
    TestTrue(TEXT("Deferred handler protects player"),Player->IsMissionDamageProtected());
    Level->ResetImportedMissionProtection(); Level->AdvanceImportedMissionProtectionClock(0); Level->MissionProtectionClockMilliseconds=1072799999;
    Event(900).RawFloatParameter0=0.002f; TestTrue(TEXT("Wrapped timer arms"),Level->ActivateImportedMissionEvent(900));
    Level->UpdateImportedMissionProtection(0.001f); TestTrue(TEXT("Wrap does not expire early"),Character->IsMissionDamageProtected());
    Level->UpdateImportedMissionProtection(0.001f); TestFalse(TEXT("Wrapped deadline expires"),Character->IsMissionDamageProtected());
    Level->ResetImportedMissionProtection(); Event(900).RawFloatParameter0=0; TestTrue(TEXT("Untimed common state applies"),Level->ActivateImportedMissionEvent(900));
    Level->RebuildSpawnedClutterActors(); Clutter=Level->SpawnedClutterActors[0].Get();
    TestTrue(TEXT("Clutter presentation rebuild preserves protection"),Clutter->IsMissionDamageProtected());
    Level->ActivateImportedMissionEvent(904); Level->RebuildSpawnedClutterActors(); Clutter=Level->SpawnedClutterActors[0].Get();
    TestFalse(TEXT("Presentation rebuild also preserves explicit flag clear"),Clutter->IsMissionDamageProtected());
    Level->ActivateImportedMissionEvent(903); Character->Destroy();
    auto* Replacement=Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    FRedFactionLevelEntity ReplacementSource; ReplacementSource.EntityUid=5001;
    Replacement->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Original); Replacement->ConfigureOriginalAIFromSourceEntity(ReplacementSource);
    TestTrue(TEXT("Replacement registers after the old character retires"),Level->RegisterRuntimeCharacterForImportedEntity(5001,Replacement,1));
    TestFalse(TEXT("Retired object's protection does not leak into its replacement"),Replacement->IsMissionDamageProtected());
    Character=Replacement; Level->ActivateImportedMissionEvent(903); Level->AppliedImportedLevelDescriptor.Generation=2; Level->UpdateImportedMissionProtection(0);
    TestFalse(TEXT("Generation change releases old character protection"),Character->IsMissionDamageProtected());
    TestTrue(TEXT("Generation change removes old timers"),Level->MissionProtectionDeadlines.IsEmpty());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMissionUnHideTest,
    "UnrealRed.Mission.UnHide.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMissionUnHideTest::RunTest(const FString& Parameters)
{
    FString Error; FMovingGeometryWorld Fixture;
    if (!TestTrue(TEXT("World initialized"), Fixture.Initialize(Error))) return false;
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    Level->ImportedLevel = MakeWorldGeometry();
    auto AddEvent = [Level](int64 Uid, ERedFactionLevelEventKind Kind, TArray<int64> Targets)->FRedFactionLevelEvent&
    {
        auto& E = Level->ImportedLevel.Events.AddDefaulted_GetRef(); E.EventUid = Uid; E.Kind = Kind; E.TargetUids = MoveTemp(Targets); return E;
    };
    AddEvent(900, ERedFactionLevelEventKind::UnHide, {5001,501,301,101,901,802,702,999});
    AddEvent(903, ERedFactionLevelEventKind::Invert, {900});
    auto& Counter = AddEvent(802, ERedFactionLevelEventKind::Switch, {701}); Counter.RawState = 1; Counter.RawBooleanParameter0 = 1;
    auto& Delayed = AddEvent(905, ERedFactionLevelEventKind::UnHide, {5001}); Delayed.DelaySeconds = 0.25f;
    auto& T = Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); T.TriggerUid = 901; T.ResetsCount = -1; T.bDisabled = true;
    auto& Startup = Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Startup.TriggerUid = 902; Startup.ResetsCount = -1;
    Startup.bActivateOnLevelStart = true; Startup.LinkedIds = {900};
    auto& Ambient = Level->ImportedLevel.AmbientSounds.AddDefaulted_GetRef(); Ambient.SoundUid = 701;
    auto& C = Level->ImportedLevel.Clutters.AddDefaulted_GetRef(); C.ClutterUid = 501; C.ClassName = TEXT("counter"); C.Position = FVector(1000,0,0);
    auto& Item = Level->ImportedLevel.Items.AddDefaulted_GetRef(); Item.ItemUid = 702;
    auto& Source = Level->ImportedLevel.Entities.AddDefaulted_GetRef(); Source.EntityUid = 5001; Source.bInitialInactive = true;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay = true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    auto* Pickup = Fixture.World->SpawnActor<ARedFactionWeaponPickupActor>();
    Pickup->SetOwner(Level); Pickup->ConfigureImportedPickup(0,702);
    Pickup->SetMoverPickupEnabled(false);
    Level->SpawnedWeaponPickups.Add(Pickup);
    Level->InitializeRuntimePickupStates();
    auto* Character = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    Character->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Original); Character->ConfigureOriginalAIFromSourceEntity(Source);
    Character->bLifeInitialized = true; Character->MaximumLife = Character->CurrentLife = 100; Character->CurrentArmor = 0;
    Character->SetActorLocation(FVector(0,0,100 + Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
    TestTrue(TEXT("Authored source registers"), Level->RegisterRuntimeCharacterForImportedEntity(5001, Character, 1));
    TestTrue(TEXT("Authored inactive flag reaches the live actor"), Character->IsMissionInactive() && Character->IsHidden());
    TestTrue(TEXT("Inactive actor retains its common identity"), Level->ResolveRuntimeCharacterForImportedEntity(5001) == Character);
    TestFalse(TEXT("Inactive is not common retirement"), Level->ImportedEntityCommonObjects[5001].bRetired);
    auto* Player = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(); Player->SetActorLocation(FVector(0,0,1000));
    auto* Controller = Fixture.World->SpawnActor<APlayerController>();
    auto* LocalPlayer = NewObject<ULocalPlayer>(GEngine); Fixture.Instance->AddLocalPlayer(LocalPlayer, FPlatformUserId::CreateFromInternalId(0));
    Controller->SetPlayer(LocalPlayer); Controller->Possess(Player);
    if (!TestTrue(TEXT("Actual local player query resolves"), UGameplayStatics::GetPlayerCharacter(Level,0) == Player)) return false;
    Level->RebuildSpawnedClutterActors();
    if (!TestEqual(TEXT("Retail clutter spawned"), Level->SpawnedClutterActors.Num(), 1)) return false;
    auto* Clutter = Level->SpawnedClutterActors[0].Get();
    if (!TestTrue(TEXT("Moving geometry builds"), Level->RebuildMovingGeometry(Error))) return false;
    Level->MovingGeometryActor->BindLevelGeneration(1);
    auto* Solid = Level->MovingGeometryActor->FindSolid(301);
    if (!TestNotNull(TEXT("Source solid exists"), Solid)) return false;
    Level->AdvanceImportedMissionProtectionClock(0);
    if (!TestTrue(TEXT("Startup queues UnHide after authored entity initialization"), Level->CompleteImportedEntityInitialization(1))) return false;
    TestTrue(TEXT("Startup activation only queues local show"), Character->IsMissionInactive());
    TestTrue(TEXT("Generic activation starts linked mover immediately"), Level->MovingGeometryActor->FindMover(101)->IsActive());
    TestFalse(TEXT("Generic activation enables linked trigger"), Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    TestEqual(TEXT("Generic activation forwards Switch once"), Level->RuntimeMissionStatePayload.SwitchStates[0].ActivationCount, 1);
    Level->UpdateImportedUnHide();
    TestTrue(TEXT("Ordinary entity stays inactive in clear geometry"), Character->IsMissionInactive());
    TestTrue(TEXT("Show remains pending"), Level->UnHideRuntimeByUid[900]->IsShowPending());
    TestFalse(TEXT("Unknown UID does not acquire inactive state"), Level->MissionCommonInactiveOverrides.Contains(999));
    TestTrue(TEXT("Invert queues hide"), Level->ActivateImportedMissionEvent(903));
    TestTrue(TEXT("Reverse setter does not hide clutter immediately"), !Clutter->IsMissionInactive());
    Level->AdvanceImportedMissionProtectionClock(0.5f); Level->UpdateImportedUnHide();
    TestTrue(TEXT("Blocked show postpones pending hide"), Level->UnHideRuntimeByUid[900]->IsHidePending() && !Clutter->IsMissionInactive());
    // No UE trace or collision rebuild is needed: the source geometry query
    // reads the solid's current composed transform and retained surface flags.
    Solid->SetWorldLocation(FVector(0,0,500));
    Level->AdvanceImportedMissionProtectionClock(0.5f); Level->UpdateImportedUnHide();
    TestFalse(TEXT("Current moving solid obstruction releases entity"), Character->IsMissionInactive());
    TestFalse(TEXT("Fully admitted pass clears pending show"), Level->UnHideRuntimeByUid[900]->IsShowPending());
    TestTrue(TEXT("Show still reserves its shared poll slot"), Level->UnHideRuntimeByUid[900]->IsHidePending());
    TestEqual(TEXT("Polling never forwards Switch again"), Level->RuntimeMissionStatePayload.SwitchStates[0].ActivationCount, 1);
    Level->AdvanceImportedMissionProtectionClock(0.5f); Level->UpdateImportedUnHide();
    TestTrue(TEXT("Next shared slot hides entity and clutter"), Character->IsMissionInactive() && Clutter->IsMissionInactive());
    TestTrue(TEXT("Common hide deactivates item presentation"), Pickup->IsMissionInactive() && Pickup->IsHidden());
    TestTrue(TEXT("Linked type9 geometry becomes hidden"), Solid->bHiddenInGame);
    TestEqual(TEXT("Hidden solid loses UE movement collision"), Solid->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
    FVector Eye; FRotator View; Player->GetActorEyesViewPoint(Eye,View);
    TestTrue(TEXT("RF segment query still traverses an inactive type9 solid"), Level->IsImportedVisibilitySegmentObstructed(Eye,FVector(0,0,100)));
    TestTrue(TEXT("Common entity is still resolvable after reverse hide"), Level->ResolveRuntimeCharacterForImportedEntity(5001) == Character);
    TestFalse(TEXT("Inactive clutter cannot be selected for weapon traces"), Clutter->IsDecodedClutterDamageCandidate());
    Level->MovingGeometryActor->StopMover(101,1);
    {
        TGuardValue<int64> Context(Level->ActiveMissionTriggerUid,5001);
        TestTrue(TEXT("Inactive activator produces a handled mover no-op"), Level->DispatchImportedMoverTarget(101,true));
        TestFalse(TEXT("Inactive activator cannot start a mover"), Level->MovingGeometryActor->FindMover(101)->IsActive());
    }
    {
        TGuardValue<int64> Context(Level->ActiveMissionTriggerUid,-1);
        TestTrue(TEXT("Missing activator is admitted by source predicate"), Level->DispatchImportedMoverTarget(101,true));
        TestTrue(TEXT("Mover's own inactive bit is not an activation veto"), Level->MovingGeometryActor->FindMover(101)->IsActive());
    }
    Level->RebuildSpawnedClutterActors(); Clutter = Level->SpawnedClutterActors[0].Get();
    TestTrue(TEXT("Clutter rebuild reapplies retained inactive state"), Clutter->IsMissionInactive() && Clutter->IsHidden());
    TestTrue(TEXT("Show can queue while paused"), Level->ActivateImportedMissionEvent(900));
    const int32 ForwardCount = Level->RuntimeMissionStatePayload.SwitchStates[0].ActivationCount;
    Level->bImportedWorldPaused = true; Level->AdvanceImportedMissionProtectionClock(10); Level->UpdateImportedUnHide();
    TestTrue(TEXT("Paused owner does not consume pending reveal"), Character->IsMissionInactive());
    Level->bImportedWorldPaused = false; Level->AdvanceImportedMissionProtectionClock(0.5f); Level->UpdateImportedUnHide();
    TestFalse(TEXT("Resumed poll reactivates existing character"), Character->IsMissionInactive());
    TestFalse(TEXT("Resumed poll reactivates rebuilt clutter"), Clutter->IsMissionInactive());
    TestFalse(TEXT("Resumed poll reactivates the existing item"), Pickup->IsMissionInactive() || Pickup->IsHidden());
    TestFalse(TEXT("Item reactivation does not overwrite its separate mover receipt gate"), Pickup->IsMoverPickupEnabled());
    Pickup->DeactivatePickup(true);
    TestTrue(TEXT("Collection updates shared common inactivity"), Level->IsImportedCommonInactive(702));
    TestTrue(TEXT("Collection replaces an older mission-show override"), Level->MissionCommonInactiveOverrides.FindRef(702));
    Pickup->ReactivatePickup();
    TestFalse(TEXT("Native respawn clears common inactivity"), Level->IsImportedCommonInactive(702));
    TestFalse(TEXT("Native respawn replaces an older mission-hide override"), Level->MissionCommonInactiveOverrides.FindRef(702));

    TestFalse(TEXT("Resumed poll restores solid presentation"), Solid->bHiddenInGame);
    TestTrue(TEXT("Resumed poll restores solid collision"), Solid->GetCollisionEnabled() != ECollisionEnabled::NoCollision);
    TestEqual(TEXT("Resume does not duplicate generic forwarding"), Level->RuntimeMissionStatePayload.SwitchStates[0].ActivationCount, ForwardCount);
    Level->RebuildSpawnedClutterActors(); Clutter = Level->SpawnedClutterActors[0].Get();
    TestFalse(TEXT("Explicit show survives another clutter rebuild"), Clutter->IsMissionInactive());
    Solid->SetWorldLocation(FVector::ZeroVector);
    Level->SetImportedCommonInactive(5001,true);
    TestTrue(TEXT("Runtime friendliness changes apply"), Character->ApplyOriginalAISetFriendliness(2));
    TestTrue(TEXT("Delayed reveal queues through base authored delay"), Level->ActivateImportedMissionEvent(905));
    TestTrue(TEXT("Base delay has not dispatched local pending show"), !Level->UnHideRuntimeByUid.Contains(905));
    Level->AdvanceImportedMissionProtectionClock(0.25f); Level->UpdatePendingImportedLightingEvents(0.25f); Level->UpdateImportedUnHide();
    TestFalse(TEXT("Current friendliness2 bypasses clear geometry after delay"), Character->IsMissionInactive());
    Level->SetImportedCommonInactive(5001,true);
    TestTrue(TEXT("Streaming suspension retains common identity"), Level->UnregisterRuntimeCharacterForImportedEntity(5001,Character,false));
    Level->QueueImportedUnHide(Level->ImportedLevel.Events[0],true);
    Level->AdvanceImportedMissionProtectionClock(0.5f); Level->UpdateImportedUnHide();
    TestFalse(TEXT("Suspended common receives the logical show assignment"), Level->IsImportedCommonInactive(5001));
    TestTrue(TEXT("Suspended presentation is not resumed behind its lifecycle owner"), Character->IsMissionInactive());
    TestTrue(TEXT("Same character can bind after suspension"), Level->RegisterRuntimeCharacterForImportedEntity(5001,Character,1));
    TestFalse(TEXT("Rebinding applies retained explicit show instead of authored inactive default"), Character->IsMissionInactive());
    Level->SetImportedCommonInactive(5001,true);
    TestTrue(TEXT("Explicit common retirement removes its overlays"), Level->UnregisterRuntimeCharacterForImportedEntity(5001,Character,true));
    Character->Destroy();
    auto* Replacement = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    Replacement->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Original);
    Replacement->ConfigureOriginalAIFromSourceEntity(Level->ImportedLevel.Entities[0]);
    TestTrue(TEXT("Replacement gets a fresh common identity"), Level->RegisterRuntimeCharacterForImportedEntity(5001,Replacement,1));
    TestTrue(TEXT("Replacement starts from authored inactivity"), Replacement->IsMissionInactive());
    TestFalse(TEXT("Retired override does not leak into new identity"), Level->MissionCommonInactiveOverrides.Contains(5001));
    Level->QueueImportedUnHide(Level->ImportedLevel.Events[0],true);
    Level->AppliedImportedLevelDescriptor.Generation = 2; Level->UpdateImportedUnHide();
    TestFalse(TEXT("Generation retirement releases old actor inactivity"), Replacement->IsMissionInactive());
    TestTrue(TEXT("Generation retirement drops old pending requests"), Level->UnHideRuntimeByUid.IsEmpty());
    TestTrue(TEXT("Generation retirement drops common overrides"), Level->MissionCommonInactiveOverrides.IsEmpty());
    return !HasAnyErrors();
}


// A solid's recorded pose has to be the one its mesh reports. When the two
// differed by a rounding, every sight query failed and Original AI was blind.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionMovingSolidSightTest,
    "UnrealRed.Mission.MovingSolidSight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionMovingSolidSightTest::RunTest(const FString& Parameters)
{
    for (const TCHAR* Name : {TEXT("l1s1.rfl"), TEXT("l17s1.rfl")})
    {
        FRedFactionRealLevelFixture Fixture;
        FString Error;
        if (!TestTrue(FString::Printf(TEXT("%s loads"), Name), Fixture.Initialize(Name, Error, false))) { AddError(Error); return false; }
        auto* Host = Fixture.Level->MovingGeometryActor.Get();
        if (!TestTrue(FString::Printf(TEXT("%s has moving solids"), Name), Host && Host->GetSolidCount() > 0)) return false;
        const int64 Generation = Fixture.Level->GetImportedLevelGeneration();
        const auto CanLook = [&]()
        {
            bool bBlocked = false;
            if (Host->QueryNativeAISightSegmentObstructionRF(FVector3f(0, 0, 0), FVector3f(1, 0, 0), Generation, bBlocked, Error)) return true;
            AddError(Error);
            return false;
        };
        TestTrue(FString::Printf(TEXT("%s: sight works past resting solids"), Name), CanLook());
        int32 Started = 0;
        for (const auto& Group : Fixture.Level->ImportedLevel.MovingGroups)
            if (!Group.Keys.IsEmpty() && Host->ActivateMover(Group.Keys[0].Transform.ObjectUid, -1, Generation)) ++Started;
        TestTrue(FString::Printf(TEXT("%s: a mover starts"), Name), Started > 0);
        for (int32 Step = 0; Step < 5; ++Step) Host->AdvanceMotion(0.1f);
        TestTrue(FString::Printf(TEXT("%s: sight works past moving solids"), Name), CanLook());
    }
    return !HasAnyErrors();
}

#endif
