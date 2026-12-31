#include "RedFactionWeaponPickupActor.h"

#include "Components/SphereComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionNativeItemPickup.h"
#include "RedFactionEntitySpeechResources.h"
#include "RedFactionNativeDeadline.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionMultiplayerState.h"
#include "RedFactionVirtualFileSourceIdentity.h"
#include "TimerManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionPBRMaterialLibrary.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionWeaponPickup, Log, All);

namespace
{
    struct FReplicatedPickupPresentationDecision
    {
        bool bVisible = false;
        bool bScheduleRespawn = false;
        float RespawnDelaySeconds = 0.0f;
    };

    double ResolvePickupServerWorldTimeSeconds(const UWorld* World)
    {
        if (!World)
        {
            return 0.0;
        }
        if (const AGameStateBase* GameState = World->GetGameState())
        {
            return GameState->GetServerWorldTimeSeconds();
        }
        return World->GetTimeSeconds();
    }

    FReplicatedPickupPresentationDecision ResolveReplicatedPickupPresentation(
        const bool bActive,
        const bool bRespawnPending,
        const bool bRespawnTimerPaused,
        const float RespawnRemainingSeconds,
        const double StateServerWorldTimeSeconds,
        const double CurrentServerWorldTimeSeconds)
    {
        FReplicatedPickupPresentationDecision Decision;
        if (bActive)
        {
            Decision.bVisible = true;
            return Decision;
        }
        if (!bRespawnPending || bRespawnTimerPaused)
        {
            return Decision;
        }

        const double StateAgeSeconds = FMath::Max(
            CurrentServerWorldTimeSeconds - StateServerWorldTimeSeconds,
            0.0);
        Decision.RespawnDelaySeconds = FMath::Max(
            RespawnRemainingSeconds - static_cast<float>(StateAgeSeconds),
            0.0f);
        if (Decision.RespawnDelaySeconds <= KINDA_SMALL_NUMBER)
        {
            Decision.bVisible = true;
            Decision.RespawnDelaySeconds = 0.0f;
            return Decision;
        }

        Decision.bScheduleRespawn = true;
        return Decision;
    }

    bool ShouldKeepRetailWeaponPickupVisible(
        const bool bWeaponPickup,
        const bool bMultiplayerRules,
        const bool bWeaponsStay)
    {
        return bWeaponPickup && bMultiplayerRules && bWeaponsStay;
    }

    bool ShouldDestroyConsumedPickup(
        const bool bDynamicDroppedPickup,
        const bool bRespawns)
    {
        return bDynamicDroppedPickup && !bRespawns;
    }

    bool ShouldPresentReplicatedPickupRespawnSound(
        const bool bHasAppliedAuthoritativeState,
        const bool bPreviousAuthoritativeActive,
        const bool bNextAuthoritativeActive,
        const int64 NextRevision,
        const int64 LastAppliedRevision,
        const int64 LastPresentedSoundRevision)
    {
        return bHasAppliedAuthoritativeState &&
            !bPreviousAuthoritativeActive &&
            bNextAuthoritativeActive &&
            NextRevision > LastAppliedRevision &&
            NextRevision > LastPresentedSoundRevision;
    }

    FString ResolveWeaponsStayConsumerPrefix(
        ARedFactionBrowserCharacter* BrowserCharacter)
    {
        if (!BrowserCharacter)
        {
            return FString();
        }
        if (ARedFactionMultiplayerPlayerState* PlayerState =
                BrowserCharacter->GetPlayerState<ARedFactionMultiplayerPlayerState>())
        {
            PlayerState->EnsureSessionPlayerIdentity();
            const FString Prefix = PlayerState->BuildWeaponsStayConsumerPrefix();
            if (!Prefix.IsEmpty())
            {
                return Prefix;
            }
        }
        return FString::Printf(
            TEXT("pawn:%u|"),
            BrowserCharacter->GetUniqueID());
    }

    FString ResolveWeaponsStayConsumerKey(
        ARedFactionBrowserCharacter* BrowserCharacter)
    {
        if (!BrowserCharacter)
        {
            return FString();
        }
        if (ARedFactionMultiplayerPlayerState* PlayerState =
                BrowserCharacter->GetPlayerState<ARedFactionMultiplayerPlayerState>())
        {
            PlayerState->EnsureSessionPlayerIdentity();
            const FString Key = PlayerState->BuildWeaponsStayConsumerKey();
            if (!Key.IsEmpty())
            {
                return Key;
            }
        }
        return ResolveWeaponsStayConsumerPrefix(BrowserCharacter) + TEXT("life:1");
    }

    void AddUniqueMeshCandidate(TArray<FString>& InOutCandidates, const FString& Candidate)
    {
        if (Candidate.IsEmpty())
        {
            return;
        }

        if (!InOutCandidates.ContainsByPredicate([&Candidate](const FString& Existing)
        {
            return Existing.Equals(Candidate, ESearchCase::IgnoreCase);
        }))
        {
            InOutCandidates.Add(Candidate);
        }
    }

    void BuildWeaponMeshCandidates(const FString& MeshFileName, TArray<FString>& OutCandidates)
    {
        OutCandidates.Reset();

        FString TrimmedMeshFileName = MeshFileName;
        TrimmedMeshFileName.TrimStartAndEndInline();
        if (TrimmedMeshFileName.IsEmpty())
        {
            return;
        }

        AddUniqueMeshCandidate(OutCandidates, TrimmedMeshFileName);

        const int32 ExtensionIndex = TrimmedMeshFileName.Find(TEXT("."), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
        if (ExtensionIndex == INDEX_NONE)
        {
            AddUniqueMeshCandidate(OutCandidates, TrimmedMeshFileName + TEXT(".v3m"));
            AddUniqueMeshCandidate(OutCandidates, TrimmedMeshFileName + TEXT(".v3c"));
            return;
        }

        const FString BaseName = TrimmedMeshFileName.Left(ExtensionIndex);
        const FString Extension = TrimmedMeshFileName.Mid(ExtensionIndex).ToLower();
        if (Extension.Equals(TEXT(".vfx"), ESearchCase::IgnoreCase))
        {
            AddUniqueMeshCandidate(OutCandidates, BaseName + TEXT(".v3c"));
            AddUniqueMeshCandidate(OutCandidates, BaseName + TEXT(".v3m"));
        }
        else if (Extension.Equals(TEXT(".vcm"), ESearchCase::IgnoreCase))
        {
            AddUniqueMeshCandidate(OutCandidates, BaseName + TEXT(".v3c"));
            AddUniqueMeshCandidate(OutCandidates, BaseName + TEXT(".v3m"));
        }
        else if (Extension.Equals(TEXT(".v3c"), ESearchCase::IgnoreCase))
        {
            AddUniqueMeshCandidate(OutCandidates, BaseName + TEXT(".v3m"));
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionPickupMaterialOnlyPipelineTransitionTest,
    "UnrealRed.Graphics.PickupMaterialOnlyPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPickupMaterialOnlyPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    TStrongObjectPtr<URedFactionPBRMaterialLibrary> Library(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary")));
    if (!TestNotNull(TEXT("The pickup transition can load the shipped PBR library"), Library.Get()) ||
        !TestTrue(TEXT("The shipped PBR library has a pickup fixture"), Library->Entries.Num() > 0))
    {
        return false;
    }

