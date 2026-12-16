#include "RedFactionWeaponImpactDecalActor.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportTypes.h"
#include "TimerManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionWeaponImpactDecal, Log, All);

namespace
{
    constexpr int32 RetailDoubleSidedTriangleFlag = 0x20;
    constexpr int32 MaximumPersistentImpactDecalsPerWorld = 192;
    constexpr float ImpactDecalSurfaceOffsetCentimeters = 0.35f;
    constexpr float ImpactDecalLifetimeSeconds = 90.0f;
    constexpr float ImpactDecalSupportProbeDistanceCentimeters = 2.0f;
    constexpr float ImpactDecalSupportValidationIntervalSeconds = 0.25f;
    constexpr int32 ImpactDecalSupportValidationAttemptCount = 8;

    TArray<TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>> GActiveImpactDecals;

    struct FResolvedImpactDecal
    {
        FString BitmapName;
        FVector SizeCentimeters = FVector::ZeroVector;
    };

    bool IsUsableImpactDecalSize(const FVector& SizeCentimeters)
    {
        return
            !SizeCentimeters.ContainsNaN() &&
            SizeCentimeters.X > KINDA_SMALL_NUMBER &&
            SizeCentimeters.Y > KINDA_SMALL_NUMBER;
    }

    FVector ResolveImpactDecalSurfaceNormal(
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection)
    {
        const FVector Direction = ForwardDirection.GetSafeNormal();
        FVector Normal = SurfaceNormal.GetSafeNormal();
        if (Normal.IsNearlyZero())
        {
            Normal = Direction.IsNearlyZero() ? FVector::UpVector : -Direction;
        }
        if (!Direction.IsNearlyZero() && FVector::DotProduct(Normal, Direction) > 0.0f)
        {
            Normal = -Normal;
        }
        return Normal;
    }

    bool DoesImpactDecalOverlapCutter(
        const FVector& ImpactLocation,
        const FVector& SizeCentimeters,
        const TArray<FVector>& WorldCutterOrigins,
        const float CutterRadiusCentimeters)
    {
        if (ImpactLocation.ContainsNaN() || WorldCutterOrigins.IsEmpty() ||
            !FMath::IsFinite(CutterRadiusCentimeters) || CutterRadiusCentimeters < 0.0f)
        {
            return false;
        }
        const double HalfDiagonal = 0.5 * FMath::Sqrt(
            FMath::Square(static_cast<double>(FMath::Max(SizeCentimeters.X, 0.0f))) +
            FMath::Square(static_cast<double>(FMath::Max(SizeCentimeters.Y, 0.0f))));
        const double OverlapRadius = CutterRadiusCentimeters + HalfDiagonal +
            ImpactDecalSurfaceOffsetCentimeters;
        const double OverlapRadiusSquared = FMath::Square(OverlapRadius);
        return WorldCutterOrigins.ContainsByPredicate(
            [&ImpactLocation, OverlapRadiusSquared](const FVector& CutterOrigin)
            {
                return !CutterOrigin.ContainsNaN() &&
                    FVector::DistSquared(ImpactLocation, CutterOrigin) <=
                        OverlapRadiusSquared;
            });
    }

    bool IsRetailGlassSurface(const FString& SurfaceTextureName)
    {
        FString TextureBaseName = FPaths::GetBaseFilename(SurfaceTextureName).ToLower();
        TextureBaseName.TrimStartAndEndInline();
        return TextureBaseName.StartsWith(TEXT("gls"), ESearchCase::IgnoreCase);
    }

    FResolvedImpactDecal ResolveImpactDecal(
        const FString& SurfaceTextureName,
        const bool bRicochet,
        const FString& ScorchBitmapName,
        const FVector& ScorchSizeCentimeters,
        const FString& GlassBitmapName,
        const FVector& GlassSizeCentimeters,
        const FString& RicochetBitmapName,
        const FVector& RicochetSizeCentimeters)
    {
        if (bRicochet &&
            !RicochetBitmapName.IsEmpty() &&
            IsUsableImpactDecalSize(RicochetSizeCentimeters))
        {
            return {RicochetBitmapName, RicochetSizeCentimeters};
        }
        if (IsRetailGlassSurface(SurfaceTextureName) &&
            !GlassBitmapName.IsEmpty() &&
            IsUsableImpactDecalSize(GlassSizeCentimeters))
        {
            return {GlassBitmapName, GlassSizeCentimeters};
        }
        if (!ScorchBitmapName.IsEmpty() &&
            IsUsableImpactDecalSize(ScorchSizeCentimeters))
        {
            return {ScorchBitmapName, ScorchSizeCentimeters};
        }
        return {};
    }

