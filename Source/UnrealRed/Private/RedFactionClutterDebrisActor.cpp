#include "RedFactionClutterDebrisActor.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionCasingLitter.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionMaterialPhysics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionPBRMaterialLibrary.h"
#include "UObject/StrongObjectPtr.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionClutterDebris, Log, All);

namespace
{
    constexpr float RetailUnitsToUnrealCentimeters = 100.0f;
    constexpr float RetailDebrisMinimumLifetimeSeconds = 0.4f;
    constexpr float RetailClutterDebrisMaximumLifetimeSeconds = 4.0f;
    constexpr float RetailMaximumSupportedDebrisLifetimeSeconds = 10.0f;
    constexpr int32 RetailMaximumPhysicalDebrisObjects = 50;
    constexpr double DebrisBounceSoundCooldownSeconds = 0.08;

    struct FDecodedClutterDebrisLaunch
    {
        FVector LinearVelocity = FVector::ZeroVector;
        FVector AngularVelocityDegrees = FVector::ZeroVector;
        float LifetimeSeconds = RetailDebrisMinimumLifetimeSeconds;
    };

    FDecodedClutterDebrisLaunch ResolveDecodedClutterDebrisLaunch(
        const FVector& PieceLocalOrigin,
        const FTransform& SourceTransform,
        const float DebrisVelocityRfUnits,
        FRandomStream& RandomStream,
        const float MaximumLifetimeSeconds =
            RetailClutterDebrisMaximumLifetimeSeconds)
    {
        FDecodedClutterDebrisLaunch Launch;
        const float SafeDebrisVelocity = FMath::IsFinite(DebrisVelocityRfUnits)
            ? FMath::Max(DebrisVelocityRfUnits, 0.0f)
            : 0.0f;

        // sub_419200 normalizes the authored piece-center vector, rotates it
        // by the source orientation, and writes DebrisVelocity to setup +108:
        // the runtime linear-velocity vector copied to physics state +188.
        Launch.LinearVelocity = SourceTransform.TransformVectorNoScale(
            PieceLocalOrigin).GetSafeNormal() *
            SafeDebrisVelocity * RetailUnitsToUnrealCentimeters;

        // Its independent random unit vector is scaled by [1,4] times the
        // authored velocity and written to setup +120 (angular velocity).
        const float AngularSpeedRadians = FMath::Min(
            RandomStream.FRandRange(1.0f, 4.0f) * SafeDebrisVelocity,
            RedFactionDebrisMaximumAngularSpeedRadians);
        Launch.AngularVelocityDegrees =
            RandomStream.VRand() * FMath::RadiansToDegrees(AngularSpeedRadians);

        // sub_419200 samples [a4/10,a4]. Clutter passes 4000 ms while the
        // entity death finalizer passes 10000 ms to this same path.
        const float SafeMaximumLifetimeSeconds = FMath::Clamp(
            FMath::IsFinite(MaximumLifetimeSeconds)
                ? MaximumLifetimeSeconds
                : RetailClutterDebrisMaximumLifetimeSeconds,
            RetailDebrisMinimumLifetimeSeconds,
            RetailMaximumSupportedDebrisLifetimeSeconds);
        Launch.LifetimeSeconds = RandomStream.FRandRange(
            SafeMaximumLifetimeSeconds * 0.1f,
            SafeMaximumLifetimeSeconds);
        return Launch;
    }

    bool BuildDecodedClutterDebrisPieceAsset(
        const FRedFactionMeshAsset& SourceMeshAsset,
        const int32 SourceSubmeshIndex,
        FRedFactionMeshAsset& OutPieceMeshAsset,
        TArray<FVector>& OutCollisionCorners,
        FString& OutError)
    {
        if (!SourceMeshAsset.Submeshes.IsValidIndex(SourceSubmeshIndex))
        {
            OutError = TEXT("The authored debris submesh index is invalid.");
            return false;
        }

        FRedFactionMeshSubmesh PieceSubmesh =
            SourceMeshAsset.Submeshes[SourceSubmeshIndex];
        const FVector PieceOrigin = PieceSubmesh.BoundsOrigin;
        FBox PieceBounds(EForceInit::ForceInit);
        for (FRedFactionMeshLodModel& Lod : PieceSubmesh.Lods)
        {
            for (FRedFactionMeshSection& Section : Lod.Sections)
            {
                for (FVector& Position : Section.Positions)
                {
                    Position -= PieceOrigin;
                    if (!Position.ContainsNaN())
                    {
                        PieceBounds += Position;
                    }
                }
            }
        }

        if (!PieceBounds.IsValid)
        {
            OutError = TEXT("The authored debris submesh has no finite geometry.");
            return false;
        }

        PieceSubmesh.BoundsOrigin = FVector::ZeroVector;
        PieceSubmesh.BoundsMin = PieceBounds.Min;
        PieceSubmesh.BoundsMax = PieceBounds.Max;
        PieceSubmesh.BoundsRadius = PieceBounds.GetExtent().Size();

        OutPieceMeshAsset = SourceMeshAsset;
        OutPieceMeshAsset.Submeshes.Reset(1);
        OutPieceMeshAsset.Submeshes.Add(MoveTemp(PieceSubmesh));
        OutPieceMeshAsset.CollisionSpheres.Reset();

        FVector CollisionMin = PieceBounds.Min;
        FVector CollisionMax = PieceBounds.Max;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            if (CollisionMax[Axis] - CollisionMin[Axis] < 1.0f)
            {
                const float Center =
                    (CollisionMin[Axis] + CollisionMax[Axis]) * 0.5f;
                CollisionMin[Axis] = Center - 0.5f;
                CollisionMax[Axis] = Center + 0.5f;
            }
        }

        OutCollisionCorners.Reset(8);
        for (int32 CornerIndex = 0; CornerIndex < 8; ++CornerIndex)
        {
            OutCollisionCorners.Add(FVector(
                (CornerIndex & 1) != 0 ? CollisionMax.X : CollisionMin.X,
                (CornerIndex & 2) != 0 ? CollisionMax.Y : CollisionMin.Y,
                (CornerIndex & 4) != 0 ? CollisionMax.Z : CollisionMin.Z));
        }

