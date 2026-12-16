#include "RedFactionSourceFractureActor.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionPBRMaterialLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionSourceFracture, Log, All);

namespace
{
    TArray<FRedFactionMeshSection> BuildSourceFractureRenderSections(
        const FRedFactionSourceFracturePieceState& Piece)
    {
        TArray<FRedFactionMeshSection> Sections;
        Sections.Reserve(Piece.MeshSections.Num());
        for (const FUnrealGeoDebrisMeshSection& PayloadSection :
             Piece.MeshSections)
        {
            FRedFactionMeshSection& Section = Sections.AddDefaulted_GetRef();
            Section.TextureName = PayloadSection.TextureName;
            Section.Positions = PayloadSection.Positions;
            Section.Indices = PayloadSection.Indices;
            Section.Normals = PayloadSection.Normals;
            Section.UV0 = PayloadSection.UV0;
            Section.UV1.Init(
                FVector2D::ZeroVector,
                PayloadSection.Positions.Num());
            Section.VertexColors = PayloadSection.VertexColors;
            Section.bUseVertexColorsAsSurfaceShading =
                PayloadSection.bUseVertexColorsAsSurfaceShading;
            Section.bUnrealGeoDebrisSurface = true;
        }
        return Sections;
    }

#if WITH_DEV_AUTOMATION_TESTS
    FRedFactionSourceFracturePieceState BuildGraphicsTransitionTestPiece(
        const FString& TextureName,
        FString& OutError)
    {
        static const FVector Corners[] = {
            FVector(10.0, 10.0, 10.0),
            FVector(10.0, -10.0, -10.0),
            FVector(-10.0, 10.0, -10.0),
            FVector(-10.0, -10.0, 10.0),
        };
        static constexpr int32 Faces[][3] = {
            {0, 1, 2},
            {0, 3, 1},
            {0, 2, 3},
            {1, 3, 2},
        };

        FRedFactionSourceFracturePieceState Piece;
        Piece.PieceId = 0;
        Piece.MassKg = 2.0f;
        Piece.PhysicsMaterialId = ERedFactionMaterialId::Metal;
        Piece.LinearVelocity = FVector(125.0f, -30.0f, 45.0f);
        Piece.AngularVelocityDegrees = FVector(15.0f, 25.0f, -35.0f);
        FUnrealGeoDebrisMeshSection& Section =
            Piece.MeshSections.AddDefaulted_GetRef();
        Section.TextureName = TextureName;
        Section.bUseVertexColorsAsSurfaceShading = true;
        for (const auto& Face : Faces)
        {
            FVector A = Corners[Face[0]];
            FVector B = Corners[Face[1]];
            FVector C = Corners[Face[2]];
            FVector Normal =
                FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            if (FVector::DotProduct(Normal, (A + B + C) / 3.0) < 0.0)
            {
                Swap(B, C);
                Normal *= -1.0;
            }
            const int32 BaseVertex = Section.Positions.Num();
            Section.Positions.Append({A, B, C});
            Section.Normals.Append({Normal, Normal, Normal});
            Section.UV0.Append({
                FVector2D(0.0, 0.0),
                FVector2D(1.0, 0.0),
                FVector2D(0.0, 1.0),
            });
            Section.VertexColors.Append({
                FLinearColor::White,
                FLinearColor::White,
                FLinearColor::White,
            });
            Section.Indices.Append({
                BaseVertex,
                BaseVertex + 1,
                BaseVertex + 2,
            });
        }

        FUnrealGeoValidatedDetachedSolid Geometry;
        if (!ValidateRedFactionUnrealGeoDetachedSolidGeometry(
                Piece.MeshSections,
                Geometry,
                OutError,
                true,
                -1.0))
        {
            return {};
        }
        Piece.GeometryHash = Geometry.GeometryHash;
        OutError.Reset();
        return Piece;
    }
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionSourceFractureActorMemoryReleaseTest,
    "UnrealRed.Memory.UnrealGeoAssets.SourceFractureActorRelease",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSourceFractureActorMemoryReleaseTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    ARedFactionSourceFractureActor* Actor =
        NewObject<ARedFactionSourceFractureActor>();
    if (!TestNotNull(TEXT("The source-fracture actor exists"), Actor) ||
        !TestNotNull(
            TEXT("The source-fracture actor owns a procedural mesh"),
            Actor->PieceMeshComponent.Get()))
    {
        return false;
    }
    Actor->PieceState.MeshSections.Reserve(4);
    Actor->PieceState.MeshSections.AddDefaulted();
    Actor->PieceState.MeshSections[0].Positions.Reserve(16);
    Actor->PieceState.MeshSections[0].Positions.Add(FVector::ZeroVector);
    const TArray<FVector> Positions = {
        FVector::ZeroVector,
        FVector(100.0, 0.0, 0.0),
        FVector(0.0, 100.0, 0.0)};
    const TArray<int32> Triangles = {0, 1, 2};
    const TArray<FVector> Normals = {
        FVector::UpVector,
        FVector::UpVector,
        FVector::UpVector};
    const TArray<FVector2D> Uv0 = {
        FVector2D::ZeroVector,
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0)};
    const TArray<FLinearColor> Colors = {
        FLinearColor::White,
        FLinearColor::White,
        FLinearColor::White};
    const TArray<FProcMeshTangent> Tangents;
    Actor->PieceMeshComponent->CreateMeshSection_LinearColor(
        0,
        Positions,
        Triangles,
        Normals,
        Uv0,
        Colors,
        Tangents,
        false);
    Actor->bPieceConfigured = true;
    Actor->bPiecePaused = true;
    Actor->bWasSleepingBeforePause = false;
    Actor->PausedLinearVelocity = FVector(25.0, 0.0, 0.0);
    Actor->GraphicsPipelineChangedHandle =
        FDelegateHandle(FDelegateHandle::GenerateNewHandle);

    Actor->EndPlay(EEndPlayReason::RemovedFromWorld);

    TestFalse(
        TEXT("Streaming removal invalidates the graphics delegate handle"),
        Actor->GraphicsPipelineChangedHandle.IsValid());
    TestTrue(
        TEXT("Streaming removal preserves source-fracture payload capacity"),
        Actor->PieceState.MeshSections.GetAllocatedSize() > 0);
    TestEqual(
        TEXT("Streaming removal preserves source-fracture presentation"),
        Actor->PieceMeshComponent->GetNumSections(),
        1);
    TestTrue(
        TEXT("Streaming removal preserves configured source-fracture state"),
        Actor->bPieceConfigured);
    TestTrue(
        TEXT("Streaming removal schedules physics restoration on re-entry"),
        Actor->bPendingWorldReentryRestore);
    TestFalse(
        TEXT("Pausing an awake source-fracture piece does not serialize it as sleeping"),
        Actor->PieceState.bSleeping);
    TestEqual(
        TEXT("Streaming removal captures paused source-fracture velocity"),
        Actor->PieceState.LinearVelocity,
        FVector(25.0, 0.0, 0.0));

    Actor->EndPlay(EEndPlayReason::Quit);
    TestEqual(
        TEXT("Source-fracture state releases all piece payload capacity"),
        Actor->PieceState.MeshSections.GetAllocatedSize(),
        SIZE_T{0});
    TestEqual(
        TEXT("Source-fracture mesh releases all procedural sections"),
        Actor->PieceMeshComponent->GetNumSections(),
        0);
    return TestEqual(
        TEXT("Source-fracture collision is disabled during release"),
        Actor->PieceMeshComponent->GetCollisionEnabled(),
        ECollisionEnabled::NoCollision);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionSourceFractureGraphicsPipelineTransitionTest,
    "UnrealRed.Graphics.SourceFractureMaterialOnlyPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionSourceFractureGraphicsPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    URedFactionImportLibrary::ResetRuntimePreviewCaches();

    struct FScopedSourceFractureGraphicsWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionSourceFractureActor* PieceActor = nullptr;

        ~FScopedSourceFractureGraphicsWorld()
        {
            if (IsValid(PieceActor))
            {
                PieceActor->Destroy();
            }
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

    Fixture.GameInstance = NewObject<UGameInstance>(GEngine);
    Fixture.GameInstance->InitializeStandalone(
        FName(*FString::Printf(
            TEXT("SourceFractureGraphics_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The source-fracture fixture has a game world"),
            Fixture.World))
    {
        return false;
    }

    URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
        Fixture.GameInstance->GetSubsystem<
            URedFactionGraphicsPipelineSubsystem>();
    if (!TestNotNull(TEXT("The source-fracture fixture has a graphics subsystem"),
            GraphicsSubsystem))
    {
        return false;
    }
    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();

    TStrongObjectPtr<URedFactionPBRMaterialLibrary> PublishedLibrary(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary"),
            nullptr,
            LOAD_NoRedirects));
    if (!TestNotNull(TEXT("The source-fracture fixture loads the PBR library"),
            PublishedLibrary.Get()) ||
        !TestTrue(TEXT("The PBR library exposes a generated material entry"),
            PublishedLibrary->Entries.Num() > 0))
    {
        return false;
    }
    const FRedFactionPBRMaterialLibraryEntry& PublishedEntry =
        PublishedLibrary->Entries[0];
    UTexture2D* SyntheticRetailTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The source-fracture fixture primes the retail texture"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                PublishedEntry.LogicalName,
                SyntheticRetailTexture,
                PrimeError)))
    {
        AddError(PrimeError);
        return false;
    }

    FString PieceError;
    const FRedFactionSourceFracturePieceState PieceState =
        BuildGraphicsTransitionTestPiece(
            PublishedEntry.LogicalName,
            PieceError);
    if (!TestTrue(TEXT("The source-fracture fixture builds a closed piece"),
            PieceState.GeometryHash > 0))
    {
        AddError(PieceError);
        return false;
    }

    Fixture.PieceActor =
        Fixture.World->SpawnActor<ARedFactionSourceFractureActor>();
    if (!TestNotNull(TEXT("The source-fracture fixture spawns its actor"),
            Fixture.PieceActor) ||
        !TestTrue(TEXT("The source-fracture actor configures in Original"),
            Fixture.PieceActor->ConfigurePiece(
                PieceState,
                FTransform::Identity,
                PieceError)))
    {
        AddError(PieceError);
        return false;
    }
    if (!Fixture.PieceActor->HasActorBegunPlay())
    {
        Fixture.PieceActor->DispatchBeginPlay();
    }

    UProceduralMeshComponent* MeshComponent =
        Fixture.PieceActor->PieceMeshComponent;
    const FProcMeshSection* OriginalSection =
        MeshComponent ? MeshComponent->GetProcMeshSection(0) : nullptr;
    UMaterialInstanceDynamic* OriginalMaterial = MeshComponent
        ? Cast<UMaterialInstanceDynamic>(MeshComponent->GetMaterial(0))
        : nullptr;
    const int32 OriginalVertexCount = OriginalSection
        ? OriginalSection->ProcVertexBuffer.Num()
        : 0;
    const int32 OriginalIndexCount = OriginalSection
        ? OriginalSection->ProcIndexBuffer.Num()
        : 0;
    const int32 OriginalConvexCount =
        MeshComponent && MeshComponent->ProcMeshBodySetup
            ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
            : 0;
    const FPhysicsActorHandle OriginalPhysicsActor = MeshComponent
        ? MeshComponent->BodyInstance.GetPhysicsActor()
        : FPhysicsActorHandle();
    const FVector OriginalLinearVelocity = MeshComponent
        ? MeshComponent->GetPhysicsLinearVelocity()
        : FVector::ZeroVector;
    const FVector OriginalAngularVelocity = MeshComponent
        ? MeshComponent->GetPhysicsAngularVelocityInDegrees()
        : FVector::ZeroVector;
    TestNotNull(TEXT("Original source fracture has a material"),
        OriginalMaterial);
    TestTrue(TEXT("Original source fracture uses the retail texture"),
        OriginalMaterial &&
            OriginalMaterial->K2_GetTextureParameterValue(
                TEXT("PreviewTexture")) == SyntheticRetailTexture);
    TestTrue(TEXT("Original source fracture has a live Chaos body"),
        OriginalPhysicsActor != nullptr);

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);

    const FProcMeshSection* UnrealSection =
        MeshComponent->GetProcMeshSection(0);
    UMaterialInstanceDynamic* UnrealMaterial =
        Cast<UMaterialInstanceDynamic>(MeshComponent->GetMaterial(0));
    TestTrue(TEXT("Unreal replaces the source-fracture material"),
        UnrealMaterial && UnrealMaterial != OriginalMaterial);
    TestTrue(TEXT("Unreal enables generated PBR on the fracture surface"),
        UnrealMaterial && FMath::IsNearlyEqual(
            UnrealMaterial->K2_GetScalarParameterValue(
                TEXT("PreviewPBREnabled")),
            1.0f));
    TestTrue(TEXT("Unreal binds the generated PBR normal map"),
        UnrealMaterial &&
            UnrealMaterial->K2_GetTextureParameterValue(
                TEXT("PreviewPBRNormalTexture")) != nullptr);
    TestTrue(TEXT("The material-only switch preserves fracture geometry"),
        UnrealSection &&
            UnrealSection->ProcVertexBuffer.Num() == OriginalVertexCount &&
            UnrealSection->ProcIndexBuffer.Num() == OriginalIndexCount);
    TestEqual(TEXT("The material-only switch preserves convex collision"),
        MeshComponent->ProcMeshBodySetup
            ? MeshComponent->ProcMeshBodySetup->AggGeom.ConvexElems.Num()
            : 0,
        OriginalConvexCount);
    TestTrue(TEXT("The material-only switch preserves the Chaos actor"),
        MeshComponent->BodyInstance.GetPhysicsActor() == OriginalPhysicsActor);
    TestTrue(TEXT("The material-only switch preserves linear velocity"),
        MeshComponent->GetPhysicsLinearVelocity().Equals(
            OriginalLinearVelocity,
            0.01f));
    TestTrue(TEXT("The material-only switch preserves angular velocity"),
        MeshComponent->GetPhysicsAngularVelocityInDegrees().Equals(
            OriginalAngularVelocity,
            0.01f));
    TestTrue(TEXT("Unreal enables fracture-piece dynamic shadows"),
        MeshComponent->CastShadow != 0);

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);
    TestTrue(TEXT("Returning to Original restores its material binding"),
        MeshComponent->GetMaterial(0) == OriginalMaterial);
    TestTrue(TEXT("The round trip still preserves the Chaos actor"),
        MeshComponent->BodyInstance.GetPhysicsActor() == OriginalPhysicsActor);
    TestFalse(TEXT("Original restores its fracture shadow policy"),
        MeshComponent->CastShadow != 0);
    return !HasAnyErrors();
}
#endif

