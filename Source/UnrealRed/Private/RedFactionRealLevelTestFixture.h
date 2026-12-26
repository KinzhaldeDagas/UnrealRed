#pragma once

// Shared automation fixture for tests that need the native import, COMMON
// lifetime and constructor ownership that only a real retail level provides.
// It imports a stock level from -RFInstallDir in a standalone world and
// spawns its authored characters through the production spawner.

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionBrowserCharacter.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionInstallSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"

struct FRedFactionRealLevelTestAccess
{
    static void SpawnAuthored(ARedFactionBrowserPlayerController* Controller, ARedFactionImportedLevelActor* Level)
    {
        Controller->SpawnEnemyCharactersForLevel(Level);
    }
};

// COMMON body identities, which damage and native combat paths require, are
// only issued once a level has published imported geometry. For fixtures with
// their own synthetic layout, import a retail level 10 km below the test area:
// its geometry is published but cannot affect the fixture's traces.
namespace RedFactionRealLevelTest
{
    inline const FVector DisplacedLevelLocation(0.0, 0.0, -1000000.0);

    inline bool ImportDisplacedRetailLevel(ARedFactionImportedLevelActor* Level, FString& OutError,
        const TCHAR* LevelFile = TEXT("l1s1.rfl"))
    {
        if (!Level) { OutError = TEXT("No level actor to import into."); return false; }
        Level->bImportOnBeginPlay = false;
        Level->VirtualLevelFileName = LevelFile;
        Level->bSpawnLevelLights = false;
        Level->bSpawnAmbientSounds = false;
        Level->bSpawnWeaponPickups = false;
        Level->bSpawnClutterActors = false;
        Level->bBuildImportedSceneInteractions = false;
        Level->bApplyImportedEnvironmentLighting = false;
        Level->bSpawnSkyAtmosphereForImportedLevels = false;
        Level->bBuildNavMeshOnImport = false;
        Level->SetActorLocation(DisplacedLevelLocation);
        return Level->ImportNow(OutError);
    }

    inline ARedFactionImportedLevelActor* SpawnDisplacedRetailLevel(UWorld* World, FString& OutError,
        const TCHAR* LevelFile = TEXT("l1s1.rfl"))
    {
        auto* Level = World->SpawnActorDeferred<ARedFactionImportedLevelActor>(
            ARedFactionImportedLevelActor::StaticClass(), FTransform(DisplacedLevelLocation), nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Level) { OutError = TEXT("Could not spawn the displaced retail level."); return nullptr; }
        Level->bImportOnBeginPlay = false;
        UGameplayStatics::FinishSpawningActor(Level, FTransform(DisplacedLevelLocation));
        return ImportDisplacedRetailLevel(Level, OutError, LevelFile) ? Level : nullptr;
    }

    // Native weapon slots, idle timers and event ownership belong to a source
    // entity that the published level knows and has bound to this body.
    inline bool BindSourceEntity(ARedFactionImportedLevelActor* Level, ARedFactionBrowserCharacter* Body,
        const FRedFactionLevelEntity& Source)
    {
        if (!Level || !Body) return false;
        Level->ImportedLevel.Entities.Add(Source);
        return Level->RegisterRuntimeCharacterForImportedEntity(Source.EntityUid, Body);
    }
}

struct FRedFactionRealLevelFixture
{
    struct FBound
    {
        ARedFactionBrowserCharacter* Character = nullptr;
        int64 EntityUid = 0;
        int32 Ordinal = INDEX_NONE;
    };

    UGameInstance* Instance = nullptr;
    UWorld* World = nullptr;
    ARedFactionImportedLevelActor* Level = nullptr;
    ARedFactionBrowserPlayerController* Controller = nullptr;
    TArray<FBound> Bound;

    bool Initialize(const TCHAR* LevelFile, FString& OutError, bool bSpawnAuthored = true)
    {
        FString InstallRoot;
        if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
        {
            OutError = TEXT("Real-level fixtures require -RFInstallDir=<selected Red Faction installation>.");
            return false;
        }
        Instance = NewObject<UGameInstance>(GEngine);
        Instance->InitializeStandalone(FName(*FString::Printf(
            TEXT("rf_real_level_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
        World = Instance->GetWorld();
        auto* Install = Instance->GetSubsystem<URedFactionInstallSubsystem>();
        if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, OutError))
        {
            if (OutError.IsEmpty()) OutError = TEXT("No standalone fixture world or install subsystem.");
            return false;
        }
        World->InitializeActorsForPlay(FURL());
        World->BeginPlay();
        Level = World->SpawnActorDeferred<ARedFactionImportedLevelActor>(
            ARedFactionImportedLevelActor::StaticClass(), FTransform::Identity, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        Level->bImportOnBeginPlay = false;
        Level->VirtualLevelFileName = LevelFile;
        Level->bSpawnLevelLights = false;
        Level->bSpawnAmbientSounds = false;
        Level->bApplyImportedEnvironmentLighting = false;
        Level->bSpawnSkyAtmosphereForImportedLevels = false;
        Level->bBuildNavMeshOnImport = false;
        UGameplayStatics::FinishSpawningActor(Level, FTransform::Identity);
        if (!Level->ImportNow(OutError)) return false;
        Controller = World->SpawnActor<ARedFactionBrowserPlayerController>();
        if (!Controller) { OutError = TEXT("No fixture spawn controller."); return false; }
        if (bSpawnAuthored) SpawnAuthored();
        return true;
    }

    void SpawnAuthored()
    {
        FRedFactionRealLevelTestAccess::SpawnAuthored(Controller, Level);
        Bound.Reset();
        for (int32 Ordinal = 0; Ordinal < Level->ImportedLevel.Entities.Num(); ++Ordinal)
        {
            const int64 Uid = Level->ImportedLevel.Entities[Ordinal].EntityUid;
            if (auto* Character = Level->ResolveRuntimeCharacterForImportedEntity(Uid))
                Bound.Add({Character, Uid, Ordinal});
        }
        // Mission-active living characters first: some retail rows start
        // inactive, and those are not admitted as combat participants.
        Bound.StableSort([](const FBound& A, const FBound& B)
        {
            const bool AUsable = !A.Character->IsMissionInactive() && !A.Character->IsCombatDead();
            const bool BUsable = !B.Character->IsMissionInactive() && !B.Character->IsCombatDead();
            return AUsable && !BUsable;
        });
    }

    // Appends an authored event and registers its dispatch index.
    FRedFactionLevelEvent& AddEvent(const int64 EventUid, const ERedFactionLevelEventKind Kind, const TCHAR* TypeName)
    {
        const int32 Index = Level->ImportedLevel.Events.Num();
        FRedFactionLevelEvent& Event = Level->ImportedLevel.Events.AddDefaulted_GetRef();
        Event.EventUid = EventUid;
        Event.Kind = Kind;
        Event.TypeName = TypeName;
        Level->ImportedLightingEventIndexByUid.Add(EventUid, Index);
        return Event;
    }

    FRedFactionLevelEvent& Event(const int64 EventUid)
    {
        return Level->ImportedLevel.Events[Level->ImportedLightingEventIndexByUid.FindChecked(EventUid)];
    }

    ~FRedFactionRealLevelFixture()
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
};
#endif
