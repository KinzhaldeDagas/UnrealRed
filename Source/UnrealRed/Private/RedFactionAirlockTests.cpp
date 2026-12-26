#include "RedFactionAirlockRuntime.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionMovingGeometryActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionTriggerInsideTime.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Components/CapsuleComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace
{
struct FAirlockWorld
{
    UGameInstance* Instance=nullptr; UWorld* World=nullptr;
    bool Initialize()
    {
        Instance=NewObject<UGameInstance>(GEngine);
        Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        World=Instance->GetWorld(); FString Error;
        return World && Instance->GetSubsystem<URedFactionInstallSubsystem>()->SetRuntimeInstallRootOverride(FPaths::Combine(FPaths::ProjectDir(),TEXT("Red Faction")),Error);
    }
    ~FAirlockWorld()
    {
        if (World) World->EndPlay(EEndPlayReason::Quit);
        if (Instance) Instance->Shutdown();
        if (World && GEngine) { GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true); World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World); }
    }
};
void AddBoxRoom(FRedFactionLevelGeometry& Level,int32 Uid,const FVector& Center,const FVector& Half,bool bOutside=false)
{
    auto& Room=Level.Rooms.AddDefaulted_GetRef(); Room.RoomId=Uid; Room.RoomIndex=Level.Rooms.Num()-1;
    Room.BoundsMin=Center-Half; Room.BoundsMax=Center+Half; Room.Center=Center; Room.bOutsideRoom=bOutside;
    for (int32 Axis=0;Axis<3;++Axis)
        for (int32 Sign:{-1,1})
        {
            auto& Face=Room.SourcePolygons.AddDefaulted_GetRef(); Face.RoomIndex=Room.RoomIndex; Face.RoomId=Uid;
            Face.Normal[Axis]=-Sign;
            const int32 U=(Axis+1)%3,V=(Axis+2)%3;
            for (auto Pair:{FIntPoint(-1,-1),FIntPoint(1,-1),FIntPoint(1,1),FIntPoint(-1,1)})
            {
                FVector P=Center; P[Axis]+=Sign*Half[Axis]; P[U]+=Pair.X*Half[U]; P[V]+=Pair.Y*Half[V]; Face.Positions.Add(P);
            }
            Face.Plane=FVector4(Face.Normal,FVector::DotProduct(Face.Normal,Face.Positions[0]));
        }
}
void Portal(FRedFactionLevelGeometry& Level,int32 A,int32 B)
{
    auto& P=Level.RoomPortals.AddDefaulted_GetRef(); P.RoomA=A; P.RoomB=B;
}
FRedFactionLevelGeometry Geometry()
{
    FRedFactionLevelGeometry L; L.LogicalFileName=TEXT("airlock_fixture.rfl"); L.BoundsMin=FVector(-500); L.BoundsMax=FVector(500);
    AddBoxRoom(L,500,FVector(0,0,0),FVector(100));
    AddBoxRoom(L,501,FVector(300,0,0),FVector(100),true);
    AddBoxRoom(L,502,FVector(150,0,0),FVector(50,100,100));
    Portal(L,0,2); Portal(L,2,1); return L;
}
FRedFactionLevelMovingGroup Mover(int64 Uid)
{
    FRedFactionLevelMovingGroup G; G.RawMovementMode=1; G.RawBehaviorBooleans={0,0,0,0,0,0};
    for (int32 I=0;I<2;++I)
    {
        auto& K=G.Keys.AddDefaulted_GetRef(); K.Transform.ObjectUid=Uid+I; K.Transform.RawPosition=FVector(1.5,0,I);
        K.Transform.RawBasis={1,0,0,0,1,0,0,0,1}; K.RawFloatParameters={0,1,1,0,0}; K.RawIntegerParameters={-1,-1,-1};
    }
    return G;
}
}