ARedFactionSourceFractureActor::ARedFactionSourceFractureActor()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = false;

    PieceMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(
        TEXT("SourceFracturePieceMesh"));
    SetRootComponent(PieceMeshComponent);
    PieceMeshComponent->SetMobility(EComponentMobility::Movable);
    PieceMeshComponent->SetCastShadow(true);
    PieceMeshComponent->SetCanEverAffectNavigation(false);
    PieceMeshComponent->SetGenerateOverlapEvents(false);
    PieceMeshComponent->bUseAsyncCooking = false;
    PieceMeshComponent->bUseComplexAsSimpleCollision = false;
}

void ARedFactionSourceFractureActor::BeginPlay()
{
    Super::BeginPlay();
    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<
                    URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle =
                GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                    this,
                    &ARedFactionSourceFractureActor::
                        HandleGraphicsPipelineChanged);
        }
    }

    if (bPendingWorldReentryRestore && bPieceConfigured)
    {
        SetActorTransform(
            FTransform(
                ImmutableSourceTransform.GetRotation() *
                    PieceState.RelativeRotation.Quaternion(),
                ImmutableSourceTransform.TransformPosition(
                    PieceState.LocalCenter),
                ImmutableSourceTransform.GetScale3D()),
            false,
            nullptr,
            ETeleportType::TeleportPhysics);

        FString BuildError;
        if (BuildPieceGeometry(BuildError))
        {
            ApplyPieceMotion();
            if (bPiecePaused)
            {
                PieceMeshComponent->SetSimulatePhysics(false);
            }
            bPendingWorldReentryRestore = false;
        }
        else
        {
            UE_LOG(
                LogRedFactionSourceFracture,
                Error,
                TEXT("Unable to restore source-fracture piece %d after world reentry: %s"),
                PieceState.PieceId,
                *BuildError);
        }
    }
}

void ARedFactionSourceFractureActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason)
{
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<
                        URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(
                    GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }
    if (EndPlayReason == EEndPlayReason::RemovedFromWorld)
    {
        if (bPieceConfigured)
        {
            CapturePieceRuntimeFields(PieceState);
        }
        bPendingWorldReentryRestore = bPieceConfigured;
    }
    else
    {
        ReleaseRuntimeMemory();
    }
    Super::EndPlay(EndPlayReason);
}

void ARedFactionSourceFractureActor::Destroyed()
{
    ReleaseRuntimeMemory();
    Super::Destroyed();
}

bool ARedFactionSourceFractureActor::ConfigurePiece(
    const FRedFactionSourceFracturePieceState& InState,
    const FTransform& SourceTransform,
    FString& OutError)
{
    FUnrealGeoValidatedDetachedSolid Geometry;
    if (SourceTransform.ContainsNaN() ||
        !ValidateRedFactionSourceFracturePieceState(
            InState,
            Geometry,
            OutError))
    {
        return false;
    }

    PieceState = InState;
    ImmutableSourceTransform = SourceTransform;
    const FQuat WorldRotation =
        SourceTransform.GetRotation() *
        PieceState.RelativeRotation.Quaternion();
    SetActorTransform(
        FTransform(
            WorldRotation,
            SourceTransform.TransformPosition(PieceState.LocalCenter),
            SourceTransform.GetScale3D()),
        false,
        nullptr,
        ETeleportType::TeleportPhysics);
    if (!BuildPieceGeometry(OutError))
    {
        ReleaseRuntimeMemory();
        return false;
    }
    ApplyPieceMotion();
    bPieceConfigured = true;
    OutError.Reset();
    return true;
}

