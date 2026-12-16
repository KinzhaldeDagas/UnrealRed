#include "RedFactionTriggerGeometry.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionImportedLevelActor.h"
#include "RedFactionBrowserCharacter.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include <cmath>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerGeometryTest,
    "UnrealRed.Mission.TriggerGeometry.Primitives", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerGeometryTest::RunTest(const FString& Parameters)
{
    FRedFactionLevelTrigger Trigger; Trigger.bUseBoxVolume = true; Trigger.BoxExtent = FVector(100,30,60);
    const auto Hit = [&](FVector A, FVector B) { return IsRedFactionTriggerGeometryHit(Trigger,A,A,B); };
    TestTrue(TEXT("Box admits a segment crossing with both endpoints outside"), Hit(FVector(-200,0,0),FVector(200,0,0)));
    TestFalse(TEXT("Box rejects same-side outcodes"),Hit(FVector(-200,40,0),FVector(200,40,0)));
    TestTrue(TEXT("Closed boundary remains included"),Hit(FVector(100,30,60),FVector(100,30,60)));
    TestFalse(TEXT("There is no arbitrary expanded boundary epsilon"),Hit(FVector(std::nextafter(100.0f,200.0f),0,0),FVector(std::nextafter(100.0f,200.0f),0,0)));
    TestTrue(TEXT("Degenerate segment inside is admitted"),Hit(FVector::ZeroVector,FVector::ZeroVector));
    Trigger.Orientation.Rotation = FRotator(0,90,0); Trigger.Position = FVector(1000,2000,500);
    TestTrue(TEXT("Oriented translated segment is tested in the local matrix rows"),Hit(Trigger.Position+FVector(0,-200,0),Trigger.Position+FVector(0,200,0)));
    Trigger.Position = FVector::ZeroVector; Trigger.Orientation.Rotation = FRotator::ZeroRotator;
    Trigger.bOneWay = true;
    TestTrue(TEXT("One-way admits crossing its positive third-row face against the normal"),Hit(FVector(0,0,100),FVector(0,0,0)));
    TestFalse(TEXT("One-way rejects reverse travel"),Hit(FVector(0,0,0),FVector(0,0,100)));
    TestFalse(TEXT("Starting inside cannot cross the front face"),Hit(FVector(0,0,0),FVector(0,0,-100)));
    TestFalse(TEXT("Stationary contact cannot activate a one-way box"),Hit(FVector(0,0,60),FVector(0,0,60)));
    TestFalse(TEXT("One-way misses outside the front rectangle"),Hit(FVector(0,40,100),FVector(0,40,0)));
    TestTrue(TEXT("One-way direction uses predicted minus common, distinct from physics start"),
        IsRedFactionTriggerGeometryHit(Trigger,FVector(0,0,200),FVector(0,0,100),FVector(0,0,150)));
    Trigger.bUseBoxVolume = false; Trigger.SphereRadius = 100;
    TestTrue(TEXT("Sphere tests common position independently of physics endpoints"),IsRedFactionTriggerGeometryHit(Trigger,FVector::ZeroVector,FVector(1000,0,0),FVector(2000,0,0)));
    TestFalse(TEXT("Sphere does not inherit the box's swept-segment rule"),IsRedFactionTriggerGeometryHit(Trigger,FVector(200,0,0),FVector(-200,0,0),FVector(200,0,0)));
    Trigger.bUseBoxVolume = true; Trigger.bOneWay = false; Trigger.BoxExtent = FVector(250,200,300);
    Trigger.Orientation.Rotation = FRotationMatrix::MakeFromXZ(FVector::ForwardVector,-FVector::RightVector).Rotator();
    TestFalse(TEXT("RF identity matrix and local Y size reject RF Y=2.5m (UE Z), without a second Y/Z swap"),Hit(FVector(0,0,250),FVector(0,0,250)));
    TestTrue(TEXT("RF local Z=2.5m (UE -Y) remains inside its 3m half-size"),Hit(FVector(0,-250,0),FVector(0,-250,0)));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerGeometryWorldTest,
    "UnrealRed.Mission.TriggerGeometry.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerGeometryWorldTest::RunTest(const FString& Parameters)
{
    struct FScope
    {
        UGameInstance* Instance=nullptr; UWorld* World=nullptr;
        ~FScope()
        {
            if(World) World->EndPlay(EEndPlayReason::Quit); if(Instance) Instance->Shutdown();
            if(World && GEngine) { GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true); World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World); }
        }
    } Scope;
    TGuardValue<uint64> FrameGuard(GFrameCounter,GFrameCounter);
    Scope.Instance=NewObject<UGameInstance>(GEngine); Scope.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Scope.World=Scope.Instance->GetWorld(); if(!Scope.World) return false;
    Scope.World->CreateAISystem(); Scope.World->InitializeActorsForPlay(FURL()); Scope.World->BeginPlay();
    auto* Level=Scope.World->SpawnActor<ARedFactionImportedLevelActor>(); auto* Character=Scope.World->SpawnActor<ARedFactionBrowserCharacter>();
    if(!Level || !Character) return false;
    Character->bLifeInitialized=true; Character->CurrentLife=Character->MaximumLife=100; Character->bCharacterVisualLoaded=true;
    Character->DispatchBeginPlay(); Character->SetActorTickEnabled(false);
    Character->GetCapsuleComponent()->SetGenerateOverlapEvents(true);
    Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Character->GetCapsuleComponent()->SetCollisionObjectType(ECC_Pawn);
    Character->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
    Character->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_WorldDynamic,ECR_Overlap);

    auto* Movement=Character->GetCharacterMovement(); Movement->bRunPhysicsWithNoController=true; Movement->SetMovementMode(MOVE_Flying);
    Movement->MaxFlySpeed=2000; Movement->BrakingDecelerationFlying=0;
    const float HalfHeight=Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    Character->SetActorLocation(FVector(-400,0,HalfHeight));
    auto& Trigger=Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Trigger.TriggerUid=6001; Trigger.ClassName=TEXT("Trigger Event");
    Trigger.bUseBoxVolume=true; Trigger.BoxExtent=FVector(10,100,100); Trigger.ResetsCount=-1; Trigger.bNpcActivates=true; Trigger.NpcActivationMode=1; Trigger.LinkedIds={8001};
    auto& Event=Level->ImportedLevel.Events.AddDefaulted_GetRef(); Event.EventUid=8001; Event.Kind=ERedFactionLevelEventKind::Delay;
    Level->AppliedImportedLevelDescriptor=Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay=true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    TestTrue(TEXT("Spatial trigger owns a real component"),Level->AddImportedSceneInteractionVolume(ERedFactionSceneInteractionKind::MissionTrigger,0,INDEX_NONE,6001,TEXT("swept"),FVector::ZeroVector,FRotator::ZeroRotator,FVector(10,100,100),true,{8001}));
    Level->bImportOnBeginPlay=false;
    Scope.World->GetWorldSettings()->NotifyBeginPlay();
    TestTrue(TEXT("World has begun play so overlap delegates are delivered"),Scope.World->HasBegunPlay());
    ++GFrameCounter; Movement->Velocity=FVector(2000,0,0);
    Movement->TickComponent(0.4f,LEVELTICK_All,&Movement->PrimaryComponentTick);
    TestTrue(TEXT("Real character movement travels past the thin box"),Character->GetActorLocation().X>100);
    TestFalse(TEXT("Movement delegate captures a current-frame segment"),Character->GetImportedTriggerMotionSegments().IsEmpty());
    Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Cross-through activates despite the final position lying outside"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Same-frame flag prevents duplicate processing"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    ++GFrameCounter;
    TestTrue(TEXT("Prior-frame motion cannot be replayed"),Character->GetImportedTriggerMotionSegments().IsEmpty());
    Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Stale movement causes no activation"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    auto& State=Level->RuntimeTriggerStatePayload.States[0]; State.bForwardDisabled=true;
    Level->SceneInteractions[0].Kind=ERedFactionSceneInteractionKind::Door;
    Character->SetActorLocation(FVector(0,0,HalfHeight));
    auto* Volume=Level->SceneInteractionVolumes[0].Get(); Volume->UpdateOverlaps();
    TestTrue(TEXT("The door fixture has an actual engine overlap"),Volume->IsOverlappingActor(Character));
    TestTrue(TEXT("Disabled door retains its real occupant for re-enabling"),Level->SceneInteractions[0].MissionTriggerOverlapCounts.Contains(Character));
    Level->EnableImportedTriggerByUid(6001,true); Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Re-enabled door activates its stationary occupant without exit/re-entry"),State.ActivationCount,2);
    Character->SetMissionInactive(true); ++GFrameCounter;
    TestFalse(TEXT("Inactive characters cannot activate a trigger through direct admission"),Level->IsImportedTriggerActivationEligible(0,Character,false));
    return !HasAnyErrors();
}
#endif