        OutError.Reset();
        return true;
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionClutterDebrisLaunchContractTest,
    "UnrealRed.Combat.ClutterDebrisLaunchContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionClutterDebrisLaunchContractTest::RunTest(
    const FString& Parameters)
{
    FRandomStream RandomStream(0x419200);
    const FDecodedClutterDebrisLaunch Launch =
        ResolveDecodedClutterDebrisLaunch(
            FVector(3.0f, 4.0f, 0.0f),
            FTransform::Identity,
            8.0f,
            RandomStream);
    TestTrue(
        TEXT("Authored debris velocity becomes outward RF-units-per-second motion"),
        FMath::IsNearlyEqual(Launch.LinearVelocity.Size(), 800.0f, 0.01f));
    TestTrue(
        TEXT("The random angular vector stays inside RF's 15 rad/s physics cap"),
        Launch.AngularVelocityDegrees.Size() <=
            FMath::RadiansToDegrees(15.0f) + 0.01f);
    TestTrue(
        TEXT("The random angular vector retains at least one authored velocity multiple"),
        Launch.AngularVelocityDegrees.Size() >=
            FMath::RadiansToDegrees(8.0f) - 0.01f);
    TestTrue(
        TEXT("Clutter debris lifetime remains inside the decoded 0.4-4.0 second interval"),
        Launch.LifetimeSeconds >= RetailDebrisMinimumLifetimeSeconds &&
            Launch.LifetimeSeconds <= RetailClutterDebrisMaximumLifetimeSeconds);

    FRandomStream EntityRandomStream(0x420790);
    const FDecodedClutterDebrisLaunch EntityLaunch =
        ResolveDecodedClutterDebrisLaunch(
            FVector(3.0f, 4.0f, 0.0f),
            FTransform::Identity,
            8.0f,
            EntityRandomStream,
            RetailMaximumSupportedDebrisLifetimeSeconds);
    TestTrue(
        TEXT("Entity death debris lifetime remains inside the decoded 1.0-10.0 second interval"),
        EntityLaunch.LifetimeSeconds >= 1.0f &&
            EntityLaunch.LifetimeSeconds <=
                RetailMaximumSupportedDebrisLifetimeSeconds);

    const FRedFactionMaterialPhysics& MetalPhysics =
        GetRedFactionMaterialPhysics(ResolveRedFactionMaterialName(TEXT("METAL")));
    TestEqual(
        TEXT("Authored Metal retains retail restitution"),
        MetalPhysics.Elasticity,
        0.6f);
    TestEqual(
        TEXT("Authored Metal retains retail friction"),
        MetalPhysics.Friction,
        0.1f);
    TestEqual(
        TEXT("Authored Metal retains retail density"),
        MetalPhysics.DensityKilogramsPerCubicMeter,
        1500.0f);
    const FRedFactionMaterialPhysics& UnknownPhysics =
        GetRedFactionMaterialPhysics(
            ResolveRedFactionMaterialName(TEXT("unknown material")));
    TestEqual(
        TEXT("Unknown material names retain retail Default coefficients"),
        UnknownPhysics.DensityKilogramsPerCubicMeter,
        2500.0f);

    FRedFactionMeshAsset SourceMeshAsset;
    FRedFactionMeshSubmesh& SourceSubmesh =
        SourceMeshAsset.Submeshes.AddDefaulted_GetRef();
    SourceSubmesh.BoundsOrigin = FVector(10.0f, 0.0f, 0.0f);
    FRedFactionMeshLodModel& SourceLod =
        SourceSubmesh.Lods.AddDefaulted_GetRef();
    FRedFactionMeshSection& SourceSection =
        SourceLod.Sections.AddDefaulted_GetRef();
    SourceSection.Positions = {
        FVector(9.0f, -2.0f, 0.0f),
        FVector(11.0f, -2.0f, 0.0f),
        FVector(10.0f, 2.0f, 1.0f),
    };
    SourceSection.Indices = {0, 1, 2};

    FRedFactionMeshAsset PieceMeshAsset;
    TArray<FVector> CollisionCorners;
    FString PieceError;
    TestTrue(
        TEXT("One authored submesh can be isolated as one physical piece"),
        BuildDecodedClutterDebrisPieceAsset(
            SourceMeshAsset,
            0,
            PieceMeshAsset,
            CollisionCorners,
            PieceError));
    TestEqual(
        TEXT("The isolated piece keeps one submesh"),
        PieceMeshAsset.Submeshes.Num(),
        1);
    TestEqual(
        TEXT("The isolated piece receives an eight-corner Chaos hull"),
        CollisionCorners.Num(),
        8);
    if (!PieceMeshAsset.Submeshes.IsEmpty() &&
        !PieceMeshAsset.Submeshes[0].Lods.IsEmpty() &&
        !PieceMeshAsset.Submeshes[0].Lods[0].Sections.IsEmpty())
    {
        TestTrue(
            TEXT("Piece vertices are centered around the decoded submesh origin"),
            PieceMeshAsset.Submeshes[0].Lods[0].Sections[0].Positions[0].Equals(
                FVector(-1.0f, -2.0f, 0.0f),
                0.001f));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionClutterDebrisPipelineToggleTest,
    "UnrealRed.Graphics.ClutterDebrisPipelineToggle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionClutterDebrisPipelineToggleTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);

    struct FScopedDebrisPipelineWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;

        ~FScopedDebrisPipelineWorld()
        {
            URedFactionImportLibrary::ResetRuntimePreviewCaches();
            if (GameInstance)
            {
                GameInstance->Shutdown();
            }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    } Fixture;

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(
        FName(*FString::Printf(
            TEXT("ClutterDebrisPipeline_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(
            TEXT("The clutter-debris toggle fixture has a game world"),
            Fixture.World))
    {
        return false;
    }

    URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
        Fixture.GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    if (!TestNotNull(
            TEXT("The clutter-debris toggle fixture has a graphics subsystem"),
            GraphicsSubsystem))
    {
        return false;
    }
    GraphicsSubsystem->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();

    TStrongObjectPtr<URedFactionPBRMaterialLibrary> PublishedLibrary(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary"),
            nullptr,
            LOAD_NoRedirects));
    if (!TestNotNull(
            TEXT("The debris toggle fixture loads the shipped PBR library"),
            PublishedLibrary.Get()) ||
        !TestTrue(
            TEXT("The shipped PBR library contains an eligible texture binding"),
            PublishedLibrary->Entries.Num() > 0))
    {
        return false;
    }
    const FRedFactionPBRMaterialLibraryEntry& PublishedEntry =
        PublishedLibrary->Entries[0];
    UTexture2D* SyntheticRetailTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            *FString::Printf(
                TEXT("The debris fixture primes an isolated retail texture: %s"),
                *PrimeError),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                PublishedEntry.LogicalName,
                SyntheticRetailTexture,
                PrimeError)))
    {
        return false;
    }

    FRedFactionMeshAsset SourceMeshAsset;
    SourceMeshAsset.LogicalFileName = TEXT("synthetic_clutter_debris.v3m");
    FRedFactionMeshSubmesh& SourceSubmesh =
        SourceMeshAsset.Submeshes.AddDefaulted_GetRef();
    SourceSubmesh.BoundsOrigin = FVector(10.0f, 0.0f, 0.0f);
    FRedFactionMeshLodModel& SourceLod =
        SourceSubmesh.Lods.AddDefaulted_GetRef();
    FRedFactionMeshSection& SourceSection =
        SourceLod.Sections.AddDefaulted_GetRef();
    SourceSection.TextureName = PublishedEntry.LogicalName;
    SourceSection.Positions = {
        FVector(9.0f, -2.0f, 0.0f),
        FVector(11.0f, -2.0f, 0.0f),
        FVector(10.0f, 2.0f, 1.0f),
    };
    SourceSection.Indices = {0, 1, 2};
    SourceSection.Normals.Init(FVector::UpVector, 3);
    SourceSection.UV0 = {
        FVector2D(0.0f, 0.0f),
        FVector2D(1.0f, 0.0f),
        FVector2D(0.5f, 1.0f),
    };

    const FTransform SpawnTransform(
        FRotator(0.0f, 25.0f, 0.0f),
        FVector(100.0f, 200.0f, 1000.0f));
    ARedFactionClutterDebrisActor* DebrisActor =
        Fixture.World->SpawnActorDeferred<ARedFactionClutterDebrisActor>(
            ARedFactionClutterDebrisActor::StaticClass(),
            SpawnTransform,
            nullptr,
            nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(
            TEXT("A deferred clutter-debris actor is created"),
            DebrisActor))
    {
        return false;
    }

    const FVector ExpectedLinearVelocity(120.0f, -40.0f, 30.0f);
    const FVector ExpectedAngularVelocity(15.0f, 25.0f, -35.0f);
    FString ConfigureError;
    if (!TestTrue(
            *FString::Printf(
                TEXT("The synthetic clutter-debris piece configures: %s"),
                *ConfigureError),
            DebrisActor->ConfigureDebrisPiece(
                SourceMeshAsset,
                0,
                ExpectedLinearVelocity,
                ExpectedAngularVelocity,
                4.0f,
                FString(),
                TEXT("metal"),
                ConfigureError)))
    {
        DebrisActor->Destroy();
        return false;
    }
    UGameplayStatics::FinishSpawningActor(DebrisActor, SpawnTransform);
    if (IsValid(DebrisActor) && !DebrisActor->HasActorBegunPlay())
    {
        // Standalone automation worlds do not always dispatch BeginPlay for a
        // deferred spawn. Exercise the same runtime initialization explicitly.
        DebrisActor->DispatchBeginPlay();
    }
    if (!TestTrue(
            TEXT("The configured clutter-debris piece survives BeginPlay"),
            IsValid(DebrisActor)))
    {
        return false;
    }
    if (!TestTrue(
            TEXT("The configured clutter-debris piece completed BeginPlay"),
            DebrisActor->HasActorBegunPlay()))
    {
        DebrisActor->Destroy();
        return false;
    }

    UProceduralMeshComponent* MeshComponent = DebrisActor->ProceduralMeshComponent;
    const FProcMeshSection* InitialSection = MeshComponent
        ? MeshComponent->GetProcMeshSection(0)
        : nullptr;
    if (!TestNotNull(
            TEXT("The clutter-debris piece has one procedural section"),
            InitialSection))
    {
        DebrisActor->Destroy();
        return false;
    }

    const int32 InitialVertexCount = InitialSection->ProcVertexBuffer.Num();
    const int32 InitialIndexCount = InitialSection->ProcIndexBuffer.Num();
    UMaterialInterface* OriginalMaterial = MeshComponent->GetMaterial(0);
    UMaterialInstanceDynamic* OriginalMaterialInstance =
        Cast<UMaterialInstanceDynamic>(OriginalMaterial);
    const FTransform InitialTransform = DebrisActor->GetActorTransform();
    const FVector InitialLinearVelocity = MeshComponent->GetPhysicsLinearVelocity();
    const FVector InitialAngularVelocity =
        MeshComponent->GetPhysicsAngularVelocityInDegrees();
    const ECollisionEnabled::Type InitialCollision =
        MeshComponent->GetCollisionEnabled();
    const bool bInitiallySimulating = MeshComponent->IsSimulatingPhysics();
    const int32 InitialConvexCount = MeshComponent->ProcMeshBodySetup
        ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
        : 0;

    TestTrue(
        TEXT("A debris piece clears the inherited default driller filename"),
        DebrisActor->VirtualMeshFileName.IsEmpty());
    TestNotNull(
        TEXT("The Original pipeline assigns a debris material"),
        OriginalMaterial);
    TestNotNull(
        TEXT("The Original debris binding is a runtime material instance"),
        OriginalMaterialInstance);
    if (OriginalMaterialInstance)
    {
        TestTrue(
            TEXT("Original debris keeps StableMaterials disabled"),
            FMath::IsNearlyZero(
                OriginalMaterialInstance->K2_GetScalarParameterValue(
                    TEXT("PreviewPBREnabled"))));
        TestTrue(
            TEXT("Original debris retains the isolated retail base texture"),
            OriginalMaterialInstance->K2_GetTextureParameterValue(
                TEXT("PreviewTexture")) == SyntheticRetailTexture);
    }
    TestTrue(
        TEXT("The debris piece creates a Chaos physics state"),
        MeshComponent->IsPhysicsStateCreated());
    TestTrue(
        TEXT("The debris piece starts with Chaos simulation enabled"),
        bInitiallySimulating);
    TestEqual(
        TEXT("The debris piece starts with query-and-physics collision"),
        InitialCollision,
        ECollisionEnabled::QueryAndPhysics);
    TestTrue(
        TEXT("BeginPlay applies the configured debris linear velocity"),
        InitialLinearVelocity.Equals(ExpectedLinearVelocity, 0.01f));
    TestTrue(
        TEXT("BeginPlay applies the configured debris angular velocity"),
        InitialAngularVelocity.Equals(ExpectedAngularVelocity, 0.01f));
    TestEqual(
        TEXT("The debris piece retains one convex collision hull"),
        InitialConvexCount,
        1);
    TestFalse(
        TEXT("The Original debris profile disables dynamic-mesh shadows"),
        MeshComponent->CastShadow != 0);

    GraphicsSubsystem->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Unreal);

    const FProcMeshSection* UnrealSection = MeshComponent->GetProcMeshSection(0);
    UMaterialInterface* UnrealMaterial = MeshComponent->GetMaterial(0);
    UMaterialInstanceDynamic* UnrealMaterialInstance =
        Cast<UMaterialInstanceDynamic>(UnrealMaterial);
    UTexture2D* PublishedBaseColor =
        PublishedEntry.BaseColorTexture.LoadSynchronous();
    UTexture2D* PublishedNormal =
        PublishedEntry.NormalTexture.LoadSynchronous();
    UTexture2D* PublishedProperties =
        PublishedEntry.PropertiesTexture.LoadSynchronous();
    TestNotNull(
        TEXT("The Unreal toggle retains the procedural section"),
        UnrealSection);
    if (UnrealSection)
    {
        TestEqual(
            TEXT("The Unreal toggle preserves debris vertices"),
            UnrealSection->ProcVertexBuffer.Num(),
            InitialVertexCount);
        TestEqual(
            TEXT("The Unreal toggle preserves debris indices"),
            UnrealSection->ProcIndexBuffer.Num(),
            InitialIndexCount);
    }
    TestTrue(
        TEXT("The Unreal toggle replaces the debris material binding without rebuilding the piece"),
        UnrealMaterial && UnrealMaterial != OriginalMaterial);
    TestNotNull(
        TEXT("The Unreal debris binding is a runtime material instance"),
        UnrealMaterialInstance);
    if (UnrealMaterialInstance)
    {
        UTexture* UnrealBaseColor =
            UnrealMaterialInstance->K2_GetTextureParameterValue(
                TEXT("PreviewTexture"));
        TestTrue(
            TEXT("The Unreal debris MID enables StableMaterials PBR"),
            FMath::IsNearlyEqual(
                UnrealMaterialInstance->K2_GetScalarParameterValue(
                    TEXT("PreviewPBREnabled")),
                1.0f));
        TestEqual(
            TEXT("The published debris set uses the source-preserving appearance policy"),
            PublishedEntry.AppearancePolicy,
            ERedFactionPBRAppearancePolicy::SourcePreserving);
        TestTrue(
            TEXT("The Unreal debris MID preserves its pipeline-local RF base color with group filtering"),
            UnrealBaseColor &&
                UnrealBaseColor != SyntheticRetailTexture &&
                UnrealBaseColor != PublishedBaseColor &&
                UnrealBaseColor->Filter == TF_Default);
        const UTexture* DebrisNormal =
            UnrealMaterialInstance->K2_GetTextureParameterValue(TEXT("PreviewPBRNormalTexture"));
        const UTexture* DebrisProperties =
            UnrealMaterialInstance->K2_GetTextureParameterValue(TEXT("PreviewPBRPropertiesTexture"));
        TestTrue(
            TEXT("The Unreal debris MID has relief made from its own picture"),
            UnrealBaseColor && DebrisNormal && DebrisProperties && DebrisNormal != DebrisProperties &&
                DebrisNormal != PublishedNormal && DebrisProperties != PublishedProperties &&
                DebrisNormal->GetSurfaceWidth() == UnrealBaseColor->GetSurfaceWidth() &&
                DebrisProperties->GetSurfaceHeight() == UnrealBaseColor->GetSurfaceHeight());
        TestTrue(
            TEXT("The Unreal debris relief lies exactly on the picture"),
            UnrealMaterialInstance->K2_GetScalarParameterValue(TEXT("PreviewPBRSpatialAlignment")) == 1.0f &&
                UnrealMaterialInstance->K2_GetScalarParameterValue(TEXT("PreviewPBRDetailUVScale")) == 1.0f &&
                UnrealMaterialInstance->K2_GetScalarParameterValue(TEXT("PreviewPBRHeightRatio")) > 0.0f);
    }
    TestTrue(
        TEXT("The Unreal debris profile enables dynamic-mesh shadows"),
        MeshComponent->CastShadow != 0);
    TestTrue(
        TEXT("The Unreal toggle preserves the debris transform"),
        DebrisActor->GetActorTransform().Equals(InitialTransform, 0.001f));
    TestTrue(
        TEXT("The Unreal toggle preserves linear velocity"),
        MeshComponent->GetPhysicsLinearVelocity().Equals(
            InitialLinearVelocity,
            0.01f));
    TestTrue(
        TEXT("The Unreal toggle preserves angular velocity"),
        MeshComponent->GetPhysicsAngularVelocityInDegrees().Equals(
            InitialAngularVelocity,
            0.01f));
    TestEqual(
        TEXT("The Unreal toggle preserves collision enablement"),
        MeshComponent->GetCollisionEnabled(),
        InitialCollision);
    TestEqual(
        TEXT("The Unreal toggle preserves simulation state"),
        MeshComponent->IsSimulatingPhysics(),
        bInitiallySimulating);
    TestEqual(
        TEXT("The Unreal toggle preserves the convex hull"),
        MeshComponent->ProcMeshBodySetup
            ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
            : 0,
        InitialConvexCount);

    GraphicsSubsystem->SetGraphicsPipeline(ERedFactionGraphicsPipeline::Original);
    TestTrue(
        TEXT("Toggling back restores the independent Original material binding"),
        MeshComponent->GetMaterial(0) == OriginalMaterial);
    TestTrue(
        TEXT("Toggling back restores the retail base texture"),
        OriginalMaterialInstance &&
            OriginalMaterialInstance->K2_GetTextureParameterValue(
                TEXT("PreviewTexture")) == SyntheticRetailTexture);
    TestFalse(
        TEXT("Toggling back restores the Original debris shadow policy"),
        MeshComponent->CastShadow != 0);

    // A same-Experience repair is deliberately explicit: the level or active
    // preview can commit Unreal materials even when a missed/stale object's
    // subsystem lookup still reports Original. This also proves the repair is
    // material-only for an already simulated Chaos piece.
    const FTransform PreRepairTransform = DebrisActor->GetActorTransform();
    const FVector PreRepairLinearVelocity =
        MeshComponent->GetPhysicsLinearVelocity();
    const FVector PreRepairAngularVelocity =
        MeshComponent->GetPhysicsAngularVelocityInDegrees();
    DebrisActor->RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline::Unreal);
    UMaterialInstanceDynamic* RepairedUnrealMaterialInstance =
        Cast<UMaterialInstanceDynamic>(MeshComponent->GetMaterial(0));
    TestTrue(
        TEXT("An explicit same-Experience repair ignores a stale Original subsystem lookup"),
        RepairedUnrealMaterialInstance &&
            FMath::IsNearlyEqual(
                RepairedUnrealMaterialInstance->K2_GetScalarParameterValue(
                    TEXT("PreviewPBREnabled")),
                1.0f));
    TestTrue(
        TEXT("The explicit Unreal repair preserves the live debris transform"),
        DebrisActor->GetActorTransform().Equals(PreRepairTransform, 0.001f));
    TestTrue(
        TEXT("The explicit Unreal repair preserves both live Chaos velocities"),
        MeshComponent->GetPhysicsLinearVelocity().Equals(
            PreRepairLinearVelocity,
            0.01f) &&
            MeshComponent->GetPhysicsAngularVelocityInDegrees().Equals(
                PreRepairAngularVelocity,
                0.01f));
    TestTrue(
        TEXT("The explicit Unreal repair preserves collision, simulation, and convex state"),
        MeshComponent->GetCollisionEnabled() == InitialCollision &&
            MeshComponent->IsSimulatingPhysics() == bInitiallySimulating &&
            (MeshComponent->ProcMeshBodySetup
                ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
                : 0) == InitialConvexCount);
    TestTrue(
        TEXT("The explicit Unreal repair reapplies dynamic-mesh shadowing"),
        MeshComponent->CastShadow != 0);

    DebrisActor->RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline::Original);
    TestTrue(
        TEXT("An explicit Original repair restores the retained retail binding"),
        MeshComponent->GetMaterial(0) == OriginalMaterial &&
            MeshComponent->CastShadow == 0);
    DebrisActor->Destroy();
    return !HasAnyErrors();
}
#endif