bool ARedFactionSourceFractureActor::CapturePieceState(
    FRedFactionSourceFracturePieceState& OutState) const
{
    if (!bPieceConfigured || !PieceMeshComponent)
    {
        return false;
    }
    OutState = PieceState;
    CapturePieceRuntimeFields(OutState);
    return true;
}

void ARedFactionSourceFractureActor::CapturePieceRuntimeFields(
    FRedFactionSourceFracturePieceState& InOutState) const
{
    InOutState.LocalCenter = ImmutableSourceTransform.InverseTransformPosition(
        GetActorLocation());
    InOutState.RelativeRotation = FRotator(
        ImmutableSourceTransform.GetRotation().Inverse() *
        GetActorQuat());
    InOutState.LinearVelocity = bPiecePaused
        ? PausedLinearVelocity
        : PieceMeshComponent->GetPhysicsLinearVelocity();
    InOutState.AngularVelocityDegrees = bPiecePaused
        ? PausedAngularVelocityDegrees
        : PieceMeshComponent->GetPhysicsAngularVelocityInDegrees();
    InOutState.bSleeping = bPiecePaused
        ? bWasSleepingBeforePause
        : !PieceMeshComponent->IsAnyRigidBodyAwake();
}

bool ARedFactionSourceFractureActor::CanApplyAuthenticatedRuntimeState(
    const FRedFactionSourceFracturePieceState& InState) const
{
    return bPieceConfigured &&
        PieceMeshComponent &&
        InState.PieceId == PieceState.PieceId &&
        InState.GeometryHash > 0 &&
        InState.GeometryHash == PieceState.GeometryHash &&
        InState.PhysicsMaterialId == PieceState.PhysicsMaterialId &&
        FMath::IsNearlyEqual(InState.MassKg, PieceState.MassKg);
}