    const FString LogicalName = Library->Entries[0].LogicalName;
    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    UTexture2D* OriginalTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The pickup transition primes isolated pipeline texture variants"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                LogicalName,
                OriginalTexture,
                PrimeError)))
    {
        AddError(PrimeError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    ARedFactionWeaponPickupActor* Pickup = NewObject<ARedFactionWeaponPickupActor>(
        GetTransientPackage(),
        NAME_None,
        RF_Transient);
    if (!TestNotNull(TEXT("The pickup transition fixture is available"), Pickup))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    FRedFactionMeshSection SourceSection;
    SourceSection.TextureName = LogicalName;
    SourceSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(80.0, 0.0, 0.0),
        FVector(0.0, 80.0, 0.0),
    };
    SourceSection.Indices = {0, 1, 2};
    SourceSection.Normals.Init(FVector::UpVector, 3);
    SourceSection.UV0 = {
        FVector2D(0.0, 0.0),
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0),
    };
    SourceSection.VertexColors.Init(FLinearColor::White, 3);
    Pickup->PickupVisualSections = {SourceSection};

    FString BuildError;
    if (!TestTrue(
            TEXT("The Original pickup fixture builds"),
            URedFactionImportLibrary::BuildProceduralMeshFromSections(
                Pickup,
                Pickup->PickupMeshComponent,
                Pickup->PickupVisualSections,
                false,
                BuildError,
                ERedFactionGraphicsPipeline::Original)))
    {
        AddError(BuildError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    UMaterialInterface* OriginalMaterial = Pickup->PickupMeshComponent->GetMaterial(0);
    const TArray<FVector> LiveVertices = {
        FVector(23.0, 5.0, 2.0),
        FVector(103.0, 5.0, 2.0),
        FVector(23.0, 85.0, 2.0),
    };
    const TArray<FVector2D> EmptyUVs;
    const TArray<FProcMeshTangent> EmptyTangents;
    Pickup->PickupMeshComponent->UpdateMeshSection_LinearColor(
        0,
        LiveVertices,
        SourceSection.Normals,
        SourceSection.UV0,
        EmptyUVs,
        EmptyUVs,
        EmptyUVs,
        SourceSection.VertexColors,
        EmptyTangents);

    const FVector LiveRelativeLocation(14.0, -6.0, 19.0);
    const FRotator LiveRelativeRotation(3.0, 117.0, -2.0);
    Pickup->PickupMeshComponent->SetRelativeLocation(LiveRelativeLocation);
    Pickup->PickupMeshComponent->SetRelativeRotation(LiveRelativeRotation);
    Pickup->PickupMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Pickup->MeshBaseRelativeLocation = FVector(14.0, -6.0, 11.0);
    Pickup->RunningTimeSeconds = 9.25f;
    Pickup->bPickupActive = true;
    Pickup->bPickupPaused = true;

    Pickup->RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline::Unreal);

    const FProcMeshSection* LiveSection =
        Pickup->PickupMeshComponent->GetProcMeshSection(0);
    if (TestNotNull(TEXT("The pickup keeps its live procedural section"), LiveSection))
    {
        TestEqual(
            TEXT("The pickup keeps its live vertex count"),
            LiveSection->ProcVertexBuffer.Num(),
            LiveVertices.Num());
        for (int32 VertexIndex = 0; VertexIndex < LiveVertices.Num(); ++VertexIndex)
        {
            TestTrue(
                TEXT("The pickup transition preserves each live vertex"),
                LiveSection->ProcVertexBuffer[VertexIndex].Position.Equals(
                    LiveVertices[VertexIndex],
                    0.01));
        }
    }

    UMaterialInstanceDynamic* UnrealMaterial = Cast<UMaterialInstanceDynamic>(
        Pickup->PickupMeshComponent->GetMaterial(0));
    TestNotNull(TEXT("The pickup receives an Unreal material instance"), UnrealMaterial);
    if (UnrealMaterial)
    {
        TestTrue(TEXT("The pickup replaces its Original material"), UnrealMaterial != OriginalMaterial);
        TestTrue(
            TEXT("The pickup enables the shipped PBR response"),
            FMath::IsNearlyEqual(
                UnrealMaterial->K2_GetScalarParameterValue(TEXT("PreviewPBREnabled")),
                1.0f));
    }
    TestTrue(
        TEXT("The pickup preserves its hover position"),
        Pickup->PickupMeshComponent->GetRelativeLocation().Equals(
            LiveRelativeLocation,
            0.01));
    TestTrue(
        TEXT("The pickup preserves its spin rotation"),
        Pickup->PickupMeshComponent->GetRelativeRotation().Equals(
            LiveRelativeRotation,
            0.01));
    TestEqual(
        TEXT("The pickup preserves mesh collision policy"),
        Pickup->PickupMeshComponent->GetCollisionEnabled(),
        ECollisionEnabled::NoCollision);
    TestTrue(
        TEXT("The pickup preserves its hover clock and presentation state"),
        FMath::IsNearlyEqual(Pickup->RunningTimeSeconds, 9.25f) &&
            Pickup->bPickupActive &&
            Pickup->bPickupPaused);

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionPickupRespawnRulesTest,
    "UnrealRed.Weapon.PickupRespawnRules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPickupRespawnRulesTest::RunTest(const FString& Parameters)
{
    TestEqual(
        TEXT("A positive RFL timer overrides the item class default"),
        ARedFactionWeaponPickupActor::ResolveRetailRespawnTimeSeconds(60, 20, true),
        60);
    TestEqual(
        TEXT("Multiplayer -1 inherits the item class default"),
        ARedFactionWeaponPickupActor::ResolveRetailRespawnTimeSeconds(-1, 45, true),
        45);
    TestEqual(
        TEXT("Single-player -1 remains non-respawning"),
        ARedFactionWeaponPickupActor::ResolveRetailRespawnTimeSeconds(-1, 45, false),
        0);
    TestEqual(
        TEXT("A zero RFL timer remains non-respawning"),
        ARedFactionWeaponPickupActor::ResolveRetailRespawnTimeSeconds(0, 20, true),
        0);
    TestTrue(
        TEXT("Weapons Stay preserves multiplayer weapon pickups"),
        ShouldKeepRetailWeaponPickupVisible(true, true, true));
    TestFalse(
        TEXT("Weapons Stay does not preserve ammo pickups"),
        ShouldKeepRetailWeaponPickupVisible(false, true, true));
    TestFalse(
        TEXT("Weapons Stay is not applied outside multiplayer rules"),
        ShouldKeepRetailWeaponPickupVisible(true, false, true));
    TestTrue(
        TEXT("A consumed non-respawning dynamic drop is destroyed for replication"),
        ShouldDestroyConsumedPickup(true, false));
    TestFalse(
        TEXT("Static imported pickups remain owned by the level-state path"),
        ShouldDestroyConsumedPickup(false, false));
    return TestFalse(
        TEXT("A hypothetical respawning dynamic drop is not destroyed"),
        ShouldDestroyConsumedPickup(true, true));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionPickupReplicatedPresentationTest,
    "UnrealRed.Weapon.PickupReplicatedPresentation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPickupReplicatedPresentationTest::RunTest(const FString& Parameters)
{
    const FReplicatedPickupPresentationDecision ActiveDecision =
        ResolveReplicatedPickupPresentation(true, false, false, 0.0f, 10.0, 20.0);
    TestTrue(TEXT("An active authoritative pickup is visible"), ActiveDecision.bVisible);
    TestFalse(TEXT("An active pickup has no respawn timer"), ActiveDecision.bScheduleRespawn);

    const FReplicatedPickupPresentationDecision PermanentDecision =
        ResolveReplicatedPickupPresentation(false, false, false, 0.0f, 10.0, 20.0);
    TestFalse(TEXT("A permanently consumed pickup remains hidden"), PermanentDecision.bVisible);
    TestFalse(TEXT("Permanent consumption schedules no local respawn"), PermanentDecision.bScheduleRespawn);

    const FReplicatedPickupPresentationDecision RunningDecision =
        ResolveReplicatedPickupPresentation(false, true, false, 20.0f, 100.0, 107.5);
    TestFalse(TEXT("A pending pickup remains hidden before its deadline"), RunningDecision.bVisible);
    TestTrue(TEXT("A pending pickup schedules its remaining presentation delay"), RunningDecision.bScheduleRespawn);
    TestEqual(TEXT("Snapshot age is deducted from the replicated delay"), RunningDecision.RespawnDelaySeconds, 12.5f);

    const FReplicatedPickupPresentationDecision ExpiredDecision =
        ResolveReplicatedPickupPresentation(false, true, false, 5.0f, 100.0, 106.0);
    TestTrue(TEXT("A late observer immediately presents an expired pickup"), ExpiredDecision.bVisible);

    const FReplicatedPickupPresentationDecision PausedDecision =
        ResolveReplicatedPickupPresentation(false, true, true, 5.0f, 100.0, 1000.0);
    TestFalse(TEXT("A paused respawn remains hidden regardless of snapshot age"), PausedDecision.bVisible);
    return TestFalse(TEXT("A paused respawn does not schedule against wall time"), PausedDecision.bScheduleRespawn);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionPickupRespawnSoundAdmissionTest,
    "UnrealRed.Respawn.PickupSoundAdmission",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionPickupRespawnSoundAdmissionTest::RunTest(const FString& Parameters)
{
    TestFalse(
        TEXT("A late joiner's initial active snapshot does not replay event 1"),
        ShouldPresentReplicatedPickupRespawnSound(
            false, true, true, 7, INDEX_NONE, INDEX_NONE));
    TestTrue(
        TEXT("A newly committed inactive-to-active transition presents event 1"),
        ShouldPresentReplicatedPickupRespawnSound(
            true, false, true, 8, 7, INDEX_NONE));
    TestFalse(
        TEXT("Reapplying the same committed revision cannot duplicate event 1"),
        ShouldPresentReplicatedPickupRespawnSound(
            true, false, true, 8, 8, 8));
    return TestFalse(
        TEXT("Ordinary inactive updates do not present the respawn cue"),
        ShouldPresentReplicatedPickupRespawnSound(
            true, true, false, 9, 8, 8));
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAIDroppedPickupTransactionTest,
    "UnrealRed.AI.Alt.DroppedPickupTransaction", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIDroppedPickupTransactionTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("DroppedPickupTransaction requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedPickupWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedPickupWorld()
        {
            if (World) World->EndPlay(EEndPlayReason::Quit);
            if (Instance) Instance->Shutdown();
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!Fixture.World) return false;
    FString Error;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!TestNotNull(TEXT("Pickup world has an install source"), Install) ||
        !TestTrue(TEXT("Pickup uses the actual selected retail table source"), Install->SetRuntimeInstallRootOverride(InstallRoot, Error))) return false;
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    auto* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!Level) return false;
    // The source descriptor is synthetic; the factory, inventory, capsule
    // contact and obstruction query below are the real production paths.
    Level->ImportedLevel.LogicalFileName = TEXT("pickup_transaction_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    TestTrue(TEXT("Synthetic source descriptor satisfies the production readiness contract"), Level->IsImportedLevelReadyForNetworkGameplay());
    auto SpawnEnemy = [&Fixture, Level](const FVector& Location)
    {
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Enemy = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>(Location, FRotator::ZeroRotator, Spawn);
        if (Enemy)
        {
            Enemy->bPreviewEnemy = true;
            Enemy->AIPipeline = ERedFactionAIPipeline::Unreal;
            Enemy->bLifeInitialized = true;
            Enemy->CurrentLife = Enemy->MaximumLife = 100;
            Enemy->PreviewEnemyLevelActor = Level;
            Enemy->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Enemy->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
            Enemy->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
        }
        return Enemy;
    };
    auto SpawnDrop = [Level](const FVector& Location)
    {
        FRedFactionDroppedWeaponPickup Drop;
        Drop.WeaponName = TEXT("12mm handgun");
        Drop.ItemClassName = TEXT("Handgun");
        Drop.PickupCount = 24;
        Drop.SpawnTransform = FTransform(Location);
        auto* Result = Level->SpawnDroppedWeaponPickup(Drop);
        if (Result) Result->DispatchBeginPlay();
        return Result;
    };
    auto* First = SpawnEnemy(FVector(-600, 0, 96));
    auto* Second = SpawnEnemy(FVector(-600, 500, 96));
    auto* Pickup = SpawnDrop(FVector(0, 0, 40));
    if (!First || !Second || !Pickup) return false;
    if (!TestTrue(TEXT("The pickup has begun play and installed its live overlap delegate"),
        Pickup->HasActorBegunPlay())) return false;
    float Gain = 0;
    TestTrue(TEXT("A registered useful dropped weapon is discoverable"), Pickup->TryEvaluateAltAIRecovery(First, Gain));
    Pickup->bWeaponsStay = true;
    TestFalse(TEXT("Recovery cannot consume a weapons-stay placement"), Pickup->TryEvaluateAltAIRecovery(First, Gain));
    Pickup->bWeaponsStay = false;
    Pickup->bRestoresLife = true;
    TestFalse(TEXT("Recovery does not extend to health pickups"), Pickup->TryEvaluateAltAIRecovery(First, Gain));
    Pickup->bRestoresLife = false;
    uint32 FirstToken = 0;
    uint32 SecondToken = 0;
    TestTrue(TEXT("The first eligible owner acquires a lease"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    TestFalse(TEXT("A foreign live claim is excluded before path scoring"), Pickup->TryEvaluateAltAIRecovery(Second, Gain));
    TestFalse(TEXT("A second AI cannot reserve the same live claim"), Pickup->TryReserveForAltAI(Second, 3, SecondToken));
    uint32 Renewed = 0;
    TestTrue(TEXT("The same claimant can renew"), Pickup->TryReserveForAltAI(First, 3, Renewed));
    TestEqual(TEXT("Renewal preserves the movement owner's token"), Renewed, FirstToken);
    TestFalse(TEXT("A valid claim does not permit a distant grant"), Pickup->TryCollectByAltAI(First, FirstToken, Error));
    TestEqual(TEXT("Distant attempts do not mutate inventory"), First->OwnedWeapons.Num(), 0);
    Pickup->AltAIReservationDeadline = Fixture.World->GetTimeSeconds() - 1;
    TestFalse(TEXT("An expired lease cannot collect"), Pickup->IsReservedByAltAI(First, FirstToken));
    TestTrue(TEXT("Expiry permits a different claimant"), Pickup->TryReserveForAltAI(Second, 3, SecondToken));
    TestNotEqual(TEXT("Replacement ownership gets a new token"), SecondToken, FirstToken);
    Pickup->ReleaseAltAIReservation(First, FirstToken);
    TestTrue(TEXT("A stale release cannot cancel a replacement owner"), Pickup->IsReservedByAltAI(Second, SecondToken));
    Pickup->ReleaseAltAIReservation(Second, SecondToken);
    TestTrue(TEXT("An explicitly released pickup is available again"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    Level->AppliedImportedLevelDescriptor.Generation = 2;
    TestFalse(TEXT("Level generation change revokes collection intent"), Pickup->IsReservedByAltAI(First, FirstToken));
    TestTrue(TEXT("Fresh intent can bind the current registered generation"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    ++Pickup->PickupCount;
    TestFalse(TEXT("Changed payload cannot be collected with the observed token"), Pickup->IsReservedByAltAI(First, FirstToken));
    --Pickup->PickupCount;
    Pickup->ReleaseAltAIReservation(First, FirstToken);
    TestTrue(TEXT("The unchanged payload can be observed again"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    Pickup->SetPickupPaused(true);
    TestFalse(TEXT("Pause revokes an active claim"), Pickup->IsReservedByAltAI(First, FirstToken));
    TestFalse(TEXT("Paused pickups cannot be discovered"), Pickup->TryEvaluateAltAIRecovery(First, Gain));
    Pickup->SetPickupPaused(false);
    TestTrue(TEXT("Mover-gate fixture owns a current reservation"),Pickup->TryReserveForAltAI(First,3,FirstToken));
    Pickup->SetMoverPickupEnabled(false);
    TestFalse(TEXT("Mover gate invalidates an outstanding AI lease"),Pickup->IsReservedByAltAI(First,FirstToken));
    TestFalse(TEXT("Mover-disabled items cannot be discovered for AI recovery"),Pickup->TryEvaluateAltAIRecovery(First,Gain));
    Pickup->SetMoverPickupEnabled(true);
    First->AIPipeline = ERedFactionAIPipeline::Original;
    TestFalse(TEXT("Original cannot claim a dropped weapon"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    First->AIPipeline = ERedFactionAIPipeline::Unreal;
    First->bPreviewEnemyHasOriginalSourceEntity = true;
    TestFalse(TEXT("Authored mission enemies cannot claim drops"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    First->bPreviewEnemyHasOriginalSourceEntity = false;
    First->SetRole(ROLE_SimulatedProxy);
    TestFalse(TEXT("A proxy cannot claim authoritative inventory"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    First->SetRole(ROLE_Authority);
    auto* Unregistered = Fixture.World->SpawnActor<ARedFactionWeaponPickupActor>();
    Unregistered->SetOwner(Level);
    Unregistered->ConfigureDroppedWeaponPickup(TEXT("12mm handgun"), TEXT("Handgun"), FString(), 24, false);
    TestFalse(TEXT("An owner pointer without current-level registry membership is insufficient"), Unregistered->TryEvaluateAltAIRecovery(First, Gain));
    Unregistered->Destroy();

    TestTrue(TEXT("The collision fixture owns a valid claim"), Pickup->TryReserveForAltAI(First, 3, FirstToken));
    AActor* WallActor = Fixture.World->SpawnActor<AActor>();
    UBoxComponent* Wall = NewObject<UBoxComponent>(WallActor);
    WallActor->SetRootComponent(Wall);
    Wall->SetBoxExtent(FVector(5, 150, 150));
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
    Wall->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Wall->RegisterComponent();
    WallActor->SetActorLocation(FVector(40, 0, 100));
    First->SetActorLocation(FVector(80, 0, 96));
    TestFalse(TEXT("Real capsule contact through a blocking wall cannot collect"), Pickup->TryCollectByAltAI(First, FirstToken, Error));
    TestTrue(TEXT("Blocked contact leaves the dropped weapon active"), Pickup->IsPickupActive());
    TestEqual(TEXT("Blocked contact preserves inventory"), First->OwnedWeapons.Num(), 0);
    WallActor->Destroy();
    TestTrue(TEXT("The unobstructed capsule and pickup sphere really contact"), Pickup->HasPhysicalAltAICollectionContact(First));
    // Dispatch the same bound component-overlap ingress as the live world;
    // receipt itself still rechecks physical contact and current ownership.
    Pickup->PickupSphereComponent->OnComponentBeginOverlap.Broadcast(Pickup->PickupSphereComponent,
        First, First->GetCapsuleComponent(), 0, false, FHitResult());
    TestTrue(TEXT("Authorized contact grants the real retail weapon"), First->FindOwnedWeaponIndexByName(TEXT("12mm handgun")) != INDEX_NONE);
    TestFalse(TEXT("The consumed drop is no longer registered as live"), Level->IsCurrentDroppedWeaponPickup(Pickup));
    TestFalse(TEXT("The consumed token cannot grant again"), Pickup->TryCollectByAltAI(First, FirstToken, Error));
    TestEqual(TEXT("Repeated contact cannot duplicate the grant"), First->OwnedWeapons.Num(), 1);
    TestEqual(TEXT("AI recovery never applies player autoswitch"), First->EquippedWeaponIndex, INDEX_NONE);

    auto* Player = SpawnEnemy(FVector(1400, 0, 96));
    auto* PlayerController = Fixture.World->SpawnActor<APlayerController>();
    if (!Player || !PlayerController) return false;
    Player->bPreviewEnemy = false;
    PlayerController->Possess(Player);
    Player->SetPlayerState(Fixture.World->SpawnActor<APlayerState>());
    TestTrue(TEXT("Player preemption fixture is actually player-controlled"), Player->IsPlayerControlled());
    TestTrue(TEXT("Player has an existing weapon before pickup"), Player->AcquireWeaponInternal(TEXT("Assault Rifle"), FString(), FString(), 42, false, false, Error));
    Player->EquippedWeaponIndex = Player->FindOwnedWeaponIndexByName(TEXT("Assault Rifle"));
    Player->EquippedWeaponName = TEXT("Assault Rifle");
    Player->bRetailAutoswitchWeapons = false;
    auto* PlayerPickup = SpawnDrop(FVector(1000, 0, 40));
    if (!PlayerPickup) return false;
    TestTrue(TEXT("AI can reserve a second drop before player contact"), PlayerPickup->TryReserveForAltAI(Second, 3, SecondToken));
    Player->SetActorLocation(FVector(1000, 0, 96));
    PlayerPickup->PickupSphereComponent->OnComponentBeginOverlap.Broadcast(PlayerPickup->PickupSphereComponent,
        Player, Player->GetCapsuleComponent(), 0, false, FHitResult());
    TestTrue(TEXT("A player bypasses the AI reservation and receives its pickup"), Player->FindOwnedWeaponIndexByName(TEXT("12mm handgun")) != INDEX_NONE);
    TestFalse(TEXT("Player consumption invalidates the AI token"), PlayerPickup->IsReservedByAltAI(Second, SecondToken));
    TestEqual(TEXT("Player consumption does not grant the AI inventory"), Second->OwnedWeapons.Num(), 0);
    auto* Retained = SpawnDrop(FVector(2000, 0, 40));
    if (!Retained) return false;
    TestTrue(TEXT("A retained actor can hold intent before EndPlay"), Retained->TryReserveForAltAI(Second, 3, SecondToken));
    Retained->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    TestFalse(TEXT("EndPlay clears a retained pickup's lease"), Retained->IsReservedByAltAI(Second, SecondToken));
    TestFalse(TEXT("A streamed-out pickup shell cannot be rediscovered"), Retained->TryEvaluateAltAIRecovery(Second, Gain));
    return !HasAnyErrors();
}
#endif

ARedFactionWeaponPickupActor::ARedFactionWeaponPickupActor()
{
    PrimaryActorTick.bCanEverTick = true;

    PickupSphereComponent = CreateDefaultSubobject<USphereComponent>(TEXT("PickupSphere"));
    SetRootComponent(PickupSphereComponent);
    PickupSphereComponent->InitSphereRadius(56.0f);
    PickupSphereComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    PickupSphereComponent->SetCollisionObjectType(ECC_WorldDynamic);
    PickupSphereComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
    PickupSphereComponent->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    PickupSphereComponent->SetGenerateOverlapEvents(true);

    PickupMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("PickupMesh"));
    PickupMeshComponent->SetupAttachment(PickupSphereComponent);
    PickupMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PickupMeshComponent->SetGenerateOverlapEvents(false);
    PickupMeshComponent->SetMobility(EComponentMobility::Movable);
    PickupMeshComponent->SetCastShadow(true);
    PickupMeshComponent->SetRelativeRotation(FRotator(0.0f, 180.0f, 0.0f));
}

int32 ARedFactionWeaponPickupActor::ResolveRetailRespawnTimeSeconds(
    const int32 LevelRespawnTimeSeconds,
    const int32 ItemClassRespawnTimeSeconds,
    const bool bMultiplayerLevel)
{
    if (LevelRespawnTimeSeconds > 0)
    {
        return LevelRespawnTimeSeconds;
    }

    if (LevelRespawnTimeSeconds == -1 && bMultiplayerLevel)
    {
        return FMath::Max(ItemClassRespawnTimeSeconds, 0);
    }

    return 0;
}

void ARedFactionWeaponPickupActor::ForgetWeaponsStayConsumer(ARedFactionBrowserCharacter* BrowserCharacter)
{
    const FString ConsumerPrefix = ResolveWeaponsStayConsumerPrefix(BrowserCharacter);
    bool bRemovedConsumer = false;
    if (!ConsumerPrefix.IsEmpty())
    {
        for (auto ConsumerIterator = WeaponsStayConsumers.CreateIterator(); ConsumerIterator; ++ConsumerIterator)
        {
            if (ConsumerIterator->StartsWith(ConsumerPrefix, ESearchCase::CaseSensitive))
            {
                ConsumerIterator.RemoveCurrent();
                bRemovedConsumer = true;
            }
        }
    }
    if (bRemovedConsumer)
    {
        if (ARedFactionImportedLevelActor* LevelActor =
                Cast<ARedFactionImportedLevelActor>(GetOwner()))
        {
            LevelActor->CommitDecodedPickupState(this);
        }
    }
}

void ARedFactionWeaponPickupActor::AdvanceNativeItemInstanceRevision()
{
    if (++NativeItemInstanceRevision == 0) ++NativeItemInstanceRevision;
}

bool ARedFactionWeaponPickupActor::ConfigureDecodedNativeItemPickup(const FRedFactionOriginalItemSnapshot& Snapshot,
    const int32 DefinitionIndex, const int32 RawQuantity, const int32 RespawnMilliseconds,
    const bool bMultiplayerTableRules, const bool bInWeaponsStay, FString& OutError)
{
    const auto Held = Snapshot;
    auto* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    const TWeakObjectPtr<ARedFactionImportedLevelActor> OwnerLevel(Level);
    const int64 Generation = IsValid(Level) ? Level->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 Publication = IsValid(Level) ? Level->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const uint64 EntryRevision = NativeItemInstanceRevision;
    if (IsActorInitialized() || !Held.IsValid() || DefinitionIndex < 0 ||
        static_cast<size_t>(DefinitionIndex) >= Held->Rows.size() || !IsValid(Level) ||
        !Level->IsImportedRuntimeGeometryPublished() || !IsRedFactionOriginalItemSnapshotCurrent(this, Held) ||
        !OwnerLevel.IsValid() || GetOwner() != OwnerLevel.Get() || NativeItemInstanceRevision != EntryRevision ||
        OwnerLevel->GetImportedLevelGeneration() != Generation || OwnerLevel->GetImportedRuntimeGeometryPublicationEpoch() != Publication)
    { OutError = TEXT("Native item construction requires its exact retained definition/source and live Level."); return false; }
    const auto Row = Held->Rows[static_cast<size_t>(DefinitionIndex)];
    if (Row.ModelKind != 1)
    { OutError = TEXT("Native item creation does not yet represent this non-static model provider."); return false; }
    AdvanceNativeItemInstanceRevision();
    const uint64 Revision = NativeItemInstanceRevision;
    if (PickupSphereComponent)
    {
        PickupSphereComponent->SetGenerateOverlapEvents(false);
        PickupSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    FRedFactionMeshAsset Model;
    const FString RawName = RedFactionNativeItemBytesToString(Row.MeshFilename);
    if (!URedFactionImportLibrary::LoadVirtualMeshExact(this, RawName, Model, OutError)) return false;
    if (NativeItemInstanceRevision != Revision || !OwnerLevel.IsValid() || GetOwner() != OwnerLevel.Get() ||
        OwnerLevel->GetImportedLevelGeneration() != Generation || OwnerLevel->GetImportedRuntimeGeometryPublicationEpoch() != Publication ||
        !OwnerLevel->IsImportedRuntimeGeometryPublished() || !IsRedFactionOriginalItemSnapshotCurrent(this, Held) ||
        NativeItemInstanceRevision != Revision || !OwnerLevel.IsValid() || GetOwner() != OwnerLevel.Get() ||
        OwnerLevel->GetImportedLevelGeneration() != Generation || OwnerLevel->GetImportedRuntimeGeometryPublicationEpoch() != Publication ||
        bPickupRuntimeEndedPlay || IsActorBeingDestroyed() || IsActorInitialized() || Model.bAnimatedSource || !Model.ContainerTypeName.Equals(TEXT("v3m_static"), ESearchCase::CaseSensitive))
    { OutError = TEXT("Native item creation source/lifetime changed during exact model loading."); return false; }
    NativeItemSnapshot = Held;
    NativeItemDefinitionIndex = DefinitionIndex;
    NativeItemQuantity = RawQuantity;
    NativeItemRespawnMilliseconds = RespawnMilliseconds;
    NativeItemScriptName.Reset();
    NativeItemTeam = 0;
    NativeRespawnDeadline = -1;
    NativeReceiptContinuation.Reset();
    bDecodedSelectedWeaponDrop = false;
    DecodedItemFlags = Row.Flags & 1u;
    const std::vector<RedFactionNativeItems::FRow> OneRow{Row};
    if (RedFactionNativeItems::FindClass(OneRow, "flag_red") == 0) DecodedItemFlags |= 0x220u;
    else if (RedFactionNativeItems::FindClass(OneRow, "flag_blue") == 0) DecodedItemFlags |= 0x240u;
    else if (RedFactionNativeItems::FindClass(OneRow, "base_red") == 0) DecodedItemFlags |= 0x80u;
    else if (RedFactionNativeItems::FindClass(OneRow, "base_blue") == 0) DecodedItemFlags |= 0x100u;
    DecodedDropLogicalModel = MakeShared<FRedFactionMeshAsset, ESPMode::ThreadSafe>(MoveTemp(Model));
    DecodedDropExpectedSource = MakeShared<FRedFactionVirtualFileSourceIdentity>(Held->Binding.SourceIdentity);
    DecodedDropLevelGeneration = Generation;
    DecodedDropPublicationEpoch = Publication;
    bDecodedDropPositionFinalized = true;
    bDecodedDropPublicationPending = GetNetMode() != NM_Client;
    ItemClassName = RedFactionNativeItemBytesToString(Row.ClassName);
    WeaponName = RedFactionNativeItemBytesToString(Row.GivesWeaponIndex != INDEX_NONE ? Row.GivesWeapon : Row.AmmoFor);
    MeshFileName = RawName; //Keep authored bytes for every exact reload.
    PickupCount = FMath::Max(RawQuantity, 1); //Explicit compatibility projection.
    RespawnTimeSeconds = RespawnMilliseconds / 1000;
    bRespawns = RespawnMilliseconds > 0;
    bWeaponPickup = Row.GivesWeaponIndex >= 0;
    bRestoresLife = Row.Handler == RedFactionNativeItems::EHandler::Health;
    bRepairsArmor = Row.Handler == RedFactionNativeItems::EHandler::SuitRepair || Row.Handler == RedFactionNativeItems::EHandler::MinerEnvirosuit;
    bMultiplayerRules = bMultiplayerTableRules;
    bWeaponsStay = bInWeaponsStay;
    bSpinAndHover = bMultiplayerTableRules && (Row.Flags & 2u) != 0;
    bDynamicDroppedPickup = false;
    if (PickupMeshComponent) PickupMeshComponent->SetRelativeTransform(FTransform::Identity);
    OutError.Reset();
    return true;
}

void ARedFactionWeaponPickupActor::ConfigureDecodedNativeAuthoredItem(const int32 SourceIndex, const int64 SourceUid,
    const FString& ScriptName, const int32 RawTeamId)
{
    AdvanceNativeItemInstanceRevision();
    NativeItemScriptName = ScriptName;
    NativeItemTeam = static_cast<uint8>(static_cast<uint32>(RawTeamId) & 0xffu);
    DecodedItemFlags |= 0x10u;
    ConfigureImportedPickup(SourceIndex, SourceUid);
}

bool ARedFactionWeaponPickupActor::CaptureDecodedNativeItemPickup(FRedFactionNativeItemPickupRequest& OutRequest, FString& OutError) const
{
    OutRequest = FRedFactionNativeItemPickupRequest();
    const auto Snapshot = NativeItemSnapshot;
    const uint64 Revision = NativeItemInstanceRevision;
    auto* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (!Snapshot.IsValid() || NativeItemDefinitionIndex < 0 || static_cast<size_t>(NativeItemDefinitionIndex) >= Snapshot->Rows.size() ||
        !IsValid(Level) || bPickupRuntimeEndedPlay || IsActorBeingDestroyed() || !HasActorBegunPlay() ||
        !bPickupActive || bPickupPaused || bDecodedDropPublicationPending || !IsMoverPickupEnabled() ||
        !IsRedFactionOriginalItemSnapshotCurrent(const_cast<ARedFactionWeaponPickupActor*>(this), Snapshot))
    { OutError = TEXT("The native item instance/source is unavailable for contact receipt."); return false; }
    OutRequest.Resources = Snapshot;
    OutRequest.Level = Level;
    OutRequest.DefinitionIndex = NativeItemDefinitionIndex;
    OutRequest.Quantity = NativeItemQuantity;
    OutRequest.RespawnMilliseconds = NativeItemRespawnMilliseconds;
    OutRequest.Flags = DecodedItemFlags;
    OutRequest.InstanceRevision = Revision;
    OutRequest.ObjectToken = GetUniqueID();
    OutRequest.LevelGeneration = DecodedDropLevelGeneration;
    OutRequest.PublicationEpoch = DecodedDropPublicationEpoch;
    OutRequest.WorldPosition = GetActorLocation();
    OutRequest.ScriptName = NativeItemScriptName;
    OutRequest.Team = NativeItemTeam;
    OutRequest.bMultiplayerTableRules = bMultiplayerRules;
    OutRequest.bWeaponsStay = bWeaponsStay;
    if (!IsDecodedNativeItemPickupCurrent(OutRequest))
    { OutError = TEXT("The native item contact lease changed during capture."); return false; }
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponPickupActor::IsDecodedNativeItemPickupInstanceCurrent(const FRedFactionNativeItemPickupRequest& Request) const
{
    const auto* Level = Request.Level.Get();
    const auto* World = GetWorld();
    if (Request.InstanceRevision == 0 || NativeItemInstanceRevision != Request.InstanceRevision ||
        Request.ObjectToken != GetUniqueID() || NativeItemSnapshot.Get() != Request.Resources.Get() ||
        NativeItemDefinitionIndex != Request.DefinitionIndex || NativeItemQuantity != Request.Quantity ||
        NativeItemRespawnMilliseconds != Request.RespawnMilliseconds || DecodedItemFlags != Request.Flags ||
        NativeItemScriptName != Request.ScriptName || NativeItemTeam != Request.Team || bMultiplayerRules != Request.bMultiplayerTableRules ||
        bWeaponsStay != Request.bWeaponsStay || bPickupRuntimeEndedPlay || IsActorBeingDestroyed() || !HasActorBegunPlay() ||
        !bPickupActive || bPickupPaused || bDecodedDropPublicationPending || !IsMoverPickupEnabled() ||
        !IsValid(World) || World->bIsTearingDown || !IsValid(Level) || GetOwner() != Level || World != Level->GetWorld() ||
        Level->GetImportedLevelGeneration() != Request.LevelGeneration ||
        Level->GetImportedRuntimeGeometryPublicationEpoch() != Request.PublicationEpoch ||
        !Level->IsImportedRuntimeGeometryPublished() || !GetActorLocation().Equals(Request.WorldPosition, 0.0)) return false;
    return bDecodedSelectedWeaponDrop ? Level->IsCurrentDroppedWeaponPickup(this) : Level->IsCurrentNativeImportedPickup(this);
}

bool ARedFactionWeaponPickupActor::IsDecodedNativeItemPickupCurrent(const FRedFactionNativeItemPickupRequest& Request) const
{
    return IsDecodedNativeItemPickupInstanceCurrent(Request) &&
        IsRedFactionOriginalItemSnapshotCurrent(const_cast<ARedFactionWeaponPickupActor*>(this), Request.Resources) &&
        IsDecodedNativeItemPickupInstanceCurrent(Request);
}

bool ARedFactionWeaponPickupActor::TryCollectByDecodedNativeAI(ARedFactionBrowserCharacter* Character, FString& OutError)
{
    if (GetNetMode() == NM_Client || bPickupReceiptInProgress || !IsValid(Character) ||
        Character->GetWorld() != GetWorld()) return false;
    TGuardValue<bool> Guard(bPickupReceiptInProgress, true);
    //A post-grant provider failure remains at its native frontier. In
    //particular another contact must not turn a new railgun into an ammo grant.
    const auto Previous = NativeReceiptContinuation;
    if (Previous.IsValid() && Previous->Stage == FRedFactionNativeItemReceiptContinuation::EStage::TerminalPrefix)
    { OutError = Previous->Diagnostic; return false; }
    const auto Result = Character->ApplyDecodedNativeItemPickup(this);
    const auto Request = Result.ReceiptItem;
    OutError = Result.Diagnostic;
    if (!Result.bNativeReturnKnown || Result.NativeReturn != 0)
    {
        if (!OutError.IsEmpty() && OutError != LastNativePickupDiagnostic)
        {
            LastNativePickupDiagnostic = OutError;
            UE_LOG(LogRedFactionWeaponPickup, Warning, TEXT("Native item %s receipt is incomplete: %s"), *GetName(), *OutError);
        }
        return false;
    }
    if (!IsDecodedNativeItemPickupCurrent(Request))
    { OutError = TEXT("The accepted native item changed before its retirement phase."); return false; }
    auto Accepted = MakeShared<FRedFactionNativeItemReceiptContinuation>();
    Accepted->Stage = FRedFactionNativeItemReceiptContinuation::EStage::TerminalPrefix;
    Accepted->Item = Request;
    Accepted->Recipient = Character;
    Accepted->Diagnostic = TEXT("The accepted native item is awaiting its retirement phase.");
    if (NativeReceiptContinuation.Get() != Previous.Get())
    { OutError = TEXT("A newer native receipt continuation superseded this acceptance."); return false; }
    NativeReceiptContinuation = Accepted;
    FString RetirementError;
    FinishDecodedNativeItemPickup(Request, RetirementError);
    if (!RetirementError.IsEmpty())
    {
        Accepted->Diagnostic = RetirementError;
        OutError = RetirementError;
        return false;
    }
    //Timer-zero items intentionally stay present, permitting a later contact.
    //A missing presentation provider does not undo a known accepted receipt.
    if (NativeReceiptContinuation.Get() == &Accepted.Get()) NativeReceiptContinuation.Reset();
    if (!Result.bRecoveryAvailable && OutError.IsEmpty()) OutError = TEXT("Native pickup recovery is incomplete after acceptance.");
    return true;
}

void ARedFactionWeaponPickupActor::FinishDecodedNativeItemPickup(const FRedFactionNativeItemPickupRequest& Request, FString& OutError)
{
    if (!IsDecodedNativeItemPickupCurrent(Request))
    { OutError = TEXT("The accepted item lifetime changed before native retirement."); return; }
    const auto Snapshot = Request.Resources;
    const auto Row = Snapshot->Rows[static_cast<size_t>(Request.DefinitionIndex)];
    const bool bMP = GetNetMode() != NM_Standalone;
    int32 ShoulderID = INDEX_NONE;
    for (size_t Index = 0; Index < Snapshot->Binding.WeaponNames.size(); ++Index)
    {
        //Query is ASCII; byte projection preserves the native name without trim.
        if (RedFactionNativeItemBytesToString(Snapshot->Binding.WeaponNames[Index]).Equals(TEXT("shoulder_cannon"), ESearchCase::IgnoreCase))
        { ShoulderID = static_cast<int32>(Index); break; }
    }
    const bool bKeepWeaponsStay = bMP && Request.RespawnMilliseconds > 0 &&
        Row.GivesWeaponIndex != INDEX_NONE && Row.GivesWeaponIndex != ShoulderID && Request.bWeaponsStay && (Request.Flags & 8u) == 0;
    const bool bDelete = Request.RespawnMilliseconds < 0 || (Request.RespawnMilliseconds > 0 && bMP && (Request.Flags & 8u) != 0);
    int32 Now = 0;
    if (Request.RespawnMilliseconds > 0 && !bKeepWeaponsStay && !bDelete)
    {
        const auto* Clock = URedFactionBurnWorldSubsystem::Find(this);
        if (!Clock || !Clock->GetNativeSimulationMilliseconds(Now) || !FRedFactionNativeDeadline::IsValidNow(Now) ||
            !IsDecodedNativeItemPickupCurrent(Request))
        { OutError = TEXT("Native item acceptance committed before an unavailable respawn clock."); return; }
    }
    AdvanceNativeItemInstanceRevision();
    const uint64 RetiredRevision = NativeItemInstanceRevision;
    bool bDeleteAfterSound = false;
    if (bDelete)
    {
        SetPickupPresentationActive(false);
        bDeleteAfterSound = true;
    }
    else if (Request.RespawnMilliseconds > 0 && !bKeepWeaponsStay)
    {
        NativeRespawnDeadline = FRedFactionNativeDeadline::Arm(Now, Request.RespawnMilliseconds);
        bRespawnPending = true;
        bRespawnTimerPaused = false;
        SetPickupPresentationActive(false);
    }
    //4738F0 runs after retirement, including for an NPC. Registration-1
    //selects exact0/12; a later positive-event PCM failure never selects fallback.
    OutError.Reset();
    const bool bExpectedActive = bPickupActive;
    const bool bExpectedPending = bRespawnPending;
    const auto OwnsRetiredActor = [this, &Snapshot, RetiredRevision]()
    {
        return !bPickupRuntimeEndedPlay && !IsActorBeingDestroyed() && NativeItemInstanceRevision == RetiredRevision &&
            NativeItemSnapshot.Get() == Snapshot.Get();
    };
    const auto SameRetiredInstance = [this, &Request, &Snapshot, &OwnsRetiredActor, bExpectedActive, bExpectedPending]()
    {
        const auto Local = [&]()
        {
            const auto* Level = Request.Level.Get();
            return OwnsRetiredActor() && IsValid(Level) && GetOwner() == Level && GetWorld() == Level->GetWorld() &&
                bPickupActive == bExpectedActive && bRespawnPending == bExpectedPending &&
                GetActorLocation().Equals(Request.WorldPosition, 0.0) &&
                Level->IsImportedRuntimeGeometryPublished() && Level->GetImportedLevelGeneration() == Request.LevelGeneration &&
                Level->GetImportedRuntimeGeometryPublicationEpoch() == Request.PublicationEpoch &&
                DecodedDropLevelGeneration == Request.LevelGeneration && DecodedDropPublicationEpoch == Request.PublicationEpoch;
        };
        return Local() && IsRedFactionOriginalItemSnapshotCurrent(this, Snapshot) && Local();
    };
    if (OwnsRetiredActor())
    {
        FRedFactionEntitySpeechResourceSnapshot Registered;
        int32 LogicalEvent = INDEX_NONE, NativeFallback = INDEX_NONE;
        FString SoundError;
        const bool bSelected = SameRetiredInstance() && CaptureRedFactionNativeItemPickupSound(
            this, Snapshot, Request.DefinitionIndex, Registered, LogicalEvent, NativeFallback, SoundError);
        const bool bPlayed = bSelected && SameRetiredInstance() &&
            FRedFactionGlobalSoundRuntime::PlayPositionedRegisteredEventFromSource(
                this, Registered, LogicalEvent, Request.WorldPosition, SoundError, SameRetiredInstance);
        if (!bPlayed)
        {
            if (SoundError.IsEmpty()) SoundError = TEXT("The accepted item presentation lifetime was superseded.");
            UE_LOG(LogRedFactionWeaponPickup, Warning, TEXT("Native item accepted; registered pickup sound logical=%d default_global=%d is unavailable: %s"),
                LogicalEvent, NativeFallback, *SoundError);
        }
    }
    //The overlay is the explicit LAN presentation transport. Publish its
    //tombstone/respawn after sound, before deleting an authored authority actor.
    if (OwnsRetiredActor())
    {
        if (auto* Level = Request.Level.Get()) Level->CommitDecodedPickupState(this);
        if (bDeleteAfterSound && OwnsRetiredActor()) Destroy();
    }
}

void ARedFactionWeaponPickupActor::UpdateDecodedNativeItemRespawn()
{
    if (!NativeItemSnapshot.IsValid() || GetNetMode() == NM_Client || bPickupRuntimeEndedPlay ||
        IsActorBeingDestroyed() || bPickupPaused || !bRespawnPending || !FRedFactionNativeDeadline::IsArmed(NativeRespawnDeadline)) return;
    const auto Snapshot = NativeItemSnapshot;
    const uint64 Revision = NativeItemInstanceRevision;
    auto* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    int32 Now = 0;
    const auto* Clock = URedFactionBurnWorldSubsystem::Find(this);
    if (!IsValid(Level) || !Level->IsCurrentNativeImportedPickup(this) || !Clock ||
        !Clock->GetNativeSimulationMilliseconds(Now) || !FRedFactionNativeDeadline::IsValidNow(Now) ||
        !FRedFactionNativeDeadline::Elapsed(Now, NativeRespawnDeadline) ||
        !IsRedFactionOriginalItemSnapshotCurrent(this, Snapshot) || NativeItemInstanceRevision != Revision) return;
    AdvanceNativeItemInstanceRevision();
    const uint64 RespawnRevision = NativeItemInstanceRevision;
    bDecodedDropPublicationPending = true;
    NativeRespawnDeadline = -1;
    bRespawnPending = false;
    bRespawnTimerPaused = false;
    NativeReceiptContinuation.Reset();
    RunningTimeSeconds = 0.0f;
    SetPickupPresentationActive(true);
    if (Level->IsCurrentNativeImportedPickup(this)) Level->CommitDecodedPickupState(this);
    if (NativeItemInstanceRevision != RespawnRevision || NativeItemSnapshot.Get() != Snapshot.Get() ||
        !Level->IsCurrentNativeImportedPickup(this)) return;
    PresentPickupRespawnSound();
    if (NativeItemInstanceRevision == RespawnRevision) QueueDecodedDropPublication();
}

void ARedFactionWeaponPickupActor::ConfigureImportedPickup(
    const int32 InSourceItemIndex,
    const int64 InSourceItemUid)
{
    InvalidateAltAIReservation();
    SourceItemIndex = InSourceItemIndex;
    SourceItemUid = InSourceItemUid;
}

void ARedFactionWeaponPickupActor::ConfigureDroppedWeaponPickup(
    const FString& InWeaponName,
    const FString& InItemClassName,
    const FString& InMeshFileName,
    const int32 InPickupCount,
    const bool bInMultiplayerRules)
{
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(DecodedDropPublicationTimerHandle);
    AdvanceNativeItemInstanceRevision();
    NativeItemSnapshot.Reset();
    NativeReceiptContinuation.Reset();
    NativeItemDefinitionIndex = INDEX_NONE;
    NativeRespawnDeadline = -1;
    bDecodedSelectedWeaponDrop = false;
    DecodedItemFlags = 0;
    DecodedDropLogicalModel.Reset();
    DecodedDropExpectedSource.Reset();
    bDecodedDropPublicationPending = false;
    bDecodedDropPositionFinalized = false;
    InvalidateAltAIReservation();
    WeaponName = InWeaponName;
    ItemClassName = InItemClassName;
    MeshFileName = InMeshFileName;
    PickupCount = FMath::Max(InPickupCount, 1);
    bWeaponPickup = true;
    bMultiplayerRules = bInMultiplayerRules;
    bRespawns = false;
    bSpinAndHover = false;
    bDynamicDroppedPickup = true;
    SourceItemIndex = INDEX_NONE;
    SourceItemUid = 0;

    // Deferred construction has not registered actor networking yet. The
    // PostInitializeComponents hook enables replication after initialization;
    // live reconfiguration must use SetReplicates to notify the net driver.
    if (IsActorInitialized())
    {
        SetReplicates(true);
    }
    SetReplicateMovement(false);
    bAlwaysRelevant = true;
}

bool ARedFactionWeaponPickupActor::ConfigureDecodedSelectedWeaponPickup(
    const FRedFactionDroppedWeaponPickup& Descriptor,
    TSharedPtr<const FRedFactionMeshAsset, ESPMode::ThreadSafe> LogicalModel,
    FString& OutError)
{
    auto* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner());
    const TWeakObjectPtr<ARedFactionImportedLevelActor> EntryLevel(LevelActor);
    const int64 Generation = IsValid(LevelActor) ? LevelActor->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 Epoch = IsValid(LevelActor) ? LevelActor->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const uint64 EntryRevision = NativeItemInstanceRevision;
    const UGameInstance* Instance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const URedFactionInstallSubsystem* Install = Instance
        ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    if (!HasAuthority() || IsActorInitialized() || !Descriptor.IsValid() ||
        !IsValid(LevelActor) || (Descriptor.NativeConstructorFlags & ~1u) != 0 ||
        !Descriptor.NativeExpectedSource.IsValid() || !Descriptor.NativeExpectedSource->IsValid() ||
        !Descriptor.NativeItems.IsValid() || Descriptor.NativeItemDefinitionIndex < 0 ||
        static_cast<size_t>(Descriptor.NativeItemDefinitionIndex) >= Descriptor.NativeItems->Rows.size() ||
        !Descriptor.NativeItems->Binding.SourceIdentity.Matches(*Descriptor.NativeExpectedSource) ||
        !IsRedFactionOriginalItemSnapshotCurrent(this, Descriptor.NativeItems) ||
        Descriptor.NativeItems->Rows[static_cast<size_t>(Descriptor.NativeItemDefinitionIndex)].ModelKind != 1 ||
        !Install || Descriptor.NativeExpectedSource->SubsystemIdentity != reinterpret_cast<UPTRINT>(Install) ||
        Descriptor.NativeExpectedSource->Generation != Install->GetVirtualFileSourceGeneration() ||
        !LogicalModel.IsValid() || LogicalModel->bAnimatedSource ||
        !LogicalModel->ContainerTypeName.Equals(TEXT("v3m_static"), ESearchCase::IgnoreCase) ||
        !EntryLevel.IsValid() || GetOwner() != EntryLevel.Get() || NativeItemInstanceRevision != EntryRevision ||
        EntryLevel->GetImportedLevelGeneration() != Generation || EntryLevel->GetImportedRuntimeGeometryPublicationEpoch() != Epoch ||
        !EntryLevel->IsImportedRuntimeGeometryPublished() || IsActorInitialized() || IsActorBeingDestroyed())
    {
        OutError = TEXT("Decoded selected pickup construction requires an exact loaded static V3M and live level owner.");
        return false;
    }
    InvalidateAltAIReservation();
    AdvanceNativeItemInstanceRevision();
    NativeItemSnapshot = Descriptor.NativeItems;
    NativeItemDefinitionIndex = Descriptor.NativeItemDefinitionIndex;
    NativeItemQuantity = Descriptor.PickupCount;
    NativeItemRespawnMilliseconds = -1;
    NativeRespawnDeadline = -1;
    NativeItemScriptName.Reset();
    NativeItemTeam = 0;
    NativeReceiptContinuation.Reset();
    WeaponName = Descriptor.WeaponName;
    ItemClassName = Descriptor.ItemClassName;
    MeshFileName = Descriptor.MeshFileName;
    PickupCount = Descriptor.PickupCount;
    bWeaponPickup = true;
    bMultiplayerRules = Descriptor.bMultiplayerRules;
    bRespawns = false;
    bSpinAndHover = false;
    bWeaponsStay = false;
    bDynamicDroppedPickup = false;
    bDecodedSelectedWeaponDrop = true;
    // 473280 initializes zero, then carries the item definition's no_pickup
    // bit1. The separate 439220 caller sets dropped bit8 after construction.
    DecodedItemFlags = Descriptor.NativeConstructorFlags;
    DecodedDropLogicalModel = MoveTemp(LogicalModel);
    DecodedDropExpectedSource = Descriptor.NativeExpectedSource;
    bDecodedDropPublicationPending = true;
    bDecodedDropPositionFinalized = false;
    DecodedDropLevelGeneration = Generation;
    DecodedDropPublicationEpoch = Epoch;
    SourceItemIndex = INDEX_NONE;
    SourceItemUid = 0;
    SetReplicateMovement(false);
    bAlwaysRelevant = true;
    // UE can deliver component contact during FinishSpawning/BeginPlay. RF's
    // item constructor and final placement complete before its next world tick.
    if (PickupSphereComponent)
    {
        PickupSphereComponent->SetGenerateOverlapEvents(false);
        PickupSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    // The decoded frame already carries the RF item orientation. Compatibility
    // pickups' constructor-only 180-degree display adjustment does not apply.
    if (PickupMeshComponent) PickupMeshComponent->SetRelativeTransform(FTransform::Identity);
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponPickupActor::IsDecodedDropSourceCurrent() const
{
    const UGameInstance* Instance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
    const URedFactionInstallSubsystem* Install = Instance
        ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const auto Snapshot = NativeItemSnapshot;
    const uint64 Revision = NativeItemInstanceRevision;
    if (Snapshot.IsValid()) return IsRedFactionOriginalItemSnapshotCurrent(const_cast<ARedFactionWeaponPickupActor*>(this), Snapshot) &&
        NativeItemSnapshot.Get() == Snapshot.Get() && NativeItemInstanceRevision == Revision;
    return bDecodedSelectedWeaponDrop && DecodedDropExpectedSource.IsValid() &&
        DecodedDropExpectedSource->IsValid() && Install &&
        DecodedDropExpectedSource->SubsystemIdentity == reinterpret_cast<UPTRINT>(Install) &&
        DecodedDropExpectedSource->Generation == Install->GetVirtualFileSourceGeneration();
}

bool ARedFactionWeaponPickupActor::MarkDecodedDropFlag8()
{
    if (!HasAuthority() || !IsDecodedDropSourceCurrent() || bPickupRuntimeEndedPlay || IsActorBeingDestroyed()) return false;
    auto* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (!IsValid(LevelActor) || !LevelActor->IsCurrentDroppedWeaponPickup(this) ||
        !LevelActor->IsImportedRuntimeGeometryPublished() ||
        LevelActor->GetImportedLevelGeneration() != DecodedDropLevelGeneration ||
        LevelActor->GetImportedRuntimeGeometryPublicationEpoch() != DecodedDropPublicationEpoch) return false;
    if ((DecodedItemFlags & 8u) == 0) AdvanceNativeItemInstanceRevision();
    DecodedItemFlags |= 8u;
    return true;
}

bool ARedFactionWeaponPickupActor::GetDecodedDropModelMaximumX(float& OutMaximumXRF) const
{
    if (!bDecodedSelectedWeaponDrop || !DecodedDropLogicalModel.IsValid() ||
        bPickupRuntimeEndedPlay || IsActorBeingDestroyed() || DecodedDropLogicalModel->bAnimatedSource ||
        !DecodedDropLogicalModel->ContainerTypeName.Equals(TEXT("v3m_static"), ESearchCase::IgnoreCase)) return false;
    // 5628A0 tag1 -> 5B9B40 unions every static mesh LOD-table bound.
    // Its max initializer is positive FLT_MIN, including all-negative meshes.
    float MaximumX = MIN_flt;
    for (const auto& Submesh : DecodedDropLogicalModel->Submeshes)
    {
        if (!Submesh.bHasNativeBounds) return false;
        const float SourceMaximumX = static_cast<float>(Submesh.NativeBoundsMaxRF.X);
        if (!FMath::IsFinite(SourceMaximumX)) return false;
        if (SourceMaximumX > MaximumX) MaximumX = SourceMaximumX;
    }
    OutMaximumXRF = MaximumX;
    return true;
}

bool ARedFactionWeaponPickupActor::FinalizeDecodedDropPosition(const FVector& WorldPoint)
{
    if (!HasAuthority() || !IsDecodedDropSourceCurrent() || (DecodedItemFlags & 8u) == 0 ||
        bPickupRuntimeEndedPlay || IsActorBeingDestroyed() || WorldPoint.ContainsNaN()) return false;
    auto* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (!IsValid(LevelActor) || !LevelActor->IsCurrentDroppedWeaponPickup(this) ||
        !LevelActor->IsImportedRuntimeGeometryPublished() ||
        LevelActor->GetImportedLevelGeneration() != DecodedDropLevelGeneration ||
        LevelActor->GetImportedRuntimeGeometryPublicationEpoch() != DecodedDropPublicationEpoch) return false;
    AdvanceNativeItemInstanceRevision();
    if (!SetActorLocation(WorldPoint, false, nullptr, ETeleportType::TeleportPhysics) ||
        bPickupRuntimeEndedPlay || IsActorBeingDestroyed()) return false;
    bDecodedDropPositionFinalized = true;
    QueueDecodedDropPublication();
    return true;
}

void ARedFactionWeaponPickupActor::QueueDecodedDropPublication()
{
    const auto CurrentConstructor = [this]()
    {
        auto* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
        return GetNetMode() != NM_Client && HasAuthority() &&
            (bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid()) && IsDecodedDropSourceCurrent() &&
            bDecodedDropPublicationPending && bDecodedDropPositionFinalized &&
            (!bDecodedSelectedWeaponDrop || (DecodedItemFlags & 8u) != 0) &&
            !bPickupRuntimeEndedPlay && !IsActorBeingDestroyed() && !bPickupPaused && bPickupActive && IsValid(Level) &&
            Level->IsImportedRuntimeGeometryPublished() && Level->GetImportedLevelGeneration() == DecodedDropLevelGeneration &&
            Level->GetImportedRuntimeGeometryPublicationEpoch() == DecodedDropPublicationEpoch;
    };
    if (!GetWorld() || !CurrentConstructor()) return;
    const uint64 Revision = NativeItemInstanceRevision;
    const int64 Generation = DecodedDropLevelGeneration;
    const uint64 Epoch = DecodedDropPublicationEpoch;
    GetWorld()->GetTimerManager().ClearTimer(DecodedDropPublicationTimerHandle);
    DecodedDropPublicationTimerHandle = GetWorld()->GetTimerManager().SetTimerForNextTick(
        FTimerDelegate::CreateWeakLambda(this, [this, CurrentConstructor, Revision, Generation, Epoch]()
        {
            auto* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
            if (NativeItemInstanceRevision != Revision || DecodedDropLevelGeneration != Generation ||
                DecodedDropPublicationEpoch != Epoch || !CurrentConstructor() || !IsValid(Level) ||
                (bDecodedSelectedWeaponDrop ? !Level->IsCurrentDroppedWeaponPickup(this) : !Level->IsCurrentNativeImportedPickup(this))) return;
            bDecodedDropPublicationPending = false;
            if (bDecodedSelectedWeaponDrop) SetReplicates(true);
            SetPickupPresentationActive(bPickupActive);
            if (!IsActorBeingDestroyed() && !bPickupRuntimeEndedPlay && IsMoverPickupEnabled()) QueueMoverCollectionCheck();
        }));
}

bool ARedFactionWeaponPickupActor::GetAuthoritativeRuntimePickupState(
    bool& bOutActive,
    bool& bOutRespawnPending,
    bool& bOutRespawnTimerPaused,
    float& OutRespawnRemainingSeconds) const
{
    const auto Snapshot = NativeItemSnapshot;
    const uint64 Revision = NativeItemInstanceRevision;
    const bool bActive = bPickupActive, bPending = bRespawnPending, bPaused = bRespawnTimerPaused;
    const int32 Deadline = NativeRespawnDeadline;
    const auto SameValues = [&]()
    {
        return NativeItemSnapshot.Get() == Snapshot.Get() && NativeItemInstanceRevision == Revision &&
            bPickupActive == bActive && bRespawnPending == bPending && bRespawnTimerPaused == bPaused && NativeRespawnDeadline == Deadline;
    };
    bOutActive = bActive;
    bOutRespawnPending = bPending;
    bOutRespawnTimerPaused = bPaused;
    OutRespawnRemainingSeconds = 0.0f;
    if (Snapshot.IsValid() && (!IsRedFactionOriginalItemSnapshotCurrent(const_cast<ARedFactionWeaponPickupActor*>(this), Snapshot) || !SameValues())) return false;
    if (!bPending) return true;
    if (Snapshot.IsValid() && GetNetMode() != NM_Client && FRedFactionNativeDeadline::IsArmed(Deadline))
    {
        int32 Now = 0;
        const auto* Clock = URedFactionBurnWorldSubsystem::Find(this);
        if (!Clock || !Clock->GetNativeSimulationMilliseconds(Now) || !FRedFactionNativeDeadline::IsValidNow(Now) ||
            !IsRedFactionOriginalItemSnapshotCurrent(const_cast<ARedFactionWeaponPickupActor*>(this), Snapshot) || !SameValues()) return false;
        OutRespawnRemainingSeconds = FMath::Max(0.0f, static_cast<float>(FRedFactionNativeDeadline::Remaining(Now, Deadline)) / 1000.0f);
        return true;
    }
    //Explicit compatibility receipt/client presentation timers remain UE-owned.
    if (bPickupPendingWorldReentry && bRetainedRespawnTimerScheduled)
    {
        OutRespawnRemainingSeconds = RetainedRespawnRemainingSeconds;
        return SameValues();
    }
    if (const UWorld* World = GetWorld())
    {
        OutRespawnRemainingSeconds = FMath::Max(World->GetTimerManager().GetTimerRemaining(RespawnTimerHandle), 0.0f);
        return SameValues();
    }
    return false;
}

void ARedFactionWeaponPickupActor::InvalidateAltAIReservation()
{
    AltAIReservationOwner.Reset();
    AltAIReservationLevel.Reset();
    AltAIReservationLevelGeneration = INDEX_NONE;
    AltAIReservationDeadline = 0.0;
    AltAIReservedWeaponName.Reset();
    AltAIReservedItemClass.Reset();
    AltAIReservedMesh.Reset();
    AltAIReservedPickupCount = 0;
    if (AltAIReservationGeneration < MAX_uint32) ++AltAIReservationGeneration;
}

bool ARedFactionWeaponPickupActor::HasCurrentAltAIReservation() const
{
    const ARedFactionBrowserCharacter* Character = AltAIReservationOwner.Get();
    const ARedFactionImportedLevelActor* Level = AltAIReservationLevel.Get();
    const bool bMapItem = IsMapItemForAltAIBot(Character);
    return HasAuthority() && GetNetMode() != NM_Client && !IsActorBeingDestroyed() &&
        bPickupActive && IsMoverPickupEnabled() && !bPickupPaused && !bPickupRuntimeEndedPlay &&
        (bMapItem || (IsDynamicDroppedPickup() && !bRespawns &&
            bWeaponPickup && !bRestoresLife && !bRepairsArmor && !bWeaponsStay)) &&
        IsValid(Character) && Character->IsEligibleForAltAIItemCollection() &&
        GetWorld() && Character->GetWorld() == GetWorld() &&
        GetWorld()->GetTimeSeconds() < AltAIReservationDeadline &&
        IsValid(Level) && GetOwner() == Level &&
        Character->GetAltAIWeaponRecoveryLevel() == Level &&
        (bMapItem || Level->IsCurrentDroppedWeaponPickup(this)) && !Level->IsImportedWorldPaused() &&
        Level->IsImportedLevelReadyForNetworkGameplay() &&
        Level->GetImportedLevelGeneration() == AltAIReservationLevelGeneration &&
        WeaponName == AltAIReservedWeaponName && ItemClassName == AltAIReservedItemClass &&
        MeshFileName == AltAIReservedMesh && PickupCount == AltAIReservedPickupCount &&
        bMultiplayerRules == bAltAIReservedMultiplayerRules &&
        SharesItemRules(*Character);
}

bool ARedFactionWeaponPickupActor::SharesItemRules(const ARedFactionBrowserCharacter& Character) const
{
    // Multiplayer levels loaded without a match keep the single player items.
    return Character.UsesMultiplayerWeaponRules() == bMultiplayerRules || Character.IsFreePlayBot();
}

bool ARedFactionWeaponPickupActor::TryEvaluateAltAIRecovery(
    const ARedFactionBrowserCharacter* Character, float& OutUpgradeUtilityGain) const
{
    OutUpgradeUtilityGain = 0.0f;
    if (IsMapItemForAltAIBot(Character))
    {
        return !bPickupReceiptInProgress &&
            (!HasCurrentAltAIReservation() || AltAIReservationOwner.Get() == Character) &&
            Character->TryEvaluateAltAIMapItem(*this, OutUpgradeUtilityGain);
    }
    const ARedFactionImportedLevelActor* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    if (!HasAuthority() || GetNetMode() == NM_Client || IsActorBeingDestroyed() ||
        !IsDynamicDroppedPickup() || !bWeaponPickup || bRespawns || bWeaponsStay ||
        bRestoresLife || bRepairsArmor || !bPickupActive || !IsMoverPickupEnabled() || bPickupPaused || bPickupRuntimeEndedPlay || bPickupReceiptInProgress ||
        !IsValid(Character) || !Character->IsEligibleForAltAIItemCollection() ||
        Character->GetWorld() != GetWorld() || !IsValid(Level) ||
        Character->GetAltAIWeaponRecoveryLevel() != Level ||
        !Level->IsCurrentDroppedWeaponPickup(this) || Level->IsImportedWorldPaused() ||
        !Level->IsImportedLevelReadyForNetworkGameplay() ||
        !SharesItemRules(*Character) ||
        (HasCurrentAltAIReservation() && AltAIReservationOwner.Get() != Character))
    {
        return false;
    }
    return Character->TryEvaluateAltAIWeaponRecovery(WeaponName, ItemClassName, PickupCount, OutUpgradeUtilityGain);
}

bool ARedFactionWeaponPickupActor::IsMapItemForAltAIBot(const ARedFactionBrowserCharacter* Character) const
{
    const ARedFactionImportedLevelActor* Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    return HasAuthority() && GetNetMode() != NM_Client && !IsActorBeingDestroyed() && !bPickupRuntimeEndedPlay &&
        !bDynamicDroppedPickup && !bDecodedSelectedWeaponDrop && IsPickupActive() && IsMoverPickupEnabled() && !bPickupPaused &&
        IsValid(Character) && Character->IsAltAIItemCollectingBot() && Character->GetWorld() == GetWorld() &&
        IsValid(Level) && Character->GetAltAIWeaponRecoveryLevel() == Level && !Level->IsImportedWorldPaused() &&
        Level->IsImportedLevelReadyForNetworkGameplay() &&
        SharesItemRules(*Character) &&
        !(ShouldKeepRetailWeaponPickupVisible(bWeaponPickup, bMultiplayerRules, bWeaponsStay) &&
            WeaponsStayConsumers.Contains(ResolveWeaponsStayConsumerKey(const_cast<ARedFactionBrowserCharacter*>(Character))));
}

bool ARedFactionWeaponPickupActor::CollectMapItemByAltAIBot(ARedFactionBrowserCharacter* Character, FString& OutError)
{
    // The same grant, respawn and weapons-stay rules as a player's contact.
    FRedFactionNativeItemPickupRequest ItemLease;
    if (bPickupReceiptInProgress ||
        (NativeItemSnapshot.IsValid() && !CaptureDecodedNativeItemPickup(ItemLease, OutError))) return false;
    TGuardValue<bool> ReceiptGuard(bPickupReceiptInProgress, true);
    if (!Character->AcquireAltAIMapItem(*this, OutError)) return false;
    if (ItemLease.Resources.IsValid() && !IsDecodedNativeItemPickupCurrent(ItemLease))
    { OutError = TEXT("The item changed while a bot was collecting it."); return false; }
    FinishCompatibilityPickup(Character);
    OutError.Reset();
    return true;
}

bool ARedFactionWeaponPickupActor::TryReserveForAltAI(
    ARedFactionBrowserCharacter* Character, const float LeaseSeconds, uint32& OutGeneration)
{
    OutGeneration = 0;
    float UtilityGain = 0.0f;
    if (!FMath::IsFinite(LeaseSeconds) || LeaseSeconds <= 0.0f ||
        !TryEvaluateAltAIRecovery(Character, UtilityGain)) return false;
    if (!HasCurrentAltAIReservation())
    {
        InvalidateAltAIReservation();
        if (AltAIReservationGeneration == MAX_uint32) return false;
        AltAIReservationOwner = Character;
        AltAIReservationLevel = Cast<ARedFactionImportedLevelActor>(GetOwner());
        AltAIReservationLevelGeneration = AltAIReservationLevel->GetImportedLevelGeneration();
        AltAIReservedWeaponName = WeaponName;
        AltAIReservedItemClass = ItemClassName;
        AltAIReservedMesh = MeshFileName;
        AltAIReservedPickupCount = PickupCount;
        bAltAIReservedMultiplayerRules = bMultiplayerRules;
    }
    AltAIReservationDeadline = GetWorld()->GetTimeSeconds() + FMath::Clamp(LeaseSeconds, 0.1f, 5.0f);
    OutGeneration = AltAIReservationGeneration;
    return true;
}

bool ARedFactionWeaponPickupActor::IsReservedByAltAI(
    const ARedFactionBrowserCharacter* Character, const uint32 Generation) const
{
    return Generation != 0 && Generation == AltAIReservationGeneration &&
        AltAIReservationOwner.Get() == Character && HasCurrentAltAIReservation();
}

void ARedFactionWeaponPickupActor::ReleaseAltAIReservation(
    const ARedFactionBrowserCharacter* Character, const uint32 Generation)
{
    if (Generation == AltAIReservationGeneration && AltAIReservationOwner.Get() == Character)
    {
        InvalidateAltAIReservation();
    }
}

bool ARedFactionWeaponPickupActor::HasPhysicalAltAICollectionContact(
    const ARedFactionBrowserCharacter* Character) const
{
    const UCapsuleComponent* Capsule = Character ? Character->GetCapsuleComponent() : nullptr;
    if (!Capsule || !Capsule->IsRegistered() || !Capsule->IsCollisionEnabled() ||
        !PickupSphereComponent || !PickupSphereComponent->IsRegistered() ||
        !PickupSphereComponent->IsCollisionEnabled() || !GetWorld()) return false;
    const FVector PickupCenter = PickupSphereComponent->GetComponentLocation();
    const FVector CapsuleCenter = Capsule->GetComponentLocation();
    const float Radius = Capsule->GetScaledCapsuleRadius();
    const float CylinderHalfLength = FMath::Max(Capsule->GetScaledCapsuleHalfHeight() - Radius, 0.0f);
    const FVector CapsuleAxis = Capsule->GetUpVector() * CylinderHalfLength;
    const float ContactRadius = Radius + PickupSphereComponent->GetScaledSphereRadius();
    if (PickupCenter.ContainsNaN() || CapsuleCenter.ContainsNaN() ||
        !FMath::IsFinite(ContactRadius) || ContactRadius <= 0.0f ||
        FVector::DistSquared(PickupCenter, FMath::ClosestPointOnSegment(PickupCenter,
            CapsuleCenter - CapsuleAxis, CapsuleCenter + CapsuleAxis)) > FMath::Square(ContactRadius + 1.0f))
    {
        return false;
    }
    FVector EyeLocation;
    FRotator EyeRotation;
    Character->GetActorEyesViewPoint(EyeLocation, EyeRotation);
    if (EyeLocation.ContainsNaN()) return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionAltAIWeaponPickupContact), true, Character);
    Query.AddIgnoredActor(this);
    FHitResult Hit;
    return !GetWorld()->LineTraceSingleByChannel(Hit, EyeLocation, PickupCenter, ECC_Visibility, Query);
}

bool ARedFactionWeaponPickupActor::TryCollectByAltAI(
    ARedFactionBrowserCharacter* Character, const uint32 Generation, FString& OutError)
{
    if (IsValid(Character) && Character->UsesDecodedNativeWeaponInventory())
        return TryCollectByDecodedNativeAI(Character, OutError);
    float UtilityGain = 0.0f;
    if (!IsReservedByAltAI(Character, Generation) ||
        !TryEvaluateAltAIRecovery(Character, UtilityGain) || !HasPhysicalAltAICollectionContact(Character))
    {
        OutError = TEXT("The dropped weapon no longer has an eligible source-bound AI contact reservation.");
        return false;
    }
    if (IsMapItemForAltAIBot(Character)) return CollectMapItemByAltAIBot(Character, OutError);
    FRedFactionNativeItemPickupRequest CompatibilityItemLease;
    if (NativeItemSnapshot.IsValid() && !CaptureDecodedNativeItemPickup(CompatibilityItemLease, OutError)) return false;
    TGuardValue<bool> ReceiptGuard(bPickupReceiptInProgress, true);
    if (!Character->AcquireAltAIRecoveredWeapon(WeaponName, ItemClassName, MeshFileName, PickupCount, OutError))
    {
        InvalidateAltAIReservation();
        return false;
    }
    if (CompatibilityItemLease.Resources.IsValid() && !IsDecodedNativeItemPickupCurrent(CompatibilityItemLease))
    { OutError = TEXT("Compatibility AI grant committed before its native item/source lifetime changed."); return false; }
    InvalidateAltAIReservation();
    PresentPickupSound(Character);
    SetPickupPresentationActive(false);
    Destroy();
    OutError.Reset();
    return true;
}

void ARedFactionWeaponPickupActor::ApplyReplicatedPickupState(
    const bool bInActive,
    const bool bInRespawnPending,
    const bool bInRespawnTimerPaused,
    const float InRespawnRemainingSeconds,
    const double InStateServerWorldTimeSeconds,
    const int64 InStateRevision)
{
    if (GetNetMode() != NM_Client ||
        (bPickupRuntimeEndedPlay && !bPickupPendingWorldReentry) ||
        InStateRevision < LastAppliedPickupStateRevision)
    {
        return;
    }

    const bool bPresentRespawnSound =
        ShouldPresentReplicatedPickupRespawnSound(
            bHasAppliedAuthoritativePickupState,
            bLastAppliedAuthoritativePickupActive,
            bInActive,
            InStateRevision,
            LastAppliedPickupStateRevision,
            LastPresentedPickupRespawnSoundRevision);
    if (bHasAppliedAuthoritativePickupState && bLastAppliedAuthoritativePickupActive && !bInActive &&
        InStateRevision > LastAppliedPickupStateRevision && !bPickupRuntimeEndedPlay)
        PresentPickupSound(this);
    if (InStateRevision > LastAppliedPickupStateRevision)
    {
        LastAppliedPickupStateRevision = InStateRevision;
        bHasAppliedAuthoritativePickupState = true;
        bLastAppliedAuthoritativePickupActive = bInActive;
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(RespawnTimerHandle);
    }

    bRespawnPending = bInRespawnPending;
    bRespawnTimerPaused = bInRespawnTimerPaused;
    const FReplicatedPickupPresentationDecision Decision =
        ResolveReplicatedPickupPresentation(
            bInActive,
            bInRespawnPending,
            bInRespawnTimerPaused,
            InRespawnRemainingSeconds,
            InStateServerWorldTimeSeconds,
            ResolvePickupServerWorldTimeSeconds(GetWorld()));
    SetPickupPresentationActive(Decision.bVisible);

    if (bPickupPendingWorldReentry)
    {
        // An owner can replay an authoritative overlay before this retained
        // pickup re-enters. Keep its projected remainder without creating
        // work or audio for an actor that has already left the world.
        bRetainedRespawnTimerScheduled = Decision.bScheduleRespawn;
        bRetainedRespawnTimerPaused = bPickupPaused;
        RetainedRespawnRemainingSeconds = Decision.RespawnDelaySeconds;
    }
    else if (Decision.bScheduleRespawn)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().SetTimer(
                RespawnTimerHandle,
                this,
                &ARedFactionWeaponPickupActor::ReactivateReplicatedPickupPresentation,
                Decision.RespawnDelaySeconds,
                false);
            if (bPickupPaused)
            {
                World->GetTimerManager().PauseTimer(RespawnTimerHandle);
            }
        }
    }

    if (bPresentRespawnSound)
    {
        LastPresentedPickupRespawnSoundRevision = InStateRevision;
        if (!bPickupRuntimeEndedPlay)
        {
            PresentPickupRespawnSound();
        }
    }
}

void ARedFactionWeaponPickupActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    if (IsDynamicDroppedPickup() && HasAuthority())
    {
        SetReplicates(true);
    }
}

void ARedFactionWeaponPickupActor::BeginPlay()
{
    Super::BeginPlay();
    const bool bRestoreRetainedPresentation = bPickupPendingWorldReentry;
    bPickupPendingWorldReentry = false;
    bPickupRuntimeEndedPlay = false;
    if ((bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid()) && GetNetMode() != NM_Client) bDecodedDropPublicationPending = true;

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionWeaponPickupActor::HandleGraphicsPipelineChanged);
        }
    }

    PickupSphereComponent->OnComponentBeginOverlap.AddUniqueDynamic(this, &ARedFactionWeaponPickupActor::HandlePickupOverlap);
    if (bRestoreRetainedPresentation)
    {
        // Stream removal retains the decoded geometry, consumer ledger and
        // current overlay. Reconcile materials without moving the hover base
        // or depending on another unchanged-property RepNotify.
        RefreshGraphicsPipelineVisual();
        if (!NativeItemSnapshot.IsValid() && bRespawnPending && bRetainedRespawnTimerScheduled)
        {
            if (UWorld* World = GetWorld())
            {
                World->GetTimerManager().SetTimer(
                    RespawnTimerHandle,
                    this,
                    &ARedFactionWeaponPickupActor::ReactivatePickup,
                    FMath::Max(RetainedRespawnRemainingSeconds, KINDA_SMALL_NUMBER),
                    false);
                if (bRetainedRespawnTimerPaused || bPickupPaused || bRespawnTimerPaused)
                {
                    World->GetTimerManager().PauseTimer(RespawnTimerHandle);
                }
            }
        }
        SetPickupPresentationActive(bPickupActive);
    }
    else
    {
        MeshBaseRelativeLocation = PickupMeshComponent ? PickupMeshComponent->GetRelativeLocation() : FVector::ZeroVector;
        RefreshVisual();
        SetPickupPresentationActive(
            IsDynamicDroppedPickup() || GetNetMode() != NM_Client);
    }
    if ((bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid()) && GetNetMode() != NM_Client) QueueDecodedDropPublication();
    bRetainedRespawnTimerScheduled = false;
    bRetainedRespawnTimerPaused = false;
    RetainedRespawnRemainingSeconds = 0.0f;
}

void ARedFactionWeaponPickupActor::GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, ItemClassName);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, WeaponName);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, MeshFileName);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, PickupCount);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, bRespawns);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, bSpinAndHover);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, bWeaponPickup);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, bMultiplayerRules);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, bDynamicDroppedPickup);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, bDecodedSelectedWeaponDrop);
    DOREPLIFETIME(ARedFactionWeaponPickupActor, DecodedItemFlags);
}