    bool BuildImpactDecalMeshSection(
        const FString& BitmapName,
        const FVector& SizeCentimeters,
        const FVector& SurfaceNormal,
        const FVector& ForwardDirection,
        FRedFactionMeshSection& OutSection,
        FString& OutError)
    {
        if (BitmapName.IsEmpty() || !IsUsableImpactDecalSize(SizeCentimeters))
        {
            OutError = TEXT("The Red Faction impact decal bitmap or dimensions are invalid.");
            return false;
        }

        const FVector Normal = ResolveImpactDecalSurfaceNormal(
            SurfaceNormal,
            ForwardDirection);

        FVector Tangent = FVector::VectorPlaneProject(-ForwardDirection, Normal).GetSafeNormal();
        FVector Bitangent;
        if (Tangent.IsNearlyZero())
        {
            Normal.FindBestAxisVectors(Tangent, Bitangent);
        }
        else
        {
            Bitangent = FVector::CrossProduct(Normal, Tangent).GetSafeNormal();
        }

        const float HalfWidth = SizeCentimeters.X * 0.5f;
        const float HalfHeight = SizeCentimeters.Y * 0.5f;
        OutSection = FRedFactionMeshSection();
        OutSection.MaterialIndex = 0;
        OutSection.TextureName = BitmapName;
        // RF state (6, 1, 3, 3, 1, 0) draws texture * white with source-alpha
        // blending, depth testing, and no depth write. Do not route impact masks
        // through the generic lit/masked world-material path.
        OutSection.bTransparent = true;
        OutSection.bFullBright = true;
        OutSection.bAdditive = false;
        OutSection.bDisableDepthTest = false;
        OutSection.Positions = {
            -Tangent * HalfWidth - Bitangent * HalfHeight,
             Tangent * HalfWidth - Bitangent * HalfHeight,
             Tangent * HalfWidth + Bitangent * HalfHeight,
            -Tangent * HalfWidth + Bitangent * HalfHeight,
        };
        OutSection.Indices = {0, 1, 2, 0, 2, 3};
        OutSection.Normals.Init(Normal, 4);
        OutSection.UV0 = {
            FVector2D(0.0f, 1.0f),
            FVector2D(1.0f, 1.0f),
            FVector2D(1.0f, 0.0f),
            FVector2D(0.0f, 0.0f),
        };
        OutSection.TriangleFlags = {
            RetailDoubleSidedTriangleFlag,
            RetailDoubleSidedTriangleFlag,
        };
        OutSection.DoubleSidedTriangleCount = 2;
        OutError.Reset();
        return true;
    }

    void MakeRoomForImpactDecal(UWorld* World)
    {
        GActiveImpactDecals.RemoveAll([](
            const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Decal)
        {
            return !Decal.IsValid();
        });

        int32 ActiveWorldCount = 0;
        for (const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Decal : GActiveImpactDecals)
        {
            ActiveWorldCount += Decal.IsValid() && Decal->GetWorld() == World ? 1 : 0;
        }
        while (ActiveWorldCount >= MaximumPersistentImpactDecalsPerWorld)
        {
            const int32 OldestWorldDecalIndex = GActiveImpactDecals.IndexOfByPredicate(
                [World](const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Decal)
                {
                    return Decal.IsValid() && Decal->GetWorld() == World;
                });
            if (OldestWorldDecalIndex == INDEX_NONE)
            {
                break;
            }
            ARedFactionWeaponImpactDecalActor* OldestDecal =
                GActiveImpactDecals[OldestWorldDecalIndex].Get();
            GActiveImpactDecals.RemoveAt(OldestWorldDecalIndex, EAllowShrinking::No);
            --ActiveWorldCount;
            if (OldestDecal)
            {
                OldestDecal->Destroy();
            }
        }
    }
}

ARedFactionWeaponImpactDecalActor::ARedFactionWeaponImpactDecalActor()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = false;
    InitialLifeSpan = ImpactDecalLifetimeSeconds;

    DecalMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ImpactDecal"));
    SetRootComponent(DecalMeshComponent);
    DecalMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DecalMeshComponent->SetGenerateOverlapEvents(false);
    DecalMeshComponent->SetMobility(EComponentMobility::Movable);
    DecalMeshComponent->SetCastShadow(false);
    SetActorEnableCollision(false);
}