void ARedFactionSourceFractureActor::ApplyAuthenticatedRuntimeState(
    const FRedFactionSourceFracturePieceState& InState,
    const FTransform& SourceTransform)
{
    check(CanApplyAuthenticatedRuntimeState(InState));
    check(!SourceTransform.ContainsNaN());

    PieceState.LocalCenter = InState.LocalCenter;
    PieceState.RelativeRotation = InState.RelativeRotation;
    PieceState.LinearVelocity = InState.LinearVelocity;
    PieceState.AngularVelocityDegrees = InState.AngularVelocityDegrees;
    PieceState.bSleeping = InState.bSleeping;
    ImmutableSourceTransform = SourceTransform;
    SetActorTransform(
        FTransform(
            SourceTransform.GetRotation() *
                PieceState.RelativeRotation.Quaternion(),
            SourceTransform.TransformPosition(PieceState.LocalCenter),
            SourceTransform.GetScale3D()),
        false,
        nullptr,
        ETeleportType::TeleportPhysics);

    if (bPiecePaused)
    {
        PausedLinearVelocity = PieceState.LinearVelocity;
        PausedAngularVelocityDegrees = PieceState.AngularVelocityDegrees;
        bWasSleepingBeforePause = PieceState.bSleeping;
        return;
    }
    ApplyPieceMotion();
}