void ARedFactionWeaponPickupActor::OnRep_DroppedPickupConfiguration()
{
    if (!IsDynamicDroppedPickup() || !HasActorBegunPlay() || bPickupRuntimeEndedPlay)
    {
        return;
    }

    RefreshVisual();
    SetPickupPresentationActive(true);
}

void ARedFactionWeaponPickupActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UpdateDecodedNativeItemRespawn();

    if (!bPickupActive || bPickupPaused || !bSpinAndHover || !PickupMeshComponent)
    {
        return;
    }

    RunningTimeSeconds += DeltaSeconds;
    PickupMeshComponent->AddLocalRotation(FRotator(0.0f, SpinRateDegreesPerSecond * DeltaSeconds, 0.0f));

    FVector RelativeLocation = MeshBaseRelativeLocation;
    RelativeLocation.Z += FMath::Sin(RunningTimeSeconds * HoverSpeed) * HoverAmplitude;
    PickupMeshComponent->SetRelativeLocation(RelativeLocation);
}

void ARedFactionWeaponPickupActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    bPickupRuntimeEndedPlay = true;
    InvalidateAltAIReservation();
    bPickupPendingWorldReentry = EndPlayReason == EEndPlayReason::RemovedFromWorld;
    bRetainedRespawnTimerScheduled = false;
    bRetainedRespawnTimerPaused = false;
    RetainedRespawnRemainingSeconds = 0.0f;
    if (PickupSphereComponent)
    {
        PickupSphereComponent->OnComponentBeginOverlap.RemoveDynamic(this, &ARedFactionWeaponPickupActor::HandlePickupOverlap);
    }
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(DecodedDropPublicationTimerHandle);
        if (bPickupPendingWorldReentry && bRespawnPending &&
            World->GetTimerManager().TimerExists(RespawnTimerHandle))
        {
            bRetainedRespawnTimerScheduled = true;
            bRetainedRespawnTimerPaused = World->GetTimerManager().IsTimerPaused(RespawnTimerHandle);
            RetainedRespawnRemainingSeconds = FMath::Max(
                World->GetTimerManager().GetTimerRemaining(RespawnTimerHandle), 0.0f);
        }
        World->GetTimerManager().ClearTimer(RespawnTimerHandle);
    }
    if (!bPickupPendingWorldReentry)
    {
        bRespawnPending = false;
        bRespawnTimerPaused = false;
        DecodedDropLogicalModel.Reset();
        DecodedDropExpectedSource.Reset();
    }
    // Preserve logical activity for reentry while retiring physical contact
    // and presentation immediately, including retained streamed-out shells.
    SetPickupPresentationActive(bPickupActive);

    Super::EndPlay(EndPlayReason);
}