// Synthetic mover fixtures carry no native type9 birth receipt, which the
// Original pipeline requires; mover mechanics are shared, so they use Unreal.
// MovingGeometryRetailImport covers the Original birth path on a real level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAirlockRoomTest,"UnrealRed.Mission.Airlock.RoomQuery",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRedFactionAirlockRoomTest::RunTest(const FString& Parameters)
{
    auto L=Geometry();
    TestEqual(TEXT("Airlock room by oriented surfaces"),FindRedFactionRoomForPoint(L,FVector(0)),0);
    TestEqual(TEXT("Outside room remains a valid room owner"),FindRedFactionRoomForPoint(L,FVector(300,0,0)),1);
    TestEqual(TEXT("Narrow door room resolves separately"),FindRedFactionRoomForPoint(L,FVector(150,0,0)),2);
    TestEqual(TEXT("Outside all room surfaces returns no owner"),FindRedFactionRoomForPoint(L,FVector(1000)),INDEX_NONE);
    // Overlapping room bounds must not substitute for actual face classification.
    L.Rooms[0].BoundsMin=FVector(-10000); L.Rooms[0].BoundsMax=FVector(10000);
    TestEqual(TEXT("Inflated containing AABB cannot steal a different room"),FindRedFactionRoomForPoint(L,FVector(300,0,0)),1);
    for (auto& F:L.Rooms[1].SourcePolygons) F.PortalValue=42;
    TestEqual(TEXT("Portal faces participate in room lookup"),FindRedFactionRoomForPoint(L,FVector(300,0,0)),1);
    for (auto& F:L.Rooms[1].SourcePolygons) F.Flags=4;
    TestTrue(TEXT("Metadata flag4 excludes room faces"),FindRedFactionRoomForPoint(L,FVector(300,0,0))!=1);
    for (auto& F:L.Rooms[1].SourcePolygons) F.Flags=0;
    L.Rooms[1].bSkyRoom=true;
    TestTrue(TEXT("Authored sky rooms are excluded"),FindRedFactionRoomForPoint(L,FVector(300,0,0))!=1);
    L=Geometry();
    const FQuat Rotation(FVector(1,1,1).GetSafeNormal(),PI/3);
    for (auto& Room:L.Rooms)
        for (auto& Face:Room.SourcePolygons)
        {
            Face.Normal=Rotation.RotateVector(Face.Normal);
            for (auto& Position:Face.Positions) Position=Rotation.RotateVector(Position);
        }
    TestEqual(TEXT("Tilted chamber uses projected polygon ownership"),FindRedFactionRoomForPoint(L,FVector(0)),0);
    TestEqual(TEXT("Tilted outside room retains its owner"),FindRedFactionRoomForPoint(L,Rotation.RotateVector(FVector(300,0,0))),1);
    TestEqual(TEXT("Tilted narrow door resolves between rooms"),FindRedFactionRoomForPoint(L,Rotation.RotateVector(FVector(150,0,0))),2);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAirlockStateTest,"UnrealRed.Mission.Airlock.State",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRedFactionAirlockStateTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("Absent airlock defaults to RF sentinel"),FRedFactionLevelTrigger().AirlockRoomUid,-1);
    auto L=Geometry(); TArray<bool> Pressure; InitializeRedFactionRoomPressure(L,Pressure);
    TestTrue(TEXT("Indoor defaults pressurized"),Pressure[0]); TestFalse(TEXT("Outside defaults unpressurized"),Pressure[1]);
    bool Single=false;
    TestEqual(TEXT("Player outside chamber supplies adjacent room directly"),ResolveRedFactionAirlockAdjacentRoom(L,0,1,INDEX_NONE,Single),1);
    TestEqual(TEXT("Player in chamber resolves the far side of the door's two portals"),ResolveRedFactionAirlockAdjacentRoom(L,0,0,2,Single),1);
    ResolveRedFactionAirlockAdjacentRoom(L,0,0,1,Single); TestTrue(TEXT("Single-portal mover room always requests cycle"),Single);
    AddBoxRoom(L,503,FVector(-300,0,0),FVector(100)); Portal(L,0,3);
    InitializeRedFactionRoomPressure(L,Pressure);
    TestFalse(TEXT("Two-portal chamber between one-portal leaf and two-portal bridge inherits the far room's outside flag"),Pressure[0]);
    FRedFactionAirlockCycle C; C.Arm(0);
    TestFalse(TEXT("One-second cycle is pending at999ms"),C.Step(999));
    TestFalse(TEXT("At one second only pressure stage arms"),C.Step(1000));
    TestEqual(TEXT("Pressure stage deadline is50ms later"),C.PressureDeadline,int64(1050));
    TestFalse(TEXT("49ms is still pending"),C.Step(1049)); TestTrue(TEXT("50ms permits pressure flip and commit"),C.Step(1050));
    C.Reset(); C.Arm(0); TestFalse(TEXT("Large frame does not collapse both stages"),C.Step(10000)); TestTrue(TEXT("Later frame completes pressure stage"),C.Step(10050));
    constexpr int64 Period=FRedFactionTriggerInsideTime::ClockPeriodMilliseconds;
    C.Reset(); C.Arm(Period-500); TestFalse(TEXT("Wrapped first stage waits"),C.Step(499)); TestFalse(TEXT("Wrapped stage arms pressure at500"),C.Step(500)); TestTrue(TEXT("Wrapped second stage completes"),C.Step(550));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAirlockWorldTest,"UnrealRed.Mission.Airlock.World",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRedFactionAirlockWorldTest::RunTest(const FString& Parameters)
{
    FAirlockWorld W; if (!W.Initialize()) return false; TGuardValue<uint64> Frame(GFrameCounter,GFrameCounter);
    auto* Level=W.World->SpawnActor<ARedFactionImportedLevelActor>(); auto* Player=W.World->SpawnActor<ACharacter>();
    auto* Controller=W.World->SpawnActor<APlayerController>(); if (!Level||!Player||!Controller) return false;
    Controller->Possess(Player); Player->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision); Player->SetActorLocation(FVector(300,0,0));
    Level->ImportedLevel=Geometry(); Level->ImportedLevel.MovingGroups={Mover(7001),Mover(7011)};
    for (int32 I=0;I<2;++I)
    {
        auto& T=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); T.TriggerUid=6001+I; T.AirlockRoomUid=500;
        T.ClassName=TEXT("Trigger Door"); T.bUseBoxVolume=true; T.BoxExtent=FVector(500); T.ResetsCount=-1;
        T.bUseKeyRequired=true; T.NpcActivationMode=1; T.bNpcActivates=true; T.LinkedIds={7001+I*10};
    }
    Level->AppliedImportedLevelDescriptor=Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay=true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates(); Level->RebuildImportedSceneInteractions();
    auto* Motion=W.World->SpawnActor<ARedFactionMovingGeometryActor>(); FString Error; if (!Motion) return false;
    if (!TestTrue(TEXT("Real mover runtime initializes"),Motion->Initialize(Level->ImportedLevel,false,ERedFactionGraphicsPipeline::Unreal,Error))) { AddError(Error); return false; }
    Motion->BindLevelGeneration(1); Level->MovingGeometryActor=Motion;
    auto R=Level->ScanImportedTriggersForUse(Player);
    TestEqual(TEXT("First airlock query is handled but deferred"),R.AdmittedCount,1); TestEqual(TEXT("Deferred query has not committed effects"),R.CommittedCount,0);
    TestTrue(TEXT("Cycle captures initiating actor"),Level->ImportedAirlocks[0].Activator==Player);
    TestFalse(TEXT("Sibling with linked mover is blocked by pending cycle"),Level->ImportedAirlocks[1].Cycle.IsArmed());
    Level->AdvanceImportedTriggerClock(1); ++GFrameCounter; Level->UpdateImportedAirlocks();
    TestEqual(TEXT("First stage does not activate links"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,0);
    TestEqual(TEXT("First pressure-stage frame suppresses attachment following"),Level->ImportedAirlocks[0].SkipAttachmentFrame,GFrameCounter);
    Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled=true; Player->SetActorLocation(FVector(5000));
    Level->bImportedWorldPaused=true; Level->AdvanceImportedTriggerClock(1); Level->UpdateImportedAirlocks();
    TestEqual(TEXT("Pause freezes cycle clock"),Level->ImportedTriggerClockMilliseconds,1000.0); Level->bImportedWorldPaused=false;
    Level->AdvanceImportedTriggerClock(.05f); ++GFrameCounter; Level->UpdateImportedAirlocks();
    TestFalse(TEXT("Pressure flips before delayed dispatch"),Level->ImportedRoomPressurized[0]);
    TestEqual(TEXT("Delayed commit survives disable and actor leaving"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    TestTrue(TEXT("Delayed commit activates linked mover"),Motion->FindMover(7001)->IsActive());
    TestFalse(TEXT("Commit clears pending cycle"),Level->ImportedAirlocks[0].Cycle.IsArmed());
    Player->SetActorLocation(FVector(300,0,0)); ++GFrameCounter;
    TestEqual(TEXT("Active sibling mover blocks other door"),Level->TestImportedTriggerEntity(1,Player,true),ERedFactionTriggerQueryResult::Rejected);
    Motion->StopMover(7001,1);
    TestTrue(TEXT("Deferred suppress-mover path can still commit lifecycle"),Level->ActivateImportedTriggerMissionLinks(0,Player,true,false,true,true));
    TestFalse(TEXT("Suppressed mover does not start"),Motion->FindMover(7001)->IsActive());
    auto& Event=Level->ImportedLevel.Events.AddDefaulted_GetRef(); Event.EventUid=8001; Event.Kind=ERedFactionLevelEventKind::LoadLevel; Event.RawStringParameter0=TEXT("AIRLOCK_FIXTURE.RFL");
    Level->ImportedLevel.Triggers[0].LinkedIds.Add(8001);
    TestFalse(TEXT("Same-level Load_Level does not suppress movers"),Level->ShouldSuppressAirlockMovers(0));
    Event.RawStringParameter0=TEXT("next.rfl"); TestTrue(TEXT("Different-level direct Load_Level suppresses movers"),Level->ShouldSuppressAirlockMovers(0));
    Level->ImportedLevel.Triggers[1].LinkedIds.Reset(); Level->ImportedAirlocks[1].Cycle.Arm(1000);
    Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled=false; Level->ImportedRoomPressurized[0]=true; ++GFrameCounter;
    bool Delayed=false; TestTrue(TEXT("Sibling without mover does not impose its timer lock"),Level->AdmitImportedAirlockQuery(0,Player,true,Delayed)); TestTrue(TEXT("New cycle can arm"),Delayed);
    Level->AppliedImportedLevelDescriptor.Generation=2; Level->InitializeRuntimeTriggerStates();
    TestFalse(TEXT("Replacement generation discards pending cycle"),Level->ImportedAirlocks[0].Cycle.IsArmed());
    TestTrue(TEXT("Replacement generation restores initial room pressure"),Level->ImportedRoomPressurized[0]);
    // A later airlock enables an earlier attached trigger AFTER that earlier
    // trigger's inactive owner disables it. Grouping all airlocks before all
    // attachments reverses the observable result.
    auto* Owner=W.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!TestNotNull(TEXT("Attachment owner"),Owner)) return false;
    auto& SourceOwner=Level->ImportedLevel.Entities.AddDefaulted_GetRef(); SourceOwner.EntityUid=9001;
    Owner->ConfigureOriginalAIFromSourceEntity(SourceOwner);
    if (!TestTrue(TEXT("Attachment owner registers in replacement generation"),Level->RegisterRuntimeCharacterForImportedEntity(9001,Owner,2))) return false;
    Owner->SetMissionInactive(true);
    Level->ImportedLevel.Triggers[0].LinkedIds.Reset();
    Level->ImportedLevel.Triggers[1].LinkedIds={6001};
    Level->RebuildImportedSceneInteractions();
    Level->TriggerAttachmentGeneration=2;
    auto& Attachment=Level->ImportedTriggerAttachments.Add(0);
    Attachment.Owner=Owner; Attachment.OwnerUid=9001;
    Level->ImportedAirlocks[1].Cycle.Arm(0);
    Level->ImportedAirlocks[1].Cycle.Step(1000);
    Level->ImportedTriggerClockMilliseconds=1050;
    ++GFrameCounter; Level->UpdatePendingImportedTriggerActivations();
    TestFalse(TEXT("Later delayed dispatch wins over earlier attachment disable in source order"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    TestEqual(TEXT("Later airlock committed its direct trigger link"),Level->RuntimeTriggerStatePayload.States[1].ActivationCount,1);
    ++GFrameCounter; Level->UpdatePendingImportedTriggerActivations();
    TestTrue(TEXT("Earlier attachment disables again on next lifecycle visit"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled=false;
    Level->ImportedAirlocks[0].Cycle.Arm(1050);
    Level->ImportedTriggerClockMilliseconds=2050;
    ++GFrameCounter; Level->UpdatePendingImportedTriggerActivations();
    TestFalse(TEXT("Pressure-stage arm skips that trigger's attachment update"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    Level->ImportedTriggerClockMilliseconds=2100;
    ++GFrameCounter; Level->UpdatePendingImportedTriggerActivations();
    TestTrue(TEXT("Attachment resumes after pressure-stage completion"),Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAirlockRetailTest,"UnrealRed.Mission.Airlock.RetailPortals",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FRedFactionAirlockRetailTest::RunTest(const FString& Parameters)
{
    FAirlockWorld W; if (!W.Initialize()) return false;
    auto* Install=W.Instance->GetSubsystem<URedFactionInstallSubsystem>(); TArray<FString> Names; FString Error;
    if (!Install->GetStreamableVirtualFilesByKind(ERedFactionStreamedAssetKind::Level,Names,Error)) { AddError(Error); return false; }
    int32 RoomCount=0,PortalCount=0,Airlocks=0,Resolved=0;
    for (const auto& Name:Names)
    {
        FRedFactionLevelGeometry L;
        if (!URedFactionImportLibrary::LoadVirtualLevel(W.Instance,Name,L,Error)) { AddError(Name+TEXT(": ")+Error); return false; }
        RoomCount+=L.Rooms.Num(); PortalCount+=L.RoomPortals.Num();
        TSet<int32> RoomIds; for (const auto& R:L.Rooms) RoomIds.Add(R.RoomId);
        if (!TestTrue(*FString::Printf(TEXT("%s: every room has an ID of its own"),*Name),RoomIds.Num()==L.Rooms.Num() && !RoomIds.Contains(INDEX_NONE))) return false;
        for (const auto& P:L.RoomPortals)
            if (!TestTrue(TEXT("Retained portal room indices resolve"),L.Rooms.IsValidIndex(P.RoomA)&&L.Rooms.IsValidIndex(P.RoomB))) return false;
        TArray<bool> Pressure; InitializeRedFactionRoomPressure(L,Pressure);
        TestEqual(TEXT("Every imported room receives runtime pressure state"),Pressure.Num(),L.Rooms.Num());
        for (const auto& T:L.Triggers)
            if (T.AirlockRoomUid!=-1) { ++Airlocks; Resolved+=L.Rooms.ContainsByPredicate([&](const auto& R){return R.RoomId==T.AirlockRoomUid;}) ? 1 : 0; }
    }
    TestEqual(TEXT("All retail maps parsed"),Names.Num(),94); TestEqual(TEXT("Room count matches independent binary audit"),RoomCount,14694);
    TestEqual(TEXT("Previously skipped portal records retained exactly"),PortalCount,2862);
    TestEqual(TEXT("Serialized airlock records include unresolved zero IDs"),Airlocks,81); TestEqual(TEXT("58 airlock records resolve to actual rooms"),Resolved,58);
    return !HasAnyErrors();
}
#endif