void ARedFactionSourceFractureActor::SetPiecePaused(const bool bPaused)
{
    if (!bPieceConfigured || !PieceMeshComponent || bPiecePaused == bPaused)
    {
        return;
    }
    if (bPaused)
    {
        bWasSleepingBeforePause =
            !PieceMeshComponent->IsAnyRigidBodyAwake();
        PausedLinearVelocity =
            PieceMeshComponent->GetPhysicsLinearVelocity();
        PausedAngularVelocityDegrees =
            PieceMeshComponent->GetPhysicsAngularVelocityInDegrees();
        PieceMeshComponent->SetSimulatePhysics(false);
        bPiecePaused = true;
        return;
    }
    bPiecePaused = false;
    PieceMeshComponent->SetSimulatePhysics(true);
    PieceMeshComponent->SetPhysicsLinearVelocity(PausedLinearVelocity);
    PieceMeshComponent->SetPhysicsAngularVelocityInDegrees(
        PausedAngularVelocityDegrees);
    if (bWasSleepingBeforePause)
    {
        PieceMeshComponent->PutRigidBodyToSleep();
    }
}

void ARedFactionSourceFractureActor::RefreshGraphicsPipelineVisual()
{
    RefreshGraphicsPipelineVisual(
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this));
}

void ARedFactionSourceFractureActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!bPieceConfigured)
    {
        return;
    }

    const TArray<FRedFactionMeshSection> Sections =
        BuildSourceFractureRenderSections(PieceState);
    FString RefreshError;
    if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this,
            PieceMeshComponent,
            Sections,
            RefreshError,
            GraphicsPipeline))
    {
        UE_LOG(
            LogRedFactionSourceFracture,
            Warning,
            TEXT("Unable to rebind source-fracture piece %d for the %s graphics pipeline without disturbing Chaos state: %s"),
            PieceState.PieceId,
            *URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(
                GraphicsPipeline),
            *RefreshError);
    }
}