void ARedFactionWeaponPickupActor::HandlePickupOverlap(
    UPrimitiveComponent* OverlappedComponent,
    AActor* OtherActor,
    UPrimitiveComponent* OtherComp,
    int32 OtherBodyIndex,
    bool bFromSweep,
    const FHitResult& SweepResult)
{
    if (GetNetMode() == NM_Client || !bPickupActive || bPickupReceiptInProgress ||
        bPickupRuntimeEndedPlay || bDecodedDropPublicationPending)
    {
        return;
    }

    if (bPickupPaused || !IsMoverPickupEnabled())
    {
        return;
    }

    ARedFactionBrowserCharacter* BrowserCharacter = Cast<ARedFactionBrowserCharacter>(OtherActor);
    if (!BrowserCharacter)
    {
        return;
    }
    if (BrowserCharacter->UsesDecodedNativeWeaponInventory())
    {
        FString NativeError;
        TryCollectByDecodedNativeAI(BrowserCharacter, NativeError);
        return;
    }
    if (!BrowserCharacter->IsPlayerControlled())
    {
        FString RecoveryError;
        if (IsMapItemForAltAIBot(BrowserCharacter))
            CollectMapItemByAltAIBot(BrowserCharacter, RecoveryError);
        else
        {
            // Whoever touches a dropped gun first gets it, like a player does.
            float Gain = 0.0f;
            uint32 Generation = AltAIReservationGeneration;
            if (BrowserCharacter->IsAltAIItemCollectingBot() && !IsReservedByAltAI(BrowserCharacter, Generation) &&
                BrowserCharacter->IsEligibleForAltAIItemCollection() && BrowserCharacter->TryEvaluateAltAIWeaponRecovery(
                    WeaponName, ItemClassName, PickupCount, Gain))
            {
                InvalidateAltAIReservation();
                TryReserveForAltAI(BrowserCharacter, 0.1f, Generation);
            }
            TryCollectByAltAI(BrowserCharacter, Generation, RecoveryError);
        }
        return;
    }

    if (ShouldKeepRetailWeaponPickupVisible(bWeaponPickup, bMultiplayerRules, bWeaponsStay) &&
        WeaponsStayConsumers.Contains(ResolveWeaponsStayConsumerKey(BrowserCharacter)))
    {
        return;
    }

    //LAN player/Unreal-AI inventories retain their explicit compatibility
    //quantity/lifecycle policy. A native mode latch above never falls here.
    FRedFactionNativeItemPickupRequest CompatibilityItemLease;
    FString CompatibilityLeaseError;
    if (NativeItemSnapshot.IsValid() && !CaptureDecodedNativeItemPickup(CompatibilityItemLease, CompatibilityLeaseError)) return;
    TGuardValue<bool> ReceiptGuard(bPickupReceiptInProgress, true);
    FString Error;
    bool bGrantedPickup = false;
    if (bRestoresLife)
    {
        bGrantedPickup = BrowserCharacter->AcquireLifePickup(PickupCount, Error);
    }
    else if (bRepairsArmor)
    {
        bGrantedPickup = BrowserCharacter->AcquireArmorRepairPickup(PickupCount, Error);
    }
    else
    {
        bGrantedPickup = BrowserCharacter->AcquireWeaponPickup(WeaponName, ItemClassName, MeshFileName, PickupCount, Error);
    }
    if (!bGrantedPickup)
    {
        UE_LOG(
            LogRedFactionWeaponPickup,
            Verbose,
            TEXT("Pickup %s did not grant item class %s: %s"),
            *GetNameSafe(this),
            *ItemClassName,
            *Error);
        return;
    }
    if (CompatibilityItemLease.Resources.IsValid() && !IsDecodedNativeItemPickupCurrent(CompatibilityItemLease))
    {
        UE_LOG(LogRedFactionWeaponPickup, Warning, TEXT("Compatibility pickup grant committed before its native item/source lifetime changed."));
        return;
    }
    FinishCompatibilityPickup(BrowserCharacter);
}