void ARedFactionWeaponImpactDecalActor::BeginPlay()
{
    Super::BeginPlay();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionWeaponImpactDecalActor::HandleGraphicsPipelineChanged);
        }
    }
}

void ARedFactionWeaponImpactDecalActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason)
{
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

    ReleaseRuntimeMemory();
    Super::EndPlay(EndPlayReason);
}

void ARedFactionWeaponImpactDecalActor::Destroyed()
{
    ReleaseRuntimeMemory();
    Super::Destroyed();
}

void ARedFactionWeaponImpactDecalActor::ReleaseRuntimeMemory()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(
            SupportingSurfaceValidationTimerHandle);
    }
    SupportingSurfaceValidationAttemptsRemaining = 0;
    SupportingSurfaceValidationMissCount = 0;
    GActiveImpactDecals.RemoveAll(
        [this](const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Decal)
        {
            return !Decal.IsValid() || Decal.Get() == this;
        });
    if (GActiveImpactDecals.IsEmpty())
    {
        GActiveImpactDecals.Empty();
    }

    if (DecalMeshComponent)
    {
        DecalMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        DecalMeshComponent->SetGenerateOverlapEvents(false);
        DecalMeshComponent->SetCanEverAffectNavigation(false);
        DecalMeshComponent->ClearAllMeshSections();
        DecalMeshComponent->EmptyOverrideMaterials();
    }

    ConfiguredBitmapName.Empty();
    ConfiguredImpactLocation = FVector::ZeroVector;
    SupportingLevelActor.Reset();
    bDecalConfigured = false;
}

bool ARedFactionWeaponImpactDecalActor::ConfigureImpactDecal(
    const FString& BitmapName,
    const FVector& SizeCentimeters,
    const FVector& SurfaceNormal,
    const FVector& ForwardDirection,
    FString& OutError)
{
    if (!DecalMeshComponent)
    {
        OutError = TEXT("The Red Faction impact decal mesh component is unavailable.");
        return false;
    }

    FRedFactionMeshSection Section;
    if (!BuildImpactDecalMeshSection(
            BitmapName,
            SizeCentimeters,
            SurfaceNormal,
            ForwardDirection,
            Section,
            OutError))
    {
        return false;
    }
    if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            DecalMeshComponent,
            {Section},
            false,
            OutError))
    {
        return false;
    }

    // RF impact marks are alpha-composited receiver overlays. The shared
    // procedural-mesh builder applies the pipeline's ordinary mesh-shadow
    // policy, but a surface-offset decal must never become a second shadow
    // caster in the Unreal Experience.
    DecalMeshComponent->SetCastShadow(false);
    DecalMeshComponent->SetCastHiddenShadow(false);

    ConfiguredBitmapName = BitmapName;
    ConfiguredSizeCentimeters = SizeCentimeters;
    ConfiguredSurfaceNormal = ResolveImpactDecalSurfaceNormal(
        SurfaceNormal,
        ForwardDirection);
    ConfiguredForwardDirection = ForwardDirection;
    bDecalConfigured = true;
    OutError.Reset();
    return true;
}

void ARedFactionWeaponImpactDecalActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!bDecalConfigured || !DecalMeshComponent)
    {
        return;
    }

    FRedFactionMeshSection Section;
    FString RefreshError;
    if (!BuildImpactDecalMeshSection(
            ConfiguredBitmapName,
            ConfiguredSizeCentimeters,
            ConfiguredSurfaceNormal,
            ConfiguredForwardDirection,
            Section,
            RefreshError) ||
        !URedFactionImportLibrary::RefreshProceduralMeshMaterials(
            this,
            DecalMeshComponent,
            {Section},
            RefreshError,
            GraphicsPipeline))
    {
        UE_LOG(
            LogRedFactionWeaponImpactDecal,
            Warning,
            TEXT("Unable to refresh impact decal %s for the %s graphics pipeline: %s"),
            *GetNameSafe(this),
            *URedFactionGraphicsPipelineSubsystem::DescribeGraphicsPipeline(
                GraphicsPipeline),
            *RefreshError);
    }

    // RefreshProceduralMeshMaterials applies the ordinary dynamic-mesh shadow
    // policy after committing its staged materials. Restore the decal overlay
    // invariant regardless of whether the caller selected Unreal or Original.
    DecalMeshComponent->SetCastShadow(false);
    DecalMeshComponent->SetCastHiddenShadow(false);
}