ARedFactionClutterDebrisActor::ARedFactionClutterDebrisActor()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = false;
    SetReplicateMovement(false);

    bImportOnBeginPlay = false;
    bCreateCollision = false;
    bPreferDecodedCollisionSpheres = false;
    VirtualMeshFileName.Empty();
    SetCanBeDamaged(false);
}

int32 ARedFactionClutterDebrisActor::SpawnDecodedPieces(
    AActor* SourceActor,
    const FRedFactionMeshAsset& SourceMeshAsset,
    const float DebrisVelocityRfUnits,
    const int64 SourceClutterUid,
    const FString& InDebrisSoundSetName,
    const FString& SourceMaterialName,
    const float MaximumLifetimeSeconds)
{
    UWorld* World = SourceActor ? SourceActor->GetWorld() : nullptr;
    if (!World ||
        World->GetNetMode() == NM_DedicatedServer ||
        SourceMeshAsset.Submeshes.IsEmpty())
    {
        return 0;
    }

    int32 ExistingDebrisCount = 0;
    for (TActorIterator<ARedFactionClutterDebrisActor> DebrisIterator(World);
         DebrisIterator;
         ++DebrisIterator)
    {
        if (IsValid(*DebrisIterator))
        {
            ++ExistingDebrisCount;
        }
    }

    const int32 PieceBudget = FMath::Max(
        RetailMaximumPhysicalDebrisObjects - ExistingDebrisCount,
        0);
    const int32 PieceCount = FMath::Min(
        SourceMeshAsset.Submeshes.Num(),
        PieceBudget);
    int32 SpawnedPieceCount = 0;
    for (int32 PieceIndex = 0; PieceIndex < PieceCount; ++PieceIndex)
    {
        const FRedFactionMeshSubmesh& Submesh =
            SourceMeshAsset.Submeshes[PieceIndex];
        FRandomStream RandomStream(HashCombineFast(
            GetTypeHash(SourceClutterUid),
            HashCombineFast(GetTypeHash(PieceIndex), 0x419200)));
        const FDecodedClutterDebrisLaunch Launch =
            ResolveDecodedClutterDebrisLaunch(
                Submesh.BoundsOrigin,
                SourceActor->GetActorTransform(),
                DebrisVelocityRfUnits,
                RandomStream,
                MaximumLifetimeSeconds);

        FTransform PieceTransform = SourceActor->GetActorTransform();
        PieceTransform.SetLocation(
            SourceActor->GetActorTransform().TransformPosition(
                Submesh.BoundsOrigin));
        ARedFactionClutterDebrisActor* DebrisActor =
            World->SpawnActorDeferred<ARedFactionClutterDebrisActor>(
                ARedFactionClutterDebrisActor::StaticClass(),
                PieceTransform,
                SourceActor->GetOwner(),
                nullptr,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!DebrisActor)
        {
            continue;
        }

        FString ConfigureError;
        if (!DebrisActor->ConfigureDebrisPiece(
                SourceMeshAsset,
                PieceIndex,
                Launch.LinearVelocity,
                Launch.AngularVelocityDegrees,
                Launch.LifetimeSeconds,
                InDebrisSoundSetName,
                SourceMaterialName,
                ConfigureError))
        {
            UE_LOG(
                LogRedFactionClutterDebris,
                Warning,
                TEXT("Unable to configure authored clutter debris piece %d: %s"),
                PieceIndex,
                *ConfigureError);
            DebrisActor->Destroy();
            continue;
        }

        UGameplayStatics::FinishSpawningActor(DebrisActor, PieceTransform);
        if (IsValid(DebrisActor))
        {
            ++SpawnedPieceCount;
        }
    }

    return SpawnedPieceCount;
}