void ARedFactionWeaponPickupActor::FinishCompatibilityPickup(ARedFactionBrowserCharacter* Character)
{
    // A successful contact always takes priority over another AI's intent.
    InvalidateAltAIReservation();
    PresentPickupSound(Character);

    if (ShouldKeepRetailWeaponPickupVisible(bWeaponPickup, bMultiplayerRules, bWeaponsStay))
    {
        WeaponsStayConsumers.Add(ResolveWeaponsStayConsumerKey(Character));
        if (ARedFactionImportedLevelActor* LevelActor =
                Cast<ARedFactionImportedLevelActor>(GetOwner()))
        {
            LevelActor->CommitDecodedPickupState(this);
        }
        return;
    }

    if (ShouldDestroyConsumedPickup(IsDynamicDroppedPickup(), bRespawns))
    {
        SetPickupPresentationActive(false);
        Destroy();
        return;
    }

    if (bRespawns && RespawnTimeSeconds > 0)
    {
        DeactivatePickup(true);
    }
    else
    {
        DeactivatePickup(false);
    }
}

void ARedFactionWeaponPickupActor::RefreshDecodedDropVisual(
    const TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride)
{
    if (!bDecodedSelectedWeaponDrop && !NativeItemSnapshot.IsValid()) return;
    const auto Snapshot = NativeItemSnapshot;
    const uint64 Revision = NativeItemInstanceRevision;
    const TWeakObjectPtr<ARedFactionImportedLevelActor> Level = Cast<ARedFactionImportedLevelActor>(GetOwner());
    const int64 Generation = Level.IsValid() ? Level->GetImportedLevelGeneration() : INDEX_NONE;
    const uint64 Epoch = Level.IsValid() ? Level->GetImportedRuntimeGeometryPublicationEpoch() : 0;
    const bool bClientVisualOnly = GetNetMode() == NM_Client && !Snapshot.IsValid() && !DecodedDropExpectedSource.IsValid();
    const auto CurrentLease = [this, Snapshot, Revision, Level, Generation, Epoch, bClientVisualOnly]()
    {
        const auto Local = [&]()
        {
            return !bPickupRuntimeEndedPlay && !IsActorBeingDestroyed() && NativeItemInstanceRevision == Revision &&
                NativeItemSnapshot.Get() == Snapshot.Get() && Level.IsValid() && GetOwner() == Level.Get() &&
                Level->IsImportedRuntimeGeometryPublished() && Level->GetImportedLevelGeneration() == Generation &&
                Level->GetImportedRuntimeGeometryPublicationEpoch() == Epoch &&
                (bClientVisualOnly || (DecodedDropLevelGeneration == Generation && DecodedDropPublicationEpoch == Epoch));
        };
        return Local() && (bClientVisualOnly || IsDecodedDropSourceCurrent()) && Local();
    };
    if (!CurrentLease()) return;
    FString Error;
    if (!DecodedDropLogicalModel.IsValid())
    {
        FRedFactionMeshAsset LoadedModel;
        if (!URedFactionImportLibrary::LoadVirtualMeshExact(this, MeshFileName, LoadedModel, Error) ||
            LoadedModel.bAnimatedSource ||
            !LoadedModel.ContainerTypeName.Equals(TEXT("v3m_static"), ESearchCase::IgnoreCase))
        {
            UE_LOG(LogRedFactionWeaponPickup, Warning, TEXT("Exact decoded pickup model %s is unavailable: %s"),
                *MeshFileName, *Error);
            return;
        }
        if (!CurrentLease()) return;
        DecodedDropLogicalModel = MakeShared<FRedFactionMeshAsset, ESPMode::ThreadSafe>(MoveTemp(LoadedModel));
    }
    // Logical bounds/identity remain available to authority even without GPU
    // allocation. No candidate mesh or rendered-bounds substitute enters here.
    if (!PickupMeshComponent || GetNetMode() == NM_DedicatedServer) return;
    const auto LogicalModel = DecodedDropLogicalModel;
    const auto IsCurrentPresentation = [this, &LogicalModel, &CurrentLease]()
    {
        return CurrentLease() && (bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid()) && !bPickupRuntimeEndedPlay && !IsActorBeingDestroyed() &&
            DecodedDropLogicalModel.Get() == LogicalModel.Get();
    };
    PickupVisualSections.Reset();
    // Replicated drops do not run the authority-only configuration method.
    // Their component still needs the native frame's identity local transform.
    PickupMeshComponent->SetRelativeTransform(FTransform::Identity);
    if (!IsCurrentPresentation()) return;
    PickupMeshComponent->ClearAllMeshSections();
    if (!IsCurrentPresentation()) return;
    const bool bExtracted = URedFactionImportLibrary::ExtractMeshSectionsFromMeshAsset(
        *LogicalModel, 0, PickupVisualSections, Error);
    if (!IsCurrentPresentation()) return;
    for (FRedFactionMeshSection& Section : PickupVisualSections)
    {
        Section.bOriginalNonWorldVertexLighting = !Section.bFullBright;
    }
    const bool bBuilt = bExtracted && URedFactionImportLibrary::BuildProceduralMeshFromSections(
        this, PickupMeshComponent, PickupVisualSections, false, Error, GraphicsPipelineOverride);
    if (!IsCurrentPresentation()) return;
    if (!bBuilt)
    {
        PickupMeshComponent->ClearAllMeshSections();
        UE_LOG(LogRedFactionWeaponPickup, Warning, TEXT("Decoded pickup %s retains its logical model after presentation failure: %s"),
            *MeshFileName, *Error);
        return;
    }
    PickupMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PickupMeshComponent->SetGenerateOverlapEvents(false);
    MeshBaseRelativeLocation = PickupMeshComponent->GetRelativeLocation();
}

