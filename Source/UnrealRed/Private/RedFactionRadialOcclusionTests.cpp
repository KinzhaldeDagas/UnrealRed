#include "RedFactionWeaponProjectileActor.h"
#include "RedFactionRealLevelTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedMeshActor.h"
#include "RedFactionInstallSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionRadialOcclusionRuntimeTest,
    "UnrealRed.Weapon.RadialOcclusionRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRadialOcclusionRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FString InstallRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("RFInstallDir="), InstallRoot))
    {
        AddError(TEXT("RadialOcclusionRuntime requires -RFInstallDir=<selected installation>."));
        return false;
    }
    struct FScopedRadialOcclusionWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FScopedRadialOcclusionWorld()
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
        }
    } Fixture;
    Fixture.Instance = NewObject<UGameInstance>(GEngine);
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_radial_occlusion_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    UWorld* World = Fixture.World;
    auto* Install = Fixture.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    FString Error;
    if (!World || !Install || !Install->SetRuntimeInstallRootOverride(InstallRoot, Error))
    {
        AddError(Error.IsEmpty() ? TEXT("The radial-occlusion world failed to initialize.") : Error);
        return false;
    }
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    World->GetWorldSettings()->NotifyBeginPlay();
    World->TimeSeconds = 100.0;

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FVector Origin(0, 0, 96);
    const FVector TargetLocation = Origin + FVector(200, 0, 0);
    const FVector ForegroundLocation = Origin + FVector(100, 0, 0);
    // COMMON body identities need an imported level with published geometry.
    FString DisplacedLevelError;
    if (!TestNotNull(TEXT("A displaced retail level publishes COMMON ownership"),
        RedFactionRealLevelTest::SpawnDisplacedRetailLevel(World, DisplacedLevelError))) { AddError(DisplacedLevelError); return false; }
    auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>(TargetLocation, FRotator::ZeroRotator, Spawn);
    auto* BodyBlocker = World->SpawnActor<ARedFactionBrowserCharacter>(ForegroundLocation, FRotator::ZeroRotator, Spawn);
    auto* Emitter = World->SpawnActor<ARedFactionWeaponProjectileActor>(Spawn);
    auto* ProjectileBlocker = World->SpawnActor<ARedFactionWeaponProjectileActor>(ForegroundLocation, FRotator::ZeroRotator, Spawn);
    if (!Target || !BodyBlocker || !Emitter || !ProjectileBlocker)
    {
        AddError(TEXT("The radial-occlusion character/projectile actors failed to spawn."));
        return false;
    }
    for (auto* Body : {Target, BodyBlocker})
    {
        if (!TestTrue(TEXT("Selected-install initialization creates a live damage target"),
            Body->HasActorBegunPlay() && Body->IsAltAICombatTargetAvailable())) { return false; }
        Body->SetActorTickEnabled(false);
        Body->GetCharacterMovement()->SetComponentTickEnabled(false);
        Body->GetCapsuleComponent()->SetCapsuleSize(20, 96);
        Body->GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Body->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
        Body->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        // Keep class damage factors independent of the selected-install body.
        // This is a standalone authority world, not network transport coverage.
        Body->SetWeaponMultiplayerRules(true);
        Body->CurrentLife = Body->MaximumLife = 1000.0f;
        Body->CurrentArmor = Body->MaximumArmor = 0.0f;
    }
    for (auto* Projectile : {Emitter, ProjectileBlocker})
    {
        Projectile->SetActorTickEnabled(false);
        Projectile->ProjectileMovementComponent->SetComponentTickEnabled(false);
        Projectile->CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    ProjectileBlocker->CollisionSphereComponent->SetSphereRadius(12);
    ProjectileBlocker->CollisionSphereComponent->SetCollisionObjectType(ECC_WorldDynamic);
    ProjectileBlocker->CollisionSphereComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
    ProjectileBlocker->CollisionSphereComponent->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

    // Configure a genuine clutter owner through the public production ingress.
    // Its registered sphere is explicit fixture geometry; no asset loader or
    // decoded mover import is claimed by this collision-family regression.
    auto* Clutter = World->SpawnActorDeferred<ARedFactionImportedMeshActor>(
        ARedFactionImportedMeshActor::StaticClass(), FTransform(ForegroundLocation),
        nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("The clutter occluder spawns"), Clutter)) { return false; }
    Clutter->bImportOnBeginPlay = false;
    Clutter->FinishSpawning(FTransform(ForegroundLocation));
    FRedFactionClutterClassDefinition ClutterDefinition;
    ClutterDefinition.ClassName = TEXT("radial_occlusion_fixture");
    ClutterDefinition.Life = 1000.0f;
    ClutterDefinition.bCollideWeapon = true;
    ClutterDefinition.bCollideObject = true;
    if (!TestTrue(TEXT("The clutter owner enters the real decoded damage family"),
        Clutter->ConfigureDecodedClutter(0, 94001, ClutterDefinition, nullptr,
            1000.0f, false, FString(), INDEX_NONE, Error) && Clutter->IsDecodedClutterDamageCandidate()))
    {
        AddError(Error);
        return false;
    }
    Clutter->ProceduralMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    auto* ClutterSphere = NewObject<USphereComponent>(Clutter);
    ClutterSphere->SetupAttachment(Clutter->ProceduralMeshComponent);
    ClutterSphere->SetSphereRadius(12);
    ClutterSphere->SetCollisionObjectType(ECC_WorldDynamic);
    ClutterSphere->SetCollisionResponseToAllChannels(ECR_Ignore);
    ClutterSphere->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    ClutterSphere->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ClutterSphere->RegisterComponent();
    Clutter->CollisionSphereComponents.Add(ClutterSphere);

    auto* Wall = World->SpawnActor<AActor>(Spawn);
    if (!TestNotNull(TEXT("The independent world-geometry owner spawns"), Wall)) { return false; }
    auto* WallBox = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(WallBox);
    WallBox->SetBoxExtent(FVector(5, 100, 100));
    WallBox->SetMobility(EComponentMobility::Static);
    WallBox->SetCollisionObjectType(ECC_WorldStatic);
    WallBox->SetCollisionResponseToAllChannels(ECR_Ignore);
    WallBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    WallBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Wall->SetActorLocation(Origin + FVector(170, 0, 0));
    WallBox->RegisterComponent();

    const auto DisableForeground = [&]()
    {
        BodyBlocker->SetActorEnableCollision(false);
        Clutter->SetActorEnableCollision(false);
        ProjectileBlocker->SetActorEnableCollision(false);
        WallBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    };
    const auto RawTrace = [&](AActor* Expected, const bool bIgnoreForeground)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(RedFactionRadialOcclusionFixture), true, Emitter);
        Query.AddIgnoredActor(Target);
        if (bIgnoreForeground)
        {
            Query.AddIgnoredActor(BodyBlocker);
            Query.AddIgnoredActor(Clutter);
            Query.AddIgnoredActor(ProjectileBlocker);
        }
        FHitResult Hit;
        const bool bHit = World->LineTraceSingleByChannel(
            Hit, Origin, TargetLocation, ECC_Visibility, Query);
        return Expected ? bHit && Hit.GetActor() == Expected : !bHit;
    };
    const auto ApplyRadial = [&](const TCHAR* Label, const float ExpectedLife)
    {
        Target->CurrentLife = 1000.0f;
        Target->CurrentArmor = 0.0f;
        ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(
            World, Emitter, nullptr, Origin, 500.0f, 20.0f, TEXT("explosive"), 1.0f, 0.0f);
        TestTrue(Label, FMath::IsNearlyEqual(Target->CurrentLife, ExpectedLife, 0.0001f));
    };
    DisableForeground();
    if (!TestTrue(TEXT("The unobstructed control has no accidental Visibility blocker"), RawTrace(nullptr, false))) { return false; }
    ApplyRadial(TEXT("Unobstructed actual radial damage keeps 200/500 cm linear falloff"), 988.0f);

    BodyBlocker->SetActorEnableCollision(true);
    if (!TestTrue(TEXT("Ordinary Visibility genuinely hits the intervening living body"), RawTrace(BodyBlocker, false))) { return false; }
    ApplyRadial(TEXT("An intervening character does not shield the radial target"), 988.0f);
    DisableForeground();
    Clutter->SetActorEnableCollision(true);
    if (!TestTrue(TEXT("Ordinary Visibility genuinely hits the configured clutter sphere"), RawTrace(Clutter, false))) { return false; }
    ApplyRadial(TEXT("An intervening clutter object does not shield the radial target"), 988.0f);
    DisableForeground();
    ProjectileBlocker->SetActorEnableCollision(true);
    ProjectileBlocker->CollisionSphereComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    if (!TestTrue(TEXT("Ordinary Visibility genuinely hits the intervening projectile sphere"), RawTrace(ProjectileBlocker, false))) { return false; }
    ApplyRadial(TEXT("An intervening projectile does not shield the radial target"), 988.0f);

    BodyBlocker->SetActorLocation(Origin + FVector(50, 0, 0));
    Clutter->SetActorLocation(Origin + FVector(90, 0, 0));
    ProjectileBlocker->SetActorLocation(Origin + FVector(130, 0, 0));
    BodyBlocker->SetActorEnableCollision(true);
    Clutter->SetActorEnableCollision(true);
    if (!TestTrue(TEXT("The multiple-contact ray starts with the living body"), RawTrace(BodyBlocker, false))) { return false; }
    ApplyRadial(TEXT("All three non-geometry families are skipped in one ray"), 988.0f);
    WallBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    if (!TestTrue(TEXT("The physical wall remains behind all ignored actors"), RawTrace(Wall, true))) { return false; }
    ApplyRadial(TEXT("Retracing behind ignored actors still finds blocking world geometry"), 1000.0f);

    DisableForeground();
    WallBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    if (!TestTrue(TEXT("Ordinary Visibility hits the static world-geometry control"), RawTrace(Wall, false))) { return false; }
    ApplyRadial(TEXT("Static world geometry still shields the target"), 1000.0f);
    WallBox->SetMobility(EComponentMobility::Movable);
    WallBox->SetCollisionObjectType(ECC_WorldDynamic);
    if (!TestTrue(TEXT("Ordinary Visibility hits the movable WorldDynamic geometry control"), RawTrace(Wall, false))) { return false; }
    ApplyRadial(TEXT("Movable geometry is not mistaken for an ignored damage actor"), 1000.0f);
    WallBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ApplyRadial(TEXT("Removing the movable obstruction restores the original falloff"), 988.0f);

    // Exercise the clutter recipient branch as well as the character branch.
    // A fresh pool prevents the preceding radial controls from hiding a miss.
    DisableForeground();
    Target->SetActorEnableCollision(false);
    Target->SetActorLocation(Origin + FVector(0, 1000, 0));
    BodyBlocker->SetActorLocation(ForegroundLocation);
    BodyBlocker->SetActorEnableCollision(true);
    Clutter->SetActorLocation(TargetLocation);
    Clutter->SetActorEnableCollision(true);
    Clutter->CurrentClutterLife = 1000.0f;
    if (!TestTrue(TEXT("The clutter recipient is behind an actual blocking character contact"), RawTrace(BodyBlocker, false))) { return false; }
    ARedFactionWeaponProjectileActor::ApplyDecodedRadialDamage(
        World, Emitter, nullptr, Origin, 500.0f, 20.0f, TEXT("explosive"), 1.0f, 0.0f);
    TestTrue(TEXT("Clutter recipients use the same geometry-only occlusion admission"),
        FMath::IsNearlyEqual(Clutter->CurrentClutterLife, 988.0f, 0.0001f));

    AddInfo(TEXT("Actual radial pool mutation and complex Visibility: character/clutter/projectile foreground ignored; multiple contacts retraced; static and movable generic geometry retained. Synthetic blocker geometry; no decoded mover import or network transport claim."));
    return !HasAnyErrors();
}
#endif