ARedFactionClutterDebrisActor* ARedFactionClutterDebrisActor::SpawnWeaponShell(
    AActor* SourceActor,
    const FRedFactionMeshAsset& ShellMesh,
    const FTransform& EjectTransform,
    const FVector& LinearVelocity,
    const FVector& AngularVelocityDegrees,
    const float LifetimeSeconds,
    const FString& SoundSetName)
{
    ARedFactionClutterDebrisActor* Shell = SpawnWeaponEjecta(SourceActor, ShellMesh, EjectTransform, LinearVelocity,
        AngularVelocityDegrees, LifetimeSeconds, 0.1f, SoundSetName);
    if (Shell && URedFactionCasingLitterSubsystem::IsEnabled(Shell))
        if (auto* Litter = URedFactionCasingLitterSubsystem::Find(Shell)) Litter->Track(Shell, ShellMesh.LogicalFileName);
    return Shell;
}

ARedFactionClutterDebrisActor* ARedFactionClutterDebrisActor::SpawnWeaponEjecta(
    AActor* SourceActor,
    const FRedFactionMeshAsset& ShellMesh,
    const FTransform& EjectTransform,
    const FVector& LinearVelocity,
    const FVector& AngularVelocityDegrees,
    const float LifetimeSeconds,
    const float MassKilograms,
    const FString& SoundSetName)
{
    UWorld* World = IsValid(SourceActor) ? SourceActor->GetWorld() : nullptr;
    if (!World || World->GetNetMode() == NM_DedicatedServer || ShellMesh.Submeshes.IsEmpty() ||
        EjectTransform.ContainsNaN() || LinearVelocity.ContainsNaN() || AngularVelocityDegrees.ContainsNaN() ||
        !FMath::IsFinite(LifetimeSeconds) || LifetimeSeconds <= 0.0f ||
        !FMath::IsFinite(MassKilograms) || MassKilograms <= 0.0f)
    {
        return nullptr;
    }
    int32 ExistingCount = 0;
    for (TActorIterator<ARedFactionClutterDebrisActor> It(World); It; ++It)
    {
        if (IsValid(*It) && ++ExistingCount >= RetailMaximumPhysicalDebrisObjects)
        {
            return nullptr;
        }
    }

    // Weapon ejecta remains one rigid object even if a mod splits its render mesh.
    FRedFactionMeshAsset CombinedMesh = ShellMesh;
    FRedFactionMeshSubmesh CombinedSubmesh;
    FRedFactionMeshLodModel& Lod = CombinedSubmesh.Lods.AddDefaulted_GetRef();
    FBox Bounds(ForceInit);
    for (const FRedFactionMeshSubmesh& Submesh : ShellMesh.Submeshes)
    {
        if (Submesh.Lods.IsEmpty())
        {
            continue;
        }
        Lod.Sections.Append(Submesh.Lods[0].Sections);
        for (const FRedFactionMeshSection& Section : Submesh.Lods[0].Sections)
        {
            for (const FVector& Position : Section.Positions)
            {
                if (!Position.ContainsNaN())
                {
                    Bounds += Position;
                }
            }
        }
    }
    if (!Bounds.IsValid)
    {
        return nullptr;
    }
    CombinedSubmesh.BoundsOrigin = Bounds.GetCenter();
    CombinedSubmesh.BoundsMin = Bounds.Min;
    CombinedSubmesh.BoundsMax = Bounds.Max;
    CombinedSubmesh.BoundsRadius = Bounds.GetExtent().Size();
    CombinedMesh.Submeshes.Reset();
    CombinedMesh.Submeshes.Add(MoveTemp(CombinedSubmesh));

    FTransform SpawnTransform = EjectTransform;
    SpawnTransform.SetLocation(EjectTransform.TransformPosition(Bounds.GetCenter()));
    ARedFactionClutterDebrisActor* Shell = World->SpawnActorDeferred<ARedFactionClutterDebrisActor>(
        StaticClass(), SpawnTransform, SourceActor, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Shell)
    {
        return nullptr;
    }
    Shell->bWeaponEjecta = true;
    Shell->WeaponEjectaMassKilograms = MassKilograms;
    FString Error;
    if (!Shell->ConfigureDebrisPiece(CombinedMesh, 0, LinearVelocity, AngularVelocityDegrees,
            LifetimeSeconds, SoundSetName, TEXT("metal"), Error))
    {
        Shell->Destroy();
        return nullptr;
    }
    Shell->FinishSpawning(SpawnTransform);
    return IsValid(Shell) ? Shell : nullptr;
}