void ARedFactionWeaponPickupActor::RefreshVisual(
    const TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride)
{
    if (bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid())
    {
        RefreshDecodedDropVisual(GraphicsPipelineOverride);
        return;
    }
    if (!PickupMeshComponent)
    {
        return;
    }

    PickupVisualSections.Reset();
    PickupMeshComponent->ClearAllMeshSections();
    if (MeshFileName.IsEmpty())
    {
        return;
    }

    TArray<FString> CandidateMeshFiles;
    BuildWeaponMeshCandidates(MeshFileName, CandidateMeshFiles);

    FString Error;
    FString ResolvedMeshFileName;
    TArray<FRedFactionMeshSection> ResolvedSections;
    for (const FString& CandidateMeshFile : CandidateMeshFiles)
    {
        FString CandidateError;
        FRedFactionMeshAsset CandidateMeshAsset;
        TArray<FRedFactionMeshSection> CandidateSections;
        if (URedFactionImportLibrary::LoadVirtualMesh(
                this,
                CandidateMeshFile,
                CandidateMeshAsset,
                CandidateError) &&
            URedFactionImportLibrary::ExtractMeshSectionsFromMeshAsset(
                CandidateMeshAsset,
                0,
                CandidateSections,
                CandidateError) &&
            [&CandidateSections]()
            {
                for (FRedFactionMeshSection& Section : CandidateSections)
                {
                    Section.bOriginalNonWorldVertexLighting = !Section.bFullBright;
                }
                return true;
            }() &&
            URedFactionImportLibrary::BuildProceduralMeshFromSections(
                this,
                PickupMeshComponent,
                CandidateSections,
                false,
                CandidateError,
                GraphicsPipelineOverride))
        {
            ResolvedMeshFileName = CandidateMeshFile;
            ResolvedSections = MoveTemp(CandidateSections);
            Error.Reset();
            break;
        }

        Error = CandidateError;
    }

    if (ResolvedMeshFileName.IsEmpty())
    {
        UE_LOG(
            LogRedFactionWeaponPickup,
            Warning,
            TEXT("Failed to build pickup mesh %s for item class %s: %s"),
            *MeshFileName,
            *ItemClassName,
            *Error);
        return;
    }

    MeshFileName = ResolvedMeshFileName;
    PickupVisualSections = MoveTemp(ResolvedSections);
    PickupMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PickupMeshComponent->SetGenerateOverlapEvents(false);
    MeshBaseRelativeLocation = PickupMeshComponent->GetRelativeLocation();
}

