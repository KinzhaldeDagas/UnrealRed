#include "RedFactionTriggerUse.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include <limits>
#include <cmath>

namespace
{
struct FTriggerUseWorld
{
    UGameInstance* Instance = nullptr;
    UWorld* World = nullptr;
    bool Initialize()
    {
        Instance = NewObject<UGameInstance>(GEngine);
        Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        World = Instance->GetWorld();
        return World != nullptr;
    }
    ~FTriggerUseWorld()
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
void SetCommonPosition(ARedFactionBrowserCharacter* Character, const FVector& Position)
{
    Character->SetActorLocation(Position + FVector::UpVector * Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerUseGeometryTest,
    "UnrealRed.Mission.TriggerUse.Geometry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerUseGeometryTest::RunTest(const FString& Parameters)
{
    const FVector X(1,0,0), MinusX(-1,0,0), Zero(0);
    TestTrue(TEXT("Range includes both collision radii plus 2.5 meters"), IsRedFactionMutualUseGeometry(Zero,50,X,FVector(350,0,0),50,MinusX));
    TestFalse(TEXT("Immediately beyond summed range is rejected"), IsRedFactionMutualUseGeometry(Zero,50,X,FVector(350.01,0,0),50,MinusX));
    TestFalse(TEXT("Player must face the target"), IsRedFactionMutualUseGeometry(Zero,50,MinusX,FVector(200,0,0),50,MinusX));
    TestFalse(TEXT("Target must also face the player"), IsRedFactionMutualUseGeometry(Zero,50,X,FVector(200,0,0),50,X));
    const float Threshold = .3f;
    const float Below = std::nextafter(Threshold, 0.0f);
    TestTrue(TEXT("Nearest stored float above double 0.3 passes"), IsRedFactionMutualUseGeometry(Zero,50,FVector(Threshold,FMath::Sqrt(1-Threshold*Threshold),0),FVector(200,0,0),50,MinusX));
    TestFalse(TEXT("Next float below double 0.3 fails"), IsRedFactionMutualUseGeometry(Zero,50,FVector(Below,FMath::Sqrt(1-Below*Below),0),FVector(200,0,0),50,MinusX));
    TestTrue(TEXT("Coincident positions retain native unordered-comparison admission"), IsRedFactionMutualUseGeometry(Zero,50,MinusX,Zero,50,X));
    TestFalse(TEXT("Nonfinite host input is rejected"), IsRedFactionMutualUseGeometry(FVector(std::numeric_limits<double>::infinity(),0,0),50,X,Zero,50,MinusX));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerUseWorldTest,
    "UnrealRed.Mission.TriggerUse.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerUseWorldTest::RunTest(const FString& Parameters)
{
    FTriggerUseWorld Scope; if (!Scope.Initialize()) return false;
    TGuardValue<uint64> FrameGuard(GFrameCounter, GFrameCounter);
    auto* Level = Scope.World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* Player = Scope.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Target = Scope.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!Level || !Player || !Target) return false;
    for (auto* Character : {Player,Target})
    {
        Character->bLifeInitialized = true; Character->CurrentLife = Character->MaximumLife = 100;
        Character->bCharacterVisualLoaded = true;
        Character->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    auto& Entity = Level->ImportedLevel.Entities.AddDefaulted_GetRef();
    Entity.EntityUid = 5001; Entity.FriendlinessCode = 1;
    Target->ConfigureOriginalAIFromSourceEntity(Entity);
    Target->CharacterMetadata.bSentientEntityClass = true;
    SetCommonPosition(Player,FVector::ZeroVector); SetCommonPosition(Target,FVector(200,0,0));
    Player->SetActorRotation(FRotator::ZeroRotator); Target->SetActorRotation(FRotator(0,180,0));
    Level->ImportedLevel.Triggers.SetNum(5);
    for (int32 Index=0;Index<5;++Index)
    {
        auto& T = Level->ImportedLevel.Triggers[Index];
        T.TriggerUid = 6001+Index; T.ClassName = TEXT("Custom Use Trigger");
        T.bUseBoxVolume = true; T.BoxExtent = FVector(300); T.bUseKeyRequired = true;
        T.ResetsCount = -1; T.NpcActivationMode = 1; T.bNpcActivates = true;
    }
    Level->ImportedLevel.Triggers[0].LinkedIds = {6002,7001};
    Level->ImportedLevel.Triggers[1].ClassName = TEXT("Door");
    Level->ImportedLevel.Triggers[1].bDisabled = true;
    Level->ImportedLevel.Triggers[2].Position = FVector(10000,0,0);
    Level->ImportedLevel.Triggers[2].InsideTimeSeconds = 1;
    for (int32 Index : {3,4})
    {
        auto& T = Level->ImportedLevel.Triggers[Index];
        T.bAutoTrigger = true; T.Position = FVector(20000,0,0); T.InsideTimeSeconds = 99;
        T.LinkedIds = {5001};
    }
    auto& Ambient = Level->ImportedLevel.AmbientSounds.AddDefaulted_GetRef(); Ambient.SoundUid = 7001;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    Level->RebuildImportedSceneInteractions();
    TestTrue(TEXT("Target has a captured live owner"), Level->RegisterRuntimeCharacterForImportedEntity(5001,Target,1));
    Level->ImportedEntityInitializationGeneration = 1; Level->InitializeImportedAutoTriggerBindings();
    Level->SetRuntimeAmbientSoundEnabledByUid(7001,false);
    auto InteractionFor = [Level](int32 Source) { return Level->SceneInteractions.IndexOfByPredicate([Source](const auto& I){return I.SourceTriggerIndex==Source;}); };
    if (!TestTrue(TEXT("All source triggers have interaction records"), InteractionFor(0)!=INDEX_NONE && InteractionFor(1)!=INDEX_NONE && InteractionFor(2)!=INDEX_NONE && InteractionFor(3)!=INDEX_NONE && InteractionFor(4)!=INDEX_NONE)) return false;
    TestTrue(TEXT("Door components are created before ordinary triggers"), InteractionFor(1)<InteractionFor(0));
    TestEqual(TEXT("Auto Use creates no spatial collision host"), Level->SceneInteractions[InteractionFor(3)].VolumeIndex,INDEX_NONE);
    SetCommonPosition(Player,FVector(10000,0,0));
    TestEqual(TEXT("Remote InsideTime can arm before a later Use"), Level->TestImportedTriggerEntity(InteractionFor(2),Player,true),ERedFactionTriggerQueryResult::Waiting);
    SetCommonPosition(Player,FVector::ZeroVector); ++GFrameCounter;
    FText Status;
    TestTrue(TEXT("Use scans every source trigger even with a tiny UI search distance"),Level->TryUseImportedSceneInteraction(Player,1,Status));
    TestEqual(TEXT("First source commits"),Level->RuntimeTriggerStatePayload.States[0].ActivationCount,1);
    TestEqual(TEXT("Earlier source enables later source which commits in the same scan"),Level->RuntimeTriggerStatePayload.States[1].ActivationCount,1);
    TestEqual(TEXT("Use also queries and resets distant shared InsideTime"),Level->RuntimeTriggerInsideTimes[2].GetDeadlineMilliseconds(),int64(-1));
    TestEqual(TEXT("Any ordinary admission suppresses auto fallback"),Level->RuntimeTriggerStatePayload.States[3].ActivationCount,0);
    bool bAmbient = false;
    TestTrue(TEXT("Ambient state is readable"),Level->GetRuntimeAmbientSoundEnabledByUid(7001,bAmbient));
    TestTrue(TEXT("Direct ambient link is enabled"),bAmbient);
    Level->RuntimeTriggerStatePayload.States[1].bForwardDisabled = true;
    Level->ActiveImportedTriggerMissionDispatchIndices.Add(InteractionFor(0)); ++GFrameCounter;
    auto Result = Level->ScanImportedTriggersForUse(Player);
    TestEqual(TEXT("Admitted ordinary query stays handled when reentrant commit is blocked"),Result.AdmittedCount,1);
    TestEqual(TEXT("Handled ordinary query is not a committed effect receipt"),Result.CommittedCount,0);
    TestFalse(TEXT("Failed commit cannot incorrectly start auto fallback"),Result.bAutoMatched);
    Level->ActiveImportedTriggerMissionDispatchIndices.Reset();
    Level->RuntimeTriggerStatePayload.States[0].bForwardDisabled = true;
    ++GFrameCounter;
    Result = Level->ScanImportedTriggersForUse(Player);
    TestTrue(TEXT("Auto fallback finds the mutually facing friendly sentient"),Result.bAutoMatched);
    TestEqual(TEXT("Only first matching auto trigger commits"),Result.CommittedCount,1);
    TestEqual(TEXT("Auto bypasses its distant shape and 99-second InsideTime"),Level->RuntimeTriggerStatePayload.States[3].ActivationCount,1);
    TestEqual(TEXT("Auto scan stops before the second matching source"),Level->RuntimeTriggerStatePayload.States[4].ActivationCount,0);
    Level->RuntimeTriggerStatePayload.States[3].bForwardDisabled = true; ++GFrameCounter;
    Level->ActiveImportedTriggerMissionDispatchIndices.Add(InteractionFor(4));
    Result = Level->ScanImportedTriggersForUse(Player);
    TestTrue(TEXT("Auto match also remains handled after a blocked commit"),Result.bAutoMatched);
    TestEqual(TEXT("Auto handled result does not fabricate an effect"),Result.CommittedCount,0);
    Level->ActiveImportedTriggerMissionDispatchIndices.Reset(); ++GFrameCounter;
    Result = Level->ScanImportedTriggersForUse(Player);
    TestTrue(TEXT("Next auto source can match after first is disabled"),Result.bAutoMatched);
    TestEqual(TEXT("Entity-only links consume activation count"),Level->RuntimeTriggerStatePayload.States[4].ActivationCount,1);
    ++GFrameCounter; Target->SetActorRotation(FRotator::ZeroRotator);
    TestFalse(TEXT("Facing away blocks auto targeting"),Level->ScanImportedTriggersForUse(Player).bAutoMatched);
    Target->SetActorRotation(FRotator(0,180,0)); Target->PreviewEnemyOriginalFriendlinessCode = 0;
    TestFalse(TEXT("Friendliness zero blocks auto targeting"),Level->ScanImportedTriggersForUse(Player).bAutoMatched);
    Target->PreviewEnemyOriginalFriendlinessCode = 2; Target->CharacterMetadata.bSentientEntityClass = false;
    TestFalse(TEXT("Humanoid appearance alone does not imply sentient eligibility"),Level->ScanImportedTriggersForUse(Player).bAutoMatched);
    Target->CharacterMetadata.bSentientEntityClass = true; Target->bCombatDead = true;
    TestFalse(TEXT("Dead target is rejected"),Level->ScanImportedTriggersForUse(Player).bAutoMatched);
    Target->bCombatDead = false;
    TestTrue(TEXT("Friendliness two is accepted"),Level->ScanImportedTriggersForUse(Player).bAutoMatched);
    ++GFrameCounter;
    // Waiting ordinary query returns zero and therefore must not hide the auto fallback.
    Level->ImportedLevel.Triggers[2].Position = FVector::ZeroVector;
    Result = Level->ScanImportedTriggersForUse(Player);
    TestTrue(TEXT("Pending ordinary InsideTime remains visible"),Result.bWaiting);
    TestTrue(TEXT("Pending ordinary InsideTime still allows auto fallback"),Result.bAutoMatched);
    auto* Replacement = Scope.World->SpawnActor<ARedFactionBrowserCharacter>();
    if (!Replacement) return false;
    Replacement->ConfigureOriginalAIFromSourceEntity(Entity);
    TestTrue(TEXT("Original common can retire"),Level->UnregisterRuntimeCharacterForImportedEntity(5001,Target,true));
    TestTrue(TEXT("New owner can register independently"),Level->RegisterRuntimeCharacterForImportedEntity(5001,Replacement,1));
    Level->InitializeImportedAutoTriggerBindings(); ++GFrameCounter;
    TestTrue(TEXT("Bindings retain original weak identity"),Level->ImportedAutoTriggerTargets[4][0].Character==Target);
    TestFalse(TEXT("Replacement UID cannot impersonate captured handle"),Level->ScanImportedTriggersForUse(Player).bAutoMatched);
    Level->AppliedImportedLevelDescriptor.Generation = 2; Level->InitializeRuntimeTriggerStates();
    TestEqual(TEXT("Generation reset discards auto target handles"),Level->ImportedAutoTriggerTargets.Num(),0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerUseRetailTest,
    "UnrealRed.Mission.TriggerUse.RetailRouting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerUseRetailTest::RunTest(const FString& Parameters)
{
    FTriggerUseWorld Scope; if (!Scope.Initialize()) return false;
    FString Error; auto* Install = Scope.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!Install || !TestTrue(TEXT("Retail install selected"),Install->SetRuntimeInstallRootOverride(FPaths::Combine(FPaths::ProjectDir(),TEXT("Red Faction")),Error))) return false;
    auto* Level = Scope.World->SpawnActor<ARedFactionImportedLevelActor>(); if (!Level) return false;
    int32 AutoCount = 0, EntityLinks = 0, OtherLinks = 0;
    for (const FString Name : {TEXT("L4S2.rfl"),TEXT("L11S2.rfl")})
    {
        FRedFactionLevelGeometry Geometry;
        if (!TestTrue(*FString::Printf(TEXT("Parse retail %s"),*Name),URedFactionImportLibrary::LoadVirtualLevel(Scope.Instance,Name,Geometry,Error))) return false;
        Level->ImportedLevel = MoveTemp(Geometry);
        Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay = true;
        Level->InitializeRuntimeTriggerStates(); Level->RebuildImportedSceneInteractions();
        for (int32 Index=0;Index<Level->ImportedLevel.Triggers.Num();++Index)
        {
            const auto& T = Level->ImportedLevel.Triggers[Index]; if (!T.bAutoTrigger) continue; ++AutoCount;
            const auto* Interaction = Level->SceneInteractions.FindByPredicate([Index](const auto& I){return I.SourceTriggerIndex==Index;});
            if (!TestNotNull(TEXT("True auto record gets a dedicated interaction"),Interaction)) return false;
            TestEqual(TEXT("True auto record has no spatial trigger volume"),Interaction->VolumeIndex,INDEX_NONE);
            for (int32 Link : T.LinkedIds)
            {
                const auto* E = Level->ImportedLevel.Entities.FindByPredicate([Link](const auto& E){return E.EntityUid==int64(uint32(Link));});
                if (E)
                {
                    ++EntityLinks;
                    TestEqual(TEXT("Retail auto entity is guard 1287"),E->EntityUid,int64(1287));
                    TestEqual(TEXT("Authored guard friendliness does not initially pass auto predicate"),E->FriendlinessCode,0);
                }
                else
                {
                    ++OtherLinks;
                    AddInfo(FString::Printf(TEXT("Auto trigger %lld in %s link %u: event=%d clutter=%d mover=%d"),T.TriggerUid,*Name,uint32(Link),
                        Level->ImportedLevel.Events.ContainsByPredicate([Link](const auto& E){return E.EventUid==int64(uint32(Link));}),
                        Level->ImportedLevel.Clutters.ContainsByPredicate([Link](const auto& C){return C.ClutterUid==int64(uint32(Link));}),
                        Level->ImportedLevel.MovingGroups.ContainsByPredicate([Link](const auto& G){return G.GetMoverUid()==int64(uint32(Link));})));
                }
            }
        }
    }
    TestEqual(TEXT("Both true auto records are routed"),AutoCount,2);
    TestEqual(TEXT("Only one authored auto link resolves to an entity"),EntityLinks,1);
    TestEqual(TEXT("Two nonentity links cannot fabricate auto target characters"),OtherLinks,2);
    return !HasAnyErrors();
}
#endif
