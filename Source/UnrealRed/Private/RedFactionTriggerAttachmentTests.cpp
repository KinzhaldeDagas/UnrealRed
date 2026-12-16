#include "RedFactionImportedLevelActor.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBrowserCharacter.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerAttachmentWorldTest,
    "UnrealRed.Mission.TriggerAttachment.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionTriggerAttachmentWorldTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("Unattached source default matches RF sentinel"), FRedFactionLevelTrigger().AttachedToUid,-1);
    struct FWorldScope
    {
        UGameInstance* Instance = nullptr; UWorld* World = nullptr;
        ~FWorldScope()
        {
            if (World) World->EndPlay(EEndPlayReason::Quit);
            if (Instance) Instance->Shutdown();
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!Fixture.World) return false;
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Owner = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!Level || !Owner) return false;
    auto& Source = Level->ImportedLevel.Entities.AddDefaulted_GetRef(); Source.EntityUid = 5001; Source.ClassName = TEXT("miner1");
    Owner->ConfigureOriginalAIFromSourceEntity(Source);
    const FVector Initial(400,200,300);
    Owner->SetActorLocation(Initial + FVector::UpVector * Owner->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    Owner->SetActorRotation(FRotator(0,45,0));
    auto& Trigger = Level->ImportedLevel.Triggers.AddDefaulted_GetRef();
    Trigger.TriggerUid = 6001; Trigger.ClassName = TEXT("Trigger Event"); Trigger.AttachedToUid = 5001;
    Trigger.bUseBoxVolume = true; Trigger.BoxExtent = FVector(100,30,40); Trigger.Position = FVector(-1000,0,0); Trigger.ResetsCount = -1;
    auto& Missing = Level->ImportedLevel.Triggers.AddDefaulted_GetRef(); Missing.TriggerUid = 6002; Missing.AttachedToUid = 5002;
    Missing.Position = FVector(600,600,600); Missing.ResetsCount = -1;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Level->InitializeRuntimeTriggerStates(); Level->InitializeRuntimeMissionStates();
    TestTrue(TEXT("Live owner registers with source identity"), Level->RegisterRuntimeCharacterForImportedEntity(5001,Owner,1));
    TestTrue(TEXT("Trigger has a real collision host"), Level->AddImportedSceneInteractionVolume(
        ERedFactionSceneInteractionKind::MissionTrigger,0,INDEX_NONE,6001,TEXT("attached"),FVector(-1000,0,0),FRotator::ZeroRotator,FVector(100,30,40),true,{}));
    Level->ImportedEntityInitializationGeneration = 1;
    Level->InitializeImportedTriggerAttachments();
    TestTrue(TEXT("Binding copies the common foot position immediately without authored offset"),
        Level->GetRuntimeImportedTrigger(0).Position.Equals(Initial));
    TestTrue(TEXT("Binding copies the owner orientation"), Level->GetRuntimeImportedTrigger(0).Orientation.Rotation.Equals(FRotator(0,45,0)));
    TestTrue(TEXT("Authored trigger position remains unchanged"), Level->ImportedLevel.Triggers[0].Position.Equals(FVector(-1000,0,0)));
    auto* Volume = Level->SceneInteractionVolumes[0].Get();
    TestTrue(TEXT("Collision host starts at runtime pose"), Volume->GetComponentLocation().Equals(Initial));
    auto& State = Level->RuntimeTriggerStatePayload.States[0];
    State.CooldownRemainingSeconds = 12; State.ResetRemainingSeconds = 5; State.bResetArmed = true;
    State.StateServerWorldTimeSeconds = 7; State.ActivationCount = 3;
    Owner->SetMissionInactive(true);
    Level->UpdateImportedTriggerAttachments();
    TestTrue(TEXT("Inactive owner sets forward-disable"), State.bForwardDisabled);
    TestEqual(TEXT("Owner inactivity preserves cooldown time anchor"), State.StateServerWorldTimeSeconds,7.0);
    TestEqual(TEXT("Owner inactivity preserves activation count"), State.ActivationCount,3);
    TestTrue(TEXT("Owner inactivity preserves armed reset"), State.bResetArmed);
    Level->SetImportedCommonInactive(6001,true);
    Owner->SetActorLocation(FVector(900,300,200));
    Owner->SetActorRotation(FRotator(0,90,0));
    Owner->SetMissionInactive(false);
    Level->UpdateImportedTriggerAttachments();
    TestFalse(TEXT("Active owner clears disable even when trigger itself is inactive"), State.bForwardDisabled);
    TestTrue(TEXT("Trigger's own inactivity freezes pose following"), Level->GetRuntimeImportedTrigger(0).Position.Equals(Initial));
    Level->SetImportedCommonInactive(6001,false);
    Level->UpdateImportedTriggerAttachments();
    const FVector Moved = Owner->GetActorLocation() - FVector::UpVector * Owner->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    TestTrue(TEXT("Show resumes current owner pose without stored relative offset"), Level->GetRuntimeImportedTrigger(0).Position.Equals(Moved));
    TestTrue(TEXT("Moving collision host follows rotation"), Volume->GetComponentRotation().Equals(FRotator(0,90,0)));
    Level->bImportedWorldPaused = true; Owner->SetActorLocation(FVector(1500,0,0));
    Level->UpdateImportedTriggerAttachments();
    TestTrue(TEXT("World pause freezes attachment updates"), Level->GetRuntimeImportedTrigger(0).Position.Equals(Moved));
    Level->bImportedWorldPaused = false;
    // No repeated UID lookup after the binding pass: a late owner stays unbound.
    auto& LateSource = Level->ImportedLevel.Entities.AddDefaulted_GetRef(); LateSource.EntityUid = 5002;
    auto* LateOwner = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    LateOwner->ConfigureOriginalAIFromSourceEntity(LateSource);
    TestTrue(TEXT("Late source registers independently"), Level->RegisterRuntimeCharacterForImportedEntity(5002,LateOwner,1));
    Level->InitializeImportedTriggerAttachments(); Level->UpdateImportedTriggerAttachments();
    TestFalse(TEXT("Missing initial attachment never guesses a replacement runtime handle"), Level->ImportedTriggerAttachments[1].Owner.IsValid());
    TestTrue(TEXT("Missing owner leaves authored shape"), Level->GetRuntimeImportedTrigger(1).Position.Equals(FVector(600,600,600)));
    Level->SetImportedCommonInactive(6001,true);
    TestTrue(TEXT("Owner queues common removal"), Level->QueueImportedEntityCommonObjectRemoval(5001,Owner,1));
    Owner->Destroy(); Level->DrainImportedEntityCommonObjectRemovals(0);
    Level->UpdateImportedTriggerAttachments();
    TestTrue(TEXT("Owner removal retires attached trigger despite its own inactivity"), Level->IsImportedTriggerRetired(0));
    TestFalse(TEXT("Retired trigger cannot pass activation admission"), Level->IsImportedTriggerActivationEligible(0,nullptr,false));
    TestFalse(TEXT("Retired trigger leaves common protection/visibility lookup"), Level->IsImportedProtectionCommonUid(6001));
    TestEqual(TEXT("Retired collision host is disabled"), Volume->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
    TestTrue(TEXT("Later enable of missing trigger is handled without resurrection"), Level->EnableImportedTriggerByUid(6001));
    TestTrue(TEXT("Forward enable does not resurrect a deleted common object"), Level->IsImportedTriggerRetired(0));
    State.ResetRemainingSeconds = 0; State.StateServerWorldTimeSeconds = 0; State.bResetArmed = true;
    Level->UpdateImportedTriggerClutterResets(100);
    TestTrue(TEXT("Deleted trigger cannot consume a reset or toggle linked clutter"), State.bResetArmed);
    TestFalse(TEXT("Retirement is not fabricated activation-count exhaustion"), State.bExhausted);

    Level->AppliedImportedLevelDescriptor.Generation = 2;
    TestFalse(TEXT("Old generation retirement cannot suppress a new trigger"), Level->IsImportedTriggerRetired(0));
    TestTrue(TEXT("Old pose cannot leak into a new generation"), Level->GetRuntimeImportedTrigger(0).Position.Equals(FVector(-1000,0,0)));
    return !HasAnyErrors();
}
#endif