void ARedFactionWeaponPickupActor::SetPickupPresentationActive(const bool bActive)
{
    if (!bActive || bActive != bPickupActive)
    {
        InvalidateAltAIReservation();
    }
    bPickupActive = bActive;
    const bool bPresentActive = bActive && !bPickupRuntimeEndedPlay && !bDecodedDropPublicationPending;
    SetActorHiddenInGame(!bPresentActive);
    SetActorTickEnabled(!bPickupRuntimeEndedPlay && !bPickupPaused &&
        ((bPresentActive && bSpinAndHover) || (NativeItemSnapshot.IsValid() && bRespawnPending && FRedFactionNativeDeadline::IsArmed(NativeRespawnDeadline))));

    if (PickupSphereComponent)
    {
        // A closed mover gate only refuses the receipt. The overlap must stay
        // registered, or the item could never be collected once the gate opens.
        const bool bEnableAuthorityOverlap = bPresentActive && GetNetMode() != NM_Client;
        PickupSphereComponent->SetCollisionEnabled(
            bEnableAuthorityOverlap
                ? ECollisionEnabled::QueryOnly
                : ECollisionEnabled::NoCollision);
        PickupSphereComponent->SetGenerateOverlapEvents(bEnableAuthorityOverlap);
    }
}

void ARedFactionWeaponPickupActor::DeactivatePickup(const bool bScheduleRespawn)
{
    NativeRespawnDeadline = -1;
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(RespawnTimerHandle);
    }

    bRespawnPending = bScheduleRespawn;
    bRespawnTimerPaused = bScheduleRespawn && bPickupPaused;
    SetPickupPresentationActive(false);

    if (bScheduleRespawn)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().SetTimer(
                RespawnTimerHandle,
                this,
                &ARedFactionWeaponPickupActor::ReactivatePickup,
                static_cast<float>(RespawnTimeSeconds),
                false);
            if (bPickupPaused)
            {
                World->GetTimerManager().PauseTimer(RespawnTimerHandle);
            }
        }
    }

    if (ARedFactionImportedLevelActor* LevelActor =
            Cast<ARedFactionImportedLevelActor>(GetOwner()))
    {
        LevelActor->CommitDecodedPickupState(this);
    }
}