void ARedFactionWeaponImpactDecalActor::
    RefreshOwnedImpactDecalGraphicsPipeline(
        ARedFactionImportedLevelActor* LevelActor,
        const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    if (!IsValid(LevelActor))
    {
        return;
    }

    GActiveImpactDecals.RemoveAll([](
        const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Decal)
    {
        return !Decal.IsValid();
    });
    for (const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Candidate :
         GActiveImpactDecals)
    {
        ARedFactionWeaponImpactDecalActor* Decal = Candidate.Get();
        if (IsValid(Decal) &&
            Decal->SupportingLevelActor.Get() == LevelActor)
        {
            Decal->RefreshGraphicsPipelineVisual(GraphicsPipeline);
        }
    }
}

void ARedFactionWeaponImpactDecalActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    RefreshGraphicsPipelineVisual(NewPipeline);
}

void ARedFactionWeaponImpactDecalActor::ScheduleSupportingSurfaceValidation()
{
    UWorld* World = GetWorld();
    if (!World || !SupportingLevelActor.IsValid())
    {
        return;
    }
    SupportingSurfaceValidationAttemptsRemaining =
        ImpactDecalSupportValidationAttemptCount;
    SupportingSurfaceValidationMissCount = 0;
    World->GetTimerManager().SetTimer(
        SupportingSurfaceValidationTimerHandle,
        this,
        &ARedFactionWeaponImpactDecalActor::ValidateSupportingSurface,
        ImpactDecalSupportValidationIntervalSeconds,
        false);
}

void ARedFactionWeaponImpactDecalActor::ValidateSupportingSurface()
{
    ARedFactionImportedLevelActor* LevelActor = SupportingLevelActor.Get();
    UProceduralMeshComponent* LevelMesh = IsValid(LevelActor)
        ? LevelActor->ProceduralMeshComponent.Get()
        : nullptr;
    if (!LevelMesh || !bDecalConfigured)
    {
        Destroy();
        return;
    }

    const FVector Normal = ConfiguredSurfaceNormal.GetSafeNormal();
    FHitResult SupportHit;
    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(RedFactionImpactDecalSupport), true);
    QueryParams.AddIgnoredActor(this);
    const bool bSupported = LevelMesh->LineTraceComponent(
        SupportHit,
        ConfiguredImpactLocation + Normal * ImpactDecalSupportProbeDistanceCentimeters,
        ConfiguredImpactLocation - Normal * ImpactDecalSupportProbeDistanceCentimeters,
        QueryParams);
    SupportingSurfaceValidationMissCount = bSupported
        ? 0
        : SupportingSurfaceValidationMissCount + 1;
    if (SupportingSurfaceValidationMissCount >= 2)
    {
        Destroy();
        return;
    }

    --SupportingSurfaceValidationAttemptsRemaining;
    if (SupportingSurfaceValidationAttemptsRemaining > 0)
    {
        GetWorldTimerManager().SetTimer(
            SupportingSurfaceValidationTimerHandle,
            this,
            &ARedFactionWeaponImpactDecalActor::ValidateSupportingSurface,
            ImpactDecalSupportValidationIntervalSeconds,
            false);
    }
}