bool ARedFactionSourceFractureActor::BuildPieceGeometry(FString& OutError)
{
    if (!PieceMeshComponent)
    {
        OutError = TEXT("UnrealGeo Assets fracture piece has no procedural mesh component.");
        return false;
    }
    FUnrealGeoValidatedDetachedSolid Geometry;
    if (!ValidateRedFactionSourceFracturePieceState(
            PieceState,
            Geometry,
            OutError))
    {
        return false;
    }
    const TArray<FRedFactionMeshSection> Sections =
        BuildSourceFractureRenderSections(PieceState);
    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            PieceMeshComponent,
            Sections,
            false,
            OutError))
    {
        return false;
    }

    PieceMeshComponent->bUseComplexAsSimpleCollision = false;
    PieceMeshComponent->ClearCollisionConvexMeshes();
    for (const TArray<FVector>& ConvexHull : Geometry.ConvexCollisionHulls)
    {
        PieceMeshComponent->AddCollisionConvexMesh(ConvexHull);
    }
    PieceMeshComponent->SetCollisionProfileName(TEXT("PhysicsActor"));
    PieceMeshComponent->SetCollisionEnabled(
        ECollisionEnabled::QueryAndPhysics);
    PieceMeshComponent->SetNotifyRigidBodyCollision(true);
    PieceMeshComponent->SetEnableGravity(true);
    PieceMeshComponent->SetLinearDamping(0.08f);
    PieceMeshComponent->SetAngularDamping(0.12f);
    ApplyRfPhysicsMaterial();
    PieceMeshComponent->SetSimulatePhysics(true);
    PieceMeshComponent->SetMassOverrideInKg(
        NAME_None,
        FMath::Max(PieceState.MassKg, 0.05f),
        true);
    OutError.Reset();
    return true;
}

void ARedFactionSourceFractureActor::ApplyPieceMotion()
{
    if (!PieceMeshComponent)
    {
        return;
    }
    PieceMeshComponent->SetPhysicsLinearVelocity(PieceState.LinearVelocity);
    PieceMeshComponent->SetPhysicsAngularVelocityInDegrees(
        PieceState.AngularVelocityDegrees);
    if (PieceState.bSleeping)
    {
        PieceMeshComponent->PutRigidBodyToSleep();
    }
    else
    {
        PieceMeshComponent->WakeAllRigidBodies();
    }
}

void ARedFactionSourceFractureActor::ApplyRfPhysicsMaterial()
{
    if (!PieceMeshComponent ||
        !IsRedFactionMaterialIdValid(PieceState.PhysicsMaterialId))
    {
        return;
    }
    if (!RfPhysicsMaterial)
    {
        RfPhysicsMaterial = NewObject<UPhysicalMaterial>(this);
    }
    if (!RfPhysicsMaterial)
    {
        return;
    }
    const FRedFactionMaterialPhysics& Material =
        GetRedFactionMaterialPhysics(PieceState.PhysicsMaterialId);
    RfPhysicsMaterial->Friction = FMath::Max(Material.Friction, 0.0f);
    RfPhysicsMaterial->Restitution = FMath::Clamp(
        Material.Elasticity,
        0.0f,
        1.0f);
    RfPhysicsMaterial->Density = FMath::Max(
        Material.DensityKilogramsPerCubicMeter / 1000.0f,
        0.001f);
    RfPhysicsMaterial->bOverrideFrictionCombineMode = true;
    RfPhysicsMaterial->FrictionCombineMode = EFrictionCombineMode::Average;
    RfPhysicsMaterial->bOverrideRestitutionCombineMode = true;
    RfPhysicsMaterial->RestitutionCombineMode =
        EFrictionCombineMode::Multiply;
    PieceMeshComponent->SetPhysMaterialOverride(RfPhysicsMaterial);
}

void ARedFactionSourceFractureActor::ReleaseRuntimeMemory()
{
    if (PieceMeshComponent)
    {
        PieceMeshComponent->SetSimulatePhysics(false);
        PieceMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        PieceMeshComponent->SetGenerateOverlapEvents(false);
        PieceMeshComponent->ClearCollisionConvexMeshes();
        PieceMeshComponent->ClearAllMeshSections();
        PieceMeshComponent->EmptyOverrideMaterials();
        PieceMeshComponent->SetPhysMaterialOverride(nullptr);
    }
    RfPhysicsMaterial = nullptr;
    PieceState = FRedFactionSourceFracturePieceState();
    ImmutableSourceTransform = FTransform::Identity;
    PausedLinearVelocity = FVector::ZeroVector;
    PausedAngularVelocityDegrees = FVector::ZeroVector;
    bPieceConfigured = false;
    bPiecePaused = false;
    bWasSleepingBeforePause = false;
    bPendingWorldReentryRestore = false;
}

void ARedFactionSourceFractureActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    RefreshGraphicsPipelineVisual(NewPipeline);
}