bool ARedFactionClutterDebrisActor::ConfigureDebrisPiece(
    const FRedFactionMeshAsset& SourceMeshAsset,
    const int32 SourceSubmeshIndex,
    const FVector& InitialLinearVelocity,
    const FVector& InitialAngularVelocityDegrees,
    const float LifetimeSeconds,
    const FString& InDebrisSoundSetName,
    const FString& SourceMaterialName,
    FString& OutError)
{
    if (HasActorBegunPlay() ||
        InitialLinearVelocity.ContainsNaN() ||
        InitialAngularVelocityDegrees.ContainsNaN() ||
        !FMath::IsFinite(LifetimeSeconds))
    {
        OutError = TEXT("The authored clutter debris spawn state is invalid.");
        return false;
    }

    if (!BuildDecodedClutterDebrisPieceAsset(
            SourceMeshAsset,
            SourceSubmeshIndex,
            DecodedPieceMeshAsset,
            CollisionConvexCorners,
            OutError))
    {
        return false;
    }

    PendingLinearVelocity = InitialLinearVelocity;
    PendingAngularVelocityDegrees = InitialAngularVelocityDegrees;
    PendingLifetimeSeconds = FMath::Clamp(
        LifetimeSeconds,
        RetailDebrisMinimumLifetimeSeconds,
        RetailMaximumSupportedDebrisLifetimeSeconds);
    DebrisSoundSetName = InDebrisSoundSetName;
    const FRedFactionMaterialPhysics& MaterialPhysics =
        GetRedFactionMaterialPhysics(
            ResolveRedFactionMaterialName(SourceMaterialName));
    CurrentRestitution = FMath::Clamp(
        MaterialPhysics.Elasticity,
        0.0f,
        1.0f);
    CurrentFriction = FMath::Max(MaterialPhysics.Friction, 0.0f);
    PhysicalDensityGramsPerCubicCentimeter = FMath::Max(
        MaterialPhysics.DensityKilogramsPerCubicMeter / 1000.0f,
        0.001f);
    OutError.Reset();
    return true;
}