bool ARedFactionWeaponImpactDecalActor::SpawnImpactDecal(
    UObject* WorldContextObject,
    AActor* Owner,
    APawn* Instigator,
    ARedFactionImportedLevelActor* InSupportingLevelActor,
    const FVector& ImpactLocation,
    const FString& SurfaceTextureName,
    const bool bRicochet,
    const FString& ScorchBitmapName,
    const FVector& ScorchSizeCentimeters,
    const FString& GlassBitmapName,
    const FVector& GlassSizeCentimeters,
    const FString& RicochetBitmapName,
    const FVector& RicochetSizeCentimeters,
    const FVector& SurfaceNormal,
    const FVector& ForwardDirection,
    FString& OutError)
{
    const FResolvedImpactDecal Decal = ResolveImpactDecal(
        SurfaceTextureName,
        bRicochet,
        ScorchBitmapName,
        ScorchSizeCentimeters,
        GlassBitmapName,
        GlassSizeCentimeters,
        RicochetBitmapName,
        RicochetSizeCentimeters);
    if (Decal.BitmapName.IsEmpty())
    {
        OutError.Reset();
        return true;
    }

    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || World->GetNetMode() == NM_DedicatedServer)
    {
        OutError = TEXT("Impact decal presentation is unavailable without a render-capable world.");
        return false;
    }

    const FVector Normal = ResolveImpactDecalSurfaceNormal(
        SurfaceNormal,
        ForwardDirection);
    MakeRoomForImpactDecal(World);

    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = Owner;
    SpawnParameters.Instigator = Instigator;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ARedFactionWeaponImpactDecalActor* ImpactDecal =
        World->SpawnActor<ARedFactionWeaponImpactDecalActor>(
            StaticClass(),
            ImpactLocation + Normal * ImpactDecalSurfaceOffsetCentimeters,
            FRotator::ZeroRotator,
            SpawnParameters);
    if (!ImpactDecal)
    {
        OutError = TEXT("Unable to spawn the Red Faction impact decal actor.");
        return false;
    }

    ImpactDecal->SupportingLevelActor = InSupportingLevelActor;
    ImpactDecal->ConfiguredImpactLocation = ImpactLocation;

    if (!ImpactDecal->ConfigureImpactDecal(
            Decal.BitmapName,
            Decal.SizeCentimeters,
            Normal,
            ForwardDirection,
            OutError))
    {
        ImpactDecal->Destroy();
        return false;
    }

    GActiveImpactDecals.Add(ImpactDecal);
    ImpactDecal->ScheduleSupportingSurfaceValidation();
    OutError.Reset();
    return true;
}