void ARedFactionWeaponPickupActor::ReactivatePickup()
{
    if (bPickupRuntimeEndedPlay)
    {
        return;
    }
    if (GetNetMode() == NM_Client)
    {
        ReactivateReplicatedPickupPresentation();
        return;
    }
    if (bPickupActive || !bRespawnPending)
    {
        return;
    }

    bRespawnPending = false;
    bRespawnTimerPaused = false;
    RunningTimeSeconds = 0.0f;
    SetPickupPresentationActive(true);

    if (PickupMeshComponent)
    {
        PickupMeshComponent->SetRelativeLocation(MeshBaseRelativeLocation);
    }

    if (ARedFactionImportedLevelActor* LevelActor =
            Cast<ARedFactionImportedLevelActor>(GetOwner()))
    {
        LevelActor->CommitDecodedPickupState(this);
    }
    PresentPickupRespawnSound();
}

void ARedFactionWeaponPickupActor::ReactivateReplicatedPickupPresentation()
{
    if (GetNetMode() != NM_Client || bPickupRuntimeEndedPlay)
    {
        return;
    }

    bRespawnPending = false;
    bRespawnTimerPaused = false;
    RunningTimeSeconds = 0.0f;
    SetPickupPresentationActive(true);
    if (PickupMeshComponent)
    {
        PickupMeshComponent->SetRelativeLocation(MeshBaseRelativeLocation);
    }
}

int32 ARedFactionWeaponPickupActor::ResolveDefaultPickupSoundEvent() const
{
    // RF 0x4738F0: weapons and ammunition share one sound, every other item the other.
    return bWeaponPickup || (!bRestoresLife && !bRepairsArmor && !WeaponName.IsEmpty()) ? 12 : 0;
}

void ARedFactionWeaponPickupActor::PresentPickupSound(UObject* SoundOwner)
{
    // The owner outlives a dropped gun that is destroyed by this same contact.
    FString Error;
    const auto Snapshot = NativeItemSnapshot;
    if (Snapshot.IsValid())
    {
        FRedFactionEntitySpeechResourceSnapshot Registered;
        int32 LogicalEvent = INDEX_NONE, NativeFallback = INDEX_NONE;
        if (CaptureRedFactionNativeItemPickupSound(SoundOwner, Snapshot, NativeItemDefinitionIndex,
                Registered, LogicalEvent, NativeFallback, Error) &&
            FRedFactionGlobalSoundRuntime::PlayPositionedRegisteredEventFromSource(
                SoundOwner, Registered, LogicalEvent, GetActorLocation(), Error, []() { return true; })) return;
    }
    else if (FRedFactionGlobalSoundRuntime::PlayPositionedEvent(
        SoundOwner, ResolveDefaultPickupSoundEvent(), GetActorLocation(), Error)) return;
    if (!Error.IsEmpty())
        UE_LOG(LogRedFactionWeaponPickup, Warning, TEXT("RF pickup sound for %s is unavailable: %s"), *GetNameSafe(this), *Error);
}

void ARedFactionWeaponPickupActor::PresentPickupRespawnSound()
{
    FString SoundError;
    const auto Snapshot = NativeItemSnapshot;
    const bool bPlayed = Snapshot.IsValid()
        ? FRedFactionGlobalSoundRuntime::PlayPositionedEventFromSource(this, 1, GetActorLocation(), Snapshot->Binding.SourceIdentity, SoundError)
        : FRedFactionGlobalSoundRuntime::PlayPositionedEvent(
            this,
            1,
            GetActorLocation(),
            SoundError);
    if (!bPlayed)
    {
        UE_LOG(
            LogRedFactionWeaponPickup,
            Warning,
            TEXT("Unable to present RF pickup-reactivation sound event 1 for %s: %s"),
            *GetNameSafe(this),
            *SoundError);
    }
}

void ARedFactionWeaponPickupActor::SetMoverPickupEnabled(bool bEnabled)
{
    if (IsMoverPickupEnabled() == bEnabled) return;
    if (bDecodedSelectedWeaponDrop || NativeItemSnapshot.IsValid())
    {
        AdvanceNativeItemInstanceRevision();
        if (bEnabled) DecodedItemFlags &= ~1u;
        else DecodedItemFlags |= 1u;
        if (HasAuthority()) ForceNetUpdate();
    }
    else bMoverPickupEnabled = bEnabled;
    InvalidateAltAIReservation();
    // Preserve presentation, overlap registration and respawn timers. Receipt
    // runs on the next world frame so an existing occupant need not exit/reenter.
    if (bEnabled) QueueMoverCollectionCheck();
}

void ARedFactionWeaponPickupActor::SetMissionInactive(const bool bInactive)
{
    if (bPickupRuntimeEndedPlay || IsActorBeingDestroyed()) return;
    if (NativeItemSnapshot.IsValid()) AdvanceNativeItemInstanceRevision();
    // The common inactive bit is also the item's respawn visibility state.
    // Explicit reactivation does not cancel its separate respawn timer.
    SetPickupPresentationActive(!bInactive);
    if (auto* LevelActor = Cast<ARedFactionImportedLevelActor>(GetOwner()))
        LevelActor->CommitDecodedPickupState(this);
    if (!bInactive)
    {
        QueueDecodedDropPublication();
        QueueMoverCollectionCheck();
    }
}

void ARedFactionWeaponPickupActor::QueueMoverCollectionCheck()
{
    if (!GetWorld() || !IsMoverPickupEnabled() || bPickupPaused || bPickupRuntimeEndedPlay ||
        !bPickupActive || bDecodedDropPublicationPending) return;
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
    {
        if (!PickupSphereComponent || !IsMoverPickupEnabled() || bPickupPaused || bPickupRuntimeEndedPlay ||
            !bPickupActive || bDecodedDropPublicationPending) return;
        TArray<AActor*> Occupants; PickupSphereComponent->GetOverlappingActors(Occupants, ARedFactionBrowserCharacter::StaticClass());
        for (auto* Occupant : Occupants)
        {
            HandlePickupOverlap(PickupSphereComponent, Occupant, nullptr, 0, false, FHitResult());
            if (IsActorBeingDestroyed() || !bPickupActive) break;
        }
    }));
}

void ARedFactionWeaponPickupActor::SetPickupPaused(const bool bPaused)
{
    if (bPickupPaused == bPaused)
    {
        return;
    }

    if (NativeItemSnapshot.IsValid()) AdvanceNativeItemInstanceRevision();
    bPickupPaused = bPaused;
    if (!bPaused)
    {
        QueueDecodedDropPublication();
        QueueMoverCollectionCheck();
    }
    InvalidateAltAIReservation();
    if (bPickupPendingWorldReentry && bRetainedRespawnTimerScheduled)
    {
        bRetainedRespawnTimerPaused = bPaused;
    }

    if (UWorld* World = GetWorld())
    {
        if (RespawnTimerHandle.IsValid())
        {
            if (bPickupPaused)
            {
                World->GetTimerManager().PauseTimer(RespawnTimerHandle);
            }
            else
            {
                World->GetTimerManager().UnPauseTimer(RespawnTimerHandle);
            }
        }
    }

    if (GetNetMode() != NM_Client && bRespawnPending)
    {
        bRespawnTimerPaused = bPickupPaused;
        if (ARedFactionImportedLevelActor* LevelActor =
                Cast<ARedFactionImportedLevelActor>(GetOwner()))
        {
            LevelActor->CommitDecodedPickupState(this);
        }
    }

    if (bPickupActive)
    {
        SetActorTickEnabled(!bPickupRuntimeEndedPlay && !bPickupPaused && !bDecodedDropPublicationPending &&
            (bSpinAndHover || (NativeItemSnapshot.IsValid() && bRespawnPending && FRedFactionNativeDeadline::IsArmed(NativeRespawnDeadline))));
    }
}

void ARedFactionWeaponPickupActor::RefreshGraphicsPipelineVisual()
{
    RefreshGraphicsPipelineVisual(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionWeaponPickupActor::ApplyNonWorldLighting(
    const ARedFactionImportedLevelActor* OriginalLighting)
{
    ARedFactionImportedLevelActor::ApplyNonWorldVertexColors(
        PickupMeshComponent, PickupVisualSections, OriginalLighting);
}

void ARedFactionWeaponPickupActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (PickupMeshComponent &&
        PickupMeshComponent->GetNumSections() > 0 &&
        !PickupVisualSections.IsEmpty())
    {
        FString RefreshError;
        if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
                this,
                PickupMeshComponent,
                PickupVisualSections,
                RefreshError,
                GraphicsPipeline))
        {
            UE_LOG(
                LogRedFactionWeaponPickup,
                Warning,
                TEXT("Unable to refresh pickup PBR materials for %s: %s"),
                *GetNameSafe(this),
                *RefreshError);
        }
        else if (GraphicsPipeline != ERedFactionGraphicsPipeline::Original)
        {
            ApplyNonWorldLighting(nullptr);
        }
        return;
    }

    // Recover a legacy/uninitialized presentation once. Normal Experience
    // transitions retain decoded sections and only rebind materials.
    RefreshVisual(GraphicsPipeline);
}

void ARedFactionWeaponPickupActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    RefreshGraphicsPipelineVisual(NewPipeline);
}