void ARedFactionClutterDebrisActor::BeginPlay()
{
    const bool bRestoreRetainedPieceAfterWorldReentry =
        DecodedPieceMeshAsset.Submeshes.IsEmpty() &&
        !DecodedPieceVisualSections.IsEmpty() &&
        ProceduralMeshComponent &&
        ProceduralMeshComponent->GetNumSections() > 0;
    Super::BeginPlay();

    if (bRestoreRetainedPieceAfterWorldReentry)
    {
        ProceduralMeshComponent->OnComponentHit.AddUniqueDynamic(
            this,
            &ARedFactionClutterDebrisActor::HandleDebrisHit);
        ProceduralMeshComponent->SetCollisionEnabled(
            ECollisionEnabled::QueryAndPhysics);
        ProceduralMeshComponent->SetEnableGravity(true);
        ProceduralMeshComponent->SetSimulatePhysics(true);
        ProceduralMeshComponent->SetPhysicsLinearVelocity(
            PendingLinearVelocity);
        ProceduralMeshComponent->SetPhysicsAngularVelocityInDegrees(
            PendingAngularVelocityDegrees);
        if (bPendingSleepingAfterWorldReentry)
        {
            ProceduralMeshComponent->PutRigidBodyToSleep();
        }
        bPendingSleepingAfterWorldReentry = false;
        SetLifeSpan(FMath::Clamp(
            PendingLifetimeSeconds,
            0.01f,
            RetailMaximumSupportedDebrisLifetimeSeconds));
        return;
    }

    FString BuildError;
    if (DecodedPieceMeshAsset.Submeshes.Num() != 1 ||
        !BuildFromDecodedMeshAsset(
            DecodedPieceMeshAsset,
            BuildError,
            &DecodedPieceVisualSections))
    {
        UE_LOG(
            LogRedFactionClutterDebris,
            Warning,
            TEXT("Unable to build authored clutter debris piece: %s"),
            BuildError.IsEmpty() ? TEXT("missing configured submesh") : *BuildError);
        Destroy();
        return;
    }
    DecodedPieceMeshAsset = FRedFactionMeshAsset();

    ProceduralMeshComponent->bUseComplexAsSimpleCollision = false;
    ProceduralMeshComponent->ClearCollisionConvexMeshes();
    ProceduralMeshComponent->AddCollisionConvexMesh(CollisionConvexCorners);
    CollisionConvexCorners.Reset();
    ProceduralMeshComponent->SetCollisionProfileName(TEXT("PhysicsActor"));
    if (bWeaponEjecta)
    {
        // Weapon ejecta is cosmetic. They must not block players, weapon traces,
        // projectiles or other dynamic debris, or affect navigation/damage.
        ProceduralMeshComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
        ProceduralMeshComponent->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
        // Something this small passes through a floor between two frames.
        ProceduralMeshComponent->BodyInstance.bUseCCD = true;
    }
    ProceduralMeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    ProceduralMeshComponent->SetGenerateOverlapEvents(false);
    ProceduralMeshComponent->SetCanEverAffectNavigation(false);
    ProceduralMeshComponent->SetNotifyRigidBodyCollision(true);
    ProceduralMeshComponent->SetEnableGravity(true);
    ProceduralMeshComponent->SetLinearDamping(0.0f);
    ProceduralMeshComponent->SetAngularDamping(0.0f);

    BouncePhysicalMaterial = NewObject<UPhysicalMaterial>(this);
    ApplyDecodedBounceMaterial();
    ProceduralMeshComponent->OnComponentHit.AddUniqueDynamic(
        this,
        &ARedFactionClutterDebrisActor::HandleDebrisHit);
    ProceduralMeshComponent->SetSimulatePhysics(true);
    if (bWeaponEjecta)
    {
        // RF 0x4187B0 copies mass to setup +0x14: shells 0.1, reload clips 0.3.
        ProceduralMeshComponent->SetMassOverrideInKg(NAME_None, WeaponEjectaMassKilograms, true);
    }
    ProceduralMeshComponent->SetPhysicsLinearVelocity(PendingLinearVelocity);
    ProceduralMeshComponent->SetPhysicsAngularVelocityInDegrees(
        PendingAngularVelocityDegrees);
    SetLifeSpan(PendingLifetimeSeconds);
}

void ARedFactionClutterDebrisActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason)
{
    if (EndPlayReason == EEndPlayReason::RemovedFromWorld &&
        ProceduralMeshComponent &&
        !DecodedPieceVisualSections.IsEmpty())
    {
        PendingLinearVelocity =
            ProceduralMeshComponent->GetPhysicsLinearVelocity();
        PendingAngularVelocityDegrees =
            ProceduralMeshComponent->GetPhysicsAngularVelocityInDegrees();
        bPendingSleepingAfterWorldReentry =
            !ProceduralMeshComponent->IsAnyRigidBodyAwake();
        const float RemainingLifetimeSeconds = GetLifeSpan();
        if (FMath::IsFinite(RemainingLifetimeSeconds) &&
            RemainingLifetimeSeconds > 0.0f)
        {
            PendingLifetimeSeconds = RemainingLifetimeSeconds;
        }
        ProceduralMeshComponent->SetSimulatePhysics(false);
    }
    else
    {
        bPendingSleepingAfterWorldReentry = false;
        DecodedPieceMeshAsset = FRedFactionMeshAsset();
        DecodedPieceVisualSections.Empty();
        CollisionConvexCorners.Empty();
        BouncePhysicalMaterial = nullptr;
    }

    Super::EndPlay(EndPlayReason);
}