int32 ARedFactionWeaponImpactDecalActor::DestroyOwnedDecalsInsideCutters(
    ARedFactionImportedLevelActor* LevelActor,
    const TArray<FVector>& WorldCutterOrigins,
    const float CutterRadiusCentimeters)
{
    if (!IsValid(LevelActor) || WorldCutterOrigins.IsEmpty() ||
        !FMath::IsFinite(CutterRadiusCentimeters) || CutterRadiusCentimeters < 0.0f)
    {
        return 0;
    }

    TArray<TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>> Candidates =
        GActiveImpactDecals;
    int32 DestroyedDecalCount = 0;
    for (const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Candidate : Candidates)
    {
        ARedFactionWeaponImpactDecalActor* Decal = Candidate.Get();
        if (!IsValid(Decal) || Decal->SupportingLevelActor.Get() != LevelActor ||
            !DoesImpactDecalOverlapCutter(
                Decal->ConfiguredImpactLocation,
                Decal->ConfiguredSizeCentimeters,
                WorldCutterOrigins,
                CutterRadiusCentimeters))
        {
            continue;
        }
        if (Decal->Destroy())
        {
            ++DestroyedDecalCount;
        }
    }
    GActiveImpactDecals.RemoveAll([](
        const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Decal)
    {
        return !Decal.IsValid();
    });
    return DestroyedDecalCount;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionWeaponImpactDecalGeometryTest,
    "UnrealRed.Weapon.ImpactDecalGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionWeaponImpactDecalGeometryTest::RunTest(const FString& Parameters)
{
    FRedFactionMeshSection Section;
    FString Error;
    if (!TestTrue(
            TEXT("A surface-aligned impact decal quad is generated"),
            BuildImpactDecalMeshSection(
                TEXT("bullethole01_A.tga"),
                FVector(20.0f, 10.0f, 20.0f),
                FVector::UpVector,
                FVector::ForwardVector,
                Section,
                Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("The impact decal has four vertices"), Section.Positions.Num(), 4);
    TestEqual(TEXT("The impact decal has two triangles"), Section.Indices.Num(), 6);
    TestEqual(TEXT("Both RF impact triangles select two-sided rendering"),
        Section.DoubleSidedTriangleCount, 2);
    TestTrue(TEXT("RF impact textures use source-alpha composition"),
        Section.bTransparent);
    TestTrue(TEXT("RF impact textures are not independently surface-lit"),
        Section.bFullBright);
    TestFalse(TEXT("RF impact textures do not use additive blending"),
        Section.bAdditive);
    TestFalse(TEXT("RF impact overlays retain surface depth testing"),
        Section.bDisableDepthTest);
    TestTrue(TEXT("The authored X size becomes the quad width"),
        FMath::IsNearlyEqual(FVector::Distance(Section.Positions[0], Section.Positions[1]), 20.0f));
    TestTrue(TEXT("The authored Y size becomes the quad height"),
        FMath::IsNearlyEqual(FVector::Distance(Section.Positions[0], Section.Positions[3]), 10.0f));
    for (const FVector& Position : Section.Positions)
    {
        TestTrue(TEXT("Every decal vertex lies in the impact plane"),
            FMath::IsNearlyZero(FVector::DotProduct(Position, FVector::UpVector)));
    }
    const FVector GeometricNormal = FVector::CrossProduct(
        Section.Positions[Section.Indices[1]] - Section.Positions[Section.Indices[0]],
        Section.Positions[Section.Indices[2]] - Section.Positions[Section.Indices[0]]).GetSafeNormal();
    TestTrue(TEXT("Impact winding faces the resolved contact normal"),
        FVector::DotProduct(GeometricNormal, FVector::UpVector) > 0.99f);
    TestTrue(TEXT("A reversed collision normal is corrected against shot travel"),
        ResolveImpactDecalSurfaceNormal(FVector::ForwardVector, FVector::ForwardVector)
            .Equals(-FVector::ForwardVector));
    TestTrue(TEXT("A committed cutter removes an overlapping impact rectangle"),
        DoesImpactDecalOverlapCutter(
            FVector::ZeroVector,
            FVector(20.0f, 10.0f, 20.0f),
            {FVector(15.0f, 0.0f, 0.0f)},
            5.0f));
    TestFalse(TEXT("A distant UnrealGeo cutter retains the impact mark"),
        DoesImpactDecalOverlapCutter(
            FVector::ZeroVector,
            FVector(20.0f, 10.0f, 20.0f),
            {FVector(100.0f, 0.0f, 0.0f)},
            5.0f));

    const FResolvedImpactDecal GlassDecal = ResolveImpactDecal(
        TEXT("textures/gls_window01.tga"),
        false,
        TEXT("bullethole01_A.tga"),
        FVector(10.0f),
        TEXT("bullethole02glass_A.tga"),
        FVector(30.0f),
        TEXT("Scrape.tga"),
        FVector(30.0f));
    TestEqual(TEXT("Glass surfaces select the authored glass bitmap"),
        GlassDecal.BitmapName, FString(TEXT("bullethole02glass_A.tga")));
    const FResolvedImpactDecal RicochetDecal = ResolveImpactDecal(
        TEXT("textures/gls_window01.tga"),
        true,
        TEXT("bullethole01_A.tga"),
        FVector(10.0f),
        TEXT("bullethole02glass_A.tga"),
        FVector(30.0f),
        TEXT("Scrape.tga"),
        FVector(30.0f));
    return TestEqual(TEXT("Ricochet selection takes priority over glass"),
        RicochetDecal.BitmapName, FString(TEXT("Scrape.tga")));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionImpactDecalGraphicsPipelineTransitionTest,
    "UnrealRed.Graphics.ImpactDecalPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionImpactDecalGraphicsPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    URedFactionImportLibrary::ResetRuntimePreviewCaches();

    struct FScopedImpactDecalGraphicsWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionImportedLevelActor* LevelActor = nullptr;
        ARedFactionWeaponImpactDecalActor* DecalActor = nullptr;

        ~FScopedImpactDecalGraphicsWorld()
        {
            if (IsValid(DecalActor))
            {
                DecalActor->Destroy();
            }
            if (IsValid(LevelActor))
            {
                LevelActor->Destroy();
            }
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
            TEXT("rf_impact_decal_graphics_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(TEXT("The impact-decal fixture has a game world"),
            Fixture.World))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
        Fixture.GameInstance->GetSubsystem<
            URedFactionGraphicsPipelineSubsystem>();
    if (!TestNotNull(TEXT("The impact-decal fixture has a graphics subsystem"),
            GraphicsSubsystem))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }
    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);

    Fixture.LevelActor =
        Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!TestNotNull(TEXT("The impact-decal fixture spawns a level actor"),
            Fixture.LevelActor))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }
    Fixture.LevelActor->bImportOnBeginPlay = false;
    Fixture.LevelActor->bSpawnLevelLights = false;
    Fixture.LevelActor->bApplyImportedEnvironmentLighting = false;
    Fixture.LevelActor->bBuildNavMeshOnImport = false;
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    if (!Fixture.LevelActor->HasActorBegunPlay())
    {
        Fixture.LevelActor->DispatchBeginPlay();
    }

    const FString TextureName(TEXT("impact_decal_pipeline_fixture.tga"));
    UTexture2D* OriginalSourceTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The impact-decal fixture primes immutable texture variants"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                TextureName,
                OriginalSourceTexture,
                PrimeError)) ||
        !TestNotNull(TEXT("The Original impact texture remains resident"),
            OriginalSourceTexture))
    {
        if (!PrimeError.IsEmpty())
        {
            AddError(PrimeError);
        }
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    FString SpawnError;
    if (!TestTrue(
            TEXT("The fixture spawns an Original impact mark"),
            ARedFactionWeaponImpactDecalActor::SpawnImpactDecal(
                Fixture.World,
                Fixture.LevelActor,
                nullptr,
                Fixture.LevelActor,
                FVector::ZeroVector,
                TEXT("stone_fixture.tga"),
                false,
                TextureName,
                FVector(20.0f, 10.0f, 20.0f),
                FString(),
                FVector::ZeroVector,
                FString(),
                FVector::ZeroVector,
                FVector::UpVector,
                -FVector::UpVector,
                SpawnError)))
    {
        AddError(SpawnError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    for (const TWeakObjectPtr<ARedFactionWeaponImpactDecalActor>& Candidate :
         GActiveImpactDecals)
    {
        if (Candidate.IsValid() && Candidate->GetWorld() == Fixture.World)
        {
            Fixture.DecalActor = Candidate.Get();
        }
    }
    if (!TestNotNull(TEXT("The spawned impact mark is registered"),
            Fixture.DecalActor))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }
    if (!Fixture.DecalActor->HasActorBegunPlay())
    {
        Fixture.DecalActor->DispatchBeginPlay();
    }

    UMaterialInstanceDynamic* OriginalMaterial =
        Cast<UMaterialInstanceDynamic>(
            Fixture.DecalActor->DecalMeshComponent->GetMaterial(0));
    UTexture* OriginalTexture = OriginalMaterial
        ? OriginalMaterial->K2_GetTextureParameterValue(TEXT("PreviewTexture"))
        : nullptr;
    TestNotNull(TEXT("Original impact marks bind a dynamic source material"),
        OriginalMaterial);
    TestTrue(TEXT("Original impact marks use bilinear RF sampling"),
        OriginalTexture && OriginalTexture->Filter == TF_Bilinear);
    TestFalse(TEXT("Original impact overlays do not cast mesh shadows"),
        Fixture.DecalActor->DecalMeshComponent->CastShadow);

    const FProcMeshSection* OriginalSection =
        Fixture.DecalActor->DecalMeshComponent->GetProcMeshSection(0);
    const int32 OriginalVertexCount = OriginalSection
        ? OriginalSection->ProcVertexBuffer.Num()
        : 0;
    const int32 OriginalIndexCount = OriginalSection
        ? OriginalSection->ProcIndexBuffer.Num()
        : 0;
    const FVector OriginalFirstPosition =
        OriginalSection && OriginalVertexCount > 0
            ? OriginalSection->ProcVertexBuffer[0].Position
            : FVector::ZeroVector;

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);

    UMaterialInstanceDynamic* UnrealMaterial =
        Cast<UMaterialInstanceDynamic>(
            Fixture.DecalActor->DecalMeshComponent->GetMaterial(0));
    UTexture* UnrealTexture = UnrealMaterial
        ? UnrealMaterial->K2_GetTextureParameterValue(TEXT("PreviewTexture"))
        : nullptr;
    TestNotEqual(TEXT("Unreal replaces the impact material instance"),
        UnrealMaterial,
        OriginalMaterial);
    TestNotEqual(TEXT("Unreal selects its immutable texture variant"),
        UnrealTexture,
        OriginalTexture);
    TestTrue(TEXT("Unreal impact marks follow texture-group sampling"),
        UnrealTexture && UnrealTexture->Filter == TF_Default);
    TestFalse(TEXT("Unreal impact overlays remain non-shadow-casting"),
        Fixture.DecalActor->DecalMeshComponent->CastShadow);

    const FProcMeshSection* UnrealSection =
        Fixture.DecalActor->DecalMeshComponent->GetProcMeshSection(0);
    TestTrue(
        TEXT("The graphics switch preserves the impact quad exactly"),
        UnrealSection &&
            UnrealSection->ProcVertexBuffer.Num() == OriginalVertexCount &&
            UnrealSection->ProcIndexBuffer.Num() == OriginalIndexCount &&
            OriginalVertexCount > 0 &&
            UnrealSection->ProcVertexBuffer[0].Position.Equals(
                OriginalFirstPosition));

    // Deliberately stale the mark, then prove the level's same-value Unreal
    // repair reaches registered persistent decals without a subsystem event.
    Fixture.DecalActor->RefreshGraphicsPipelineVisual(
        ERedFactionGraphicsPipeline::Original);
    UMaterialInstanceDynamic* StaleMaterial =
        Cast<UMaterialInstanceDynamic>(
            Fixture.DecalActor->DecalMeshComponent->GetMaterial(0));
    UTexture* StaleTexture = StaleMaterial
        ? StaleMaterial->K2_GetTextureParameterValue(TEXT("PreviewTexture"))
        : nullptr;
    TestTrue(TEXT("The repair fixture creates a stale Original decal"),
        StaleTexture && StaleTexture->Filter == TF_Bilinear);
    Fixture.LevelActor->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);
    UMaterialInstanceDynamic* RepairedMaterial =
        Cast<UMaterialInstanceDynamic>(
            Fixture.DecalActor->DecalMeshComponent->GetMaterial(0));
    UTexture* RepairedTexture = RepairedMaterial
        ? RepairedMaterial->K2_GetTextureParameterValue(TEXT("PreviewTexture"))
        : nullptr;
    TestTrue(TEXT("Reasserting Unreal repairs the persistent impact mark"),
        RepairedTexture && RepairedTexture->Filter == TF_Default);
    TestFalse(TEXT("Same-value repair preserves the no-shadow overlay policy"),
        Fixture.DecalActor->DecalMeshComponent->CastShadow);

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionImpactDecalRuntimeMemoryReleaseTest,
    "UnrealRed.Memory.ImpactDecal.ImmediateRuntimeRelease",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionImpactDecalRuntimeMemoryReleaseTest::RunTest(
    const FString& Parameters)
{
    ARedFactionWeaponImpactDecalActor* Actor =
        NewObject<ARedFactionWeaponImpactDecalActor>();
    if (!TestNotNull(TEXT("The decal teardown fixture exists"), Actor) ||
        !TestNotNull(
            TEXT("The decal teardown fixture owns its procedural mesh"),
            Actor->DecalMeshComponent.Get()))
    {
        return false;
    }

    FRedFactionMeshSection Section;
    FString Error;
    if (!TestTrue(
            TEXT("The teardown fixture can build decal geometry"),
            BuildImpactDecalMeshSection(
                TEXT("bullethole01_A.tga"),
                FVector(20.0f, 10.0f, 20.0f),
                FVector::UpVector,
                FVector::ForwardVector,
                Section,
                Error)))
    {
        AddError(Error);
        return false;
    }
    const TArray<FLinearColor> Colors;
    const TArray<FProcMeshTangent> Tangents;
    Actor->DecalMeshComponent->CreateMeshSection_LinearColor(
        0,
        Section.Positions,
        Section.Indices,
        Section.Normals,
        Section.UV0,
        Colors,
        Tangents,
        false);
    Actor->ConfiguredBitmapName = TEXT("bullethole01_A.tga");
    Actor->bDecalConfigured = true;

    TestEqual(
        TEXT("The fixture owns one decal mesh section"),
        Actor->DecalMeshComponent->GetNumSections(),
        1);
    TestTrue(
        TEXT("The fixture owns configured bitmap storage"),
        !Actor->ConfiguredBitmapName.IsEmpty());

    const auto VerifyReleased = [this, Actor]()
    {
        TestEqual(
            TEXT("Decal mesh sections release immediately"),
            Actor->DecalMeshComponent->GetNumSections(),
            0);
        TestTrue(
            TEXT("Configured bitmap storage releases immediately"),
            Actor->ConfiguredBitmapName.IsEmpty());
        TestFalse(
            TEXT("The decal leaves configured runtime state"),
            Actor->bDecalConfigured);
    };

    Actor->ReleaseRuntimeMemory();
    VerifyReleased();
    Actor->ReleaseRuntimeMemory();
    VerifyReleased();
    return !HasAnyErrors();
}
#endif