void ARedFactionClutterDebrisActor::RefreshGraphicsPipelineVisual()
{
    RefreshGraphicsPipelineVisual(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionClutterDebrisActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!ProceduralMeshComponent || DecodedPieceVisualSections.IsEmpty())
    {
        return;
    }

    FString RefreshError;
    if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this,
            ProceduralMeshComponent,
            DecodedPieceVisualSections,
            RefreshError,
            GraphicsPipeline))
    {
        UE_LOG(
            LogRedFactionClutterDebris,
            Warning,
            TEXT("Unable to refresh authored clutter debris PBR materials: %s"),
            *RefreshError);
    }
}

void ARedFactionClutterDebrisActor::HandleDebrisHit(
    UPrimitiveComponent* HitComponent,
    AActor* OtherActor,
    UPrimitiveComponent* OtherComponent,
    const FVector NormalImpulse,
    const FHitResult& Hit)
{
    static_cast<void>(HitComponent);
    static_cast<void>(OtherActor);
    static_cast<void>(OtherComponent);

    if (!NormalImpulse.IsNearlyZero())
    {
        const FVector ImpactPoint(
            Hit.ImpactPoint.X,
            Hit.ImpactPoint.Y,
            Hit.ImpactPoint.Z);
        PresentBounceSound(
            ImpactPoint.ContainsNaN() ? GetActorLocation() : ImpactPoint);
    }

    CurrentRestitution *= RedFactionDebrisRestitutionDecay;
    ApplyDecodedBounceMaterial();
    if (CurrentRestitution < RedFactionDebrisMinimumRestitution &&
        ProceduralMeshComponent)
    {
        ProceduralMeshComponent->PutRigidBodyToSleep();
    }
}

void ARedFactionClutterDebrisActor::PresentBounceSound(
    const FVector& WorldLocation)
{
    UWorld* World = GetWorld();
    if (!World || DebrisSoundSetName.IsEmpty() ||
        World->GetNetMode() == NM_DedicatedServer ||
        World->GetTimeSeconds() + KINDA_SMALL_NUMBER < NextBounceSoundTimeSeconds)
    {
        return;
    }
    NextBounceSoundTimeSeconds =
        World->GetTimeSeconds() + DebrisBounceSoundCooldownSeconds;

    for (TActorIterator<ARedFactionBrowserCharacter> CharacterIterator(World);
         CharacterIterator;
         ++CharacterIterator)
    {
        ARedFactionBrowserCharacter* Character = *CharacterIterator;
        if (!IsValid(Character) || !Character->IsLocallyControlled())
        {
            continue;
        }

        FString SoundError;
        Character->PlayStreamedFoleySoundSetAtLocation(
            DebrisSoundSetName,
            WorldLocation,
            SoundError);
        if (!SoundError.IsEmpty())
        {
            UE_LOG(
                LogRedFactionClutterDebris,
                Verbose,
                TEXT("Unable to play clutter debris sound set %s: %s"),
                *DebrisSoundSetName,
                *SoundError);
        }
        break;
    }
}

void ARedFactionClutterDebrisActor::ApplyDecodedBounceMaterial()
{
    if (!BouncePhysicalMaterial || !ProceduralMeshComponent)
    {
        return;
    }

    BouncePhysicalMaterial->Friction = CurrentFriction;
    BouncePhysicalMaterial->Restitution = FMath::Max(CurrentRestitution, 0.0f);
    BouncePhysicalMaterial->Density =
        PhysicalDensityGramsPerCubicCentimeter;
    BouncePhysicalMaterial->bOverrideFrictionCombineMode = true;
    BouncePhysicalMaterial->FrictionCombineMode =
        EFrictionCombineMode::Average;
    BouncePhysicalMaterial->bOverrideRestitutionCombineMode = true;
    BouncePhysicalMaterial->RestitutionCombineMode =
        EFrictionCombineMode::Multiply;
    BouncePhysicalMaterial->SleepLinearVelocityThreshold =
        RedFactionDebrisSleepLinearSpeedCentimeters;
    BouncePhysicalMaterial->SleepAngularVelocityThreshold =
        FMath::RadiansToDegrees(RedFactionDebrisSleepAngularSpeedRadians);
    ProceduralMeshComponent->BodyInstance.SetPhysMaterialOverride(
        BouncePhysicalMaterial);
}
