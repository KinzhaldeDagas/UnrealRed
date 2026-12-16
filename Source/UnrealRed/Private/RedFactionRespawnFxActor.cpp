#include "RedFactionRespawnFxActor.h"

#include "Engine/GameInstance.h"
#include "ProceduralMeshComponent.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "RedFactionPBRMaterialLibrary.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionRespawnFx, Log, All);

namespace
{
    const FString& GetRetailRespawnVfxLogicalFileName()
    {
        static const FString LogicalFileName(TEXT("respawn"));
        return LogicalFileName;
    }
}

ARedFactionRespawnFxActor::ARedFactionRespawnFxActor()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = false;

    EffectMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("RespawnEffect"));
    SetRootComponent(EffectMeshComponent);
    EffectMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    EffectMeshComponent->SetGenerateOverlapEvents(false);
    EffectMeshComponent->SetMobility(EComponentMobility::Movable);
    EffectMeshComponent->SetCastShadow(false);
}

void ARedFactionRespawnFxActor::BeginPlay()
{
    Super::BeginPlay();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle =
                GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                    this,
                    &ARedFactionRespawnFxActor::HandleGraphicsPipelineChanged);
        }
    }
}

void ARedFactionRespawnFxActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason)
{
    if (GraphicsPipelineChangedHandle.IsValid())
    {
        if (UGameInstance* GameInstance = GetGameInstance())
        {
            if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                    GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
            {
                GraphicsSubsystem->OnGraphicsPipelineChanged().Remove(
                    GraphicsPipelineChangedHandle);
            }
        }
        GraphicsPipelineChangedHandle.Reset();
    }

    EffectVisualSections.Empty();
    Super::EndPlay(EndPlayReason);
}

bool ARedFactionRespawnFxActor::Configure(
    ARedFactionBrowserCharacter* InSourceCharacter,
    ARedFactionImportedLevelActor* InLevelActor,
    const float InInitialAgeSeconds,
    FString& OutError)
{
    if (!IsValid(InSourceCharacter) || !EffectMeshComponent)
    {
        OutError = TEXT("Invalid Red Faction respawn-effect source.");
        return false;
    }

    SourceCharacter = InSourceCharacter;
    LevelActor = InLevelActor;
    EffectAgeSeconds = FMath::Max(InInitialAgeSeconds, 0.0f);

    SetActorLocationAndRotation(
        InSourceCharacter->GetActorLocation(),
        InSourceCharacter->GetActorRotation(),
        false,
        nullptr,
        ETeleportType::TeleportPhysics);
    AttachToActor(InSourceCharacter, FAttachmentTransformRules::KeepWorldTransform);
    ActiveRespawnVfxLogicalFileName.Reset();

    // Replication can deliver this short event after it began on the server.
    // Decode frame zero first to obtain playback metadata, then advance to the
    // synchronized elapsed frame rather than extending the effect locally.
    if (!ApplyFrame(0, OutError))
    {
        return false;
    }
    if (FrameCount <= 0 || FramesPerSecond <= 0.0f || DurationSeconds <= 0.0f)
    {
        OutError = FString::Printf(
            TEXT("respawn.vfx returned invalid playback metadata (frames=%d fps=%.3f duration=%.3f)."),
            FrameCount,
            FramesPerSecond,
            DurationSeconds);
        if (!ActiveRespawnVfxLogicalFileName.IsEmpty())
        {
            OutError = FString::Printf(
                TEXT("%s returned invalid playback metadata (frames=%d fps=%.3f duration=%.3f)."),
                *ActiveRespawnVfxLogicalFileName,
                FrameCount,
                FramesPerSecond,
                DurationSeconds);
        }
        return false;
    }

    if (EffectAgeSeconds >= DurationSeconds)
    {
        OutError = FString::Printf(
            TEXT("%s presentation arrived after its %.3f second lifetime."),
            *ActiveRespawnVfxLogicalFileName,
            DurationSeconds);
        return false;
    }

    const int32 InitialFrameIndex = FMath::Clamp(
        FMath::FloorToInt(EffectAgeSeconds * FramesPerSecond),
        0,
        FrameCount - 1);
    if (InitialFrameIndex != CurrentFrameIndex &&
        !ApplyFrame(InitialFrameIndex, OutError))
    {
        return false;
    }

    bConfigured = true;
    OutError.Reset();
    return true;
}

void ARedFactionRespawnFxActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bConfigured)
    {
        return;
    }
    if (!SourceCharacter.IsValid() || SourceCharacter->IsCombatDead())
    {
        Destroy();
        return;
    }
    if (ARedFactionImportedLevelActor* ImportedLevelActor = LevelActor.Get();
        IsValid(ImportedLevelActor) && ImportedLevelActor->IsImportedWorldPaused())
    {
        return;
    }

    // This is a fixed-duration one-shot. Preserve real elapsed time across a
    // hitch so a late frame cannot stretch retail's 0.5 second lifetime.
    EffectAgeSeconds += FMath::Max(DeltaSeconds, 0.0f);
    if (EffectAgeSeconds >= DurationSeconds)
    {
        Destroy();
        return;
    }

    const int32 DesiredFrameIndex = FMath::Clamp(
        FMath::FloorToInt(EffectAgeSeconds * FramesPerSecond),
        0,
        FrameCount - 1);
    if (DesiredFrameIndex != CurrentFrameIndex)
    {
        FString FrameError;
        if (!ApplyFrame(DesiredFrameIndex, FrameError))
        {
            UE_LOG(
                LogRedFactionRespawnFx,
                Warning,
                TEXT("Unable to advance decoded %s: %s"),
                *ActiveRespawnVfxLogicalFileName,
                *FrameError);
            Destroy();
        }
    }
}

bool ARedFactionRespawnFxActor::ApplyFrame(
    const int32 FrameIndex,
    FString& OutError,
    const TOptional<ERedFactionGraphicsPipeline> GraphicsPipelineOverride)
{
    TArray<FRedFactionMeshSection> ResolvedSections;
    int32 DecodedFrameCount = 0;
    float DecodedFramesPerSecond = 0.0f;
    float DecodedDurationSeconds = 0.0f;
    const FString& LogicalFileName = GetRetailRespawnVfxLogicalFileName();
    if (URedFactionImportLibrary::LoadVirtualVfxFrameSections(
            this,
            LogicalFileName,
            FrameIndex,
            ResolvedSections,
            DecodedFrameCount,
            DecodedFramesPerSecond,
            DecodedDurationSeconds,
            OutError) &&
        URedFactionImportLibrary::BuildProceduralMeshFromSections(
            this,
            EffectMeshComponent,
            ResolvedSections,
            false,
            OutError,
            GraphicsPipelineOverride))
    {
        ActiveRespawnVfxLogicalFileName = LogicalFileName;
        EffectVisualSections = MoveTemp(ResolvedSections);
        FrameCount = DecodedFrameCount;
        FramesPerSecond = DecodedFramesPerSecond;
        DurationSeconds = DecodedDurationSeconds;
        CurrentFrameIndex = FMath::Clamp(
            FrameIndex,
            0,
            FMath::Max(FrameCount - 1, 0));
        OutError.Reset();
        return true;
    }

    ActiveRespawnVfxLogicalFileName.Reset();
    EffectVisualSections.Reset();
    const FString DecodeError = OutError;
    OutError = FString::Printf(
        TEXT("Unable to decode literal respawn.vfx: %s"),
        *DecodeError);
    return false;
}

void ARedFactionRespawnFxActor::RefreshGraphicsPipelineVisual(
    const ERedFactionGraphicsPipeline GraphicsPipeline)
{
    FString RefreshError;
    const bool bHasLiveVisual =
        EffectMeshComponent &&
        EffectMeshComponent->GetNumSections() > 0 &&
        !EffectVisualSections.IsEmpty();
    if (bHasLiveVisual)
    {
        if (!URedFactionImportLibrary::RefreshProceduralMeshMaterials(
                this,
                EffectMeshComponent,
                EffectVisualSections,
                RefreshError,
                GraphicsPipeline))
        {
            UE_LOG(
                LogRedFactionRespawnFx,
                Warning,
                TEXT("Unable to refresh the active respawn VFX materials: %s"),
                *RefreshError);
        }
        return;
    }

    // Recover only a legacy/uninitialized live frame. Normal Experience
    // transitions retain the decoded frame and rebind its materials in place.
    if (bConfigured && CurrentFrameIndex != INDEX_NONE &&
        !ApplyFrame(CurrentFrameIndex, RefreshError, GraphicsPipeline))
    {
        UE_LOG(
            LogRedFactionRespawnFx,
            Warning,
            TEXT("Unable to recover the active respawn VFX presentation: %s"),
            *RefreshError);
    }
}

void ARedFactionRespawnFxActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    RefreshGraphicsPipelineVisual(NewPipeline);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRespawnFxMaterialOnlyPipelineTransitionTest,
    "UnrealRed.Graphics.RespawnFxMaterialOnlyPipelineTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRespawnFxMaterialOnlyPipelineTransitionTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    TStrongObjectPtr<URedFactionPBRMaterialLibrary> Library(
        LoadObject<URedFactionPBRMaterialLibrary>(
            nullptr,
            TEXT("/Game/RedFaction/PBR/Data/DA_RFPBRMaterialLibrary.DA_RFPBRMaterialLibrary")));
    if (!TestNotNull(TEXT("The respawn-VFX transition can load the shipped PBR library"), Library.Get()) ||
        !TestTrue(TEXT("The shipped PBR library has a respawn-VFX fixture"), Library->Entries.Num() > 0))
    {
        return false;
    }

    const FString LogicalName = Library->Entries[0].LogicalName;
    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    UTexture2D* OriginalTexture = nullptr;
    FString PrimeError;
    if (!TestTrue(
            TEXT("The respawn-VFX transition primes isolated pipeline texture variants"),
            URedFactionImportLibrary::PrimeSyntheticRuntimePreviewTextureForAutomation(
                LogicalName,
                OriginalTexture,
                PrimeError)))
    {
        AddError(PrimeError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    ARedFactionRespawnFxActor* Actor = NewObject<ARedFactionRespawnFxActor>(
        GetTransientPackage(),
        NAME_None,
        RF_Transient);
    if (!TestNotNull(TEXT("The respawn-VFX transition fixture is available"), Actor))
    {
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    FRedFactionMeshSection SourceSection;
    SourceSection.TextureName = LogicalName;
    SourceSection.Positions = {
        FVector(0.0, 0.0, 0.0),
        FVector(72.0, 0.0, 0.0),
        FVector(0.0, 72.0, 0.0),
    };
    SourceSection.Indices = {0, 1, 2};
    SourceSection.Normals.Init(FVector::UpVector, 3);
    SourceSection.UV0 = {
        FVector2D(0.0, 0.0),
        FVector2D(1.0, 0.0),
        FVector2D(0.0, 1.0),
    };
    SourceSection.VertexColors.Init(FLinearColor::White, 3);
    Actor->EffectVisualSections = {SourceSection};

    FString BuildError;
    if (!TestTrue(
            TEXT("The Original respawn-VFX fixture builds"),
            URedFactionImportLibrary::BuildProceduralMeshFromSections(
                Actor,
                Actor->EffectMeshComponent,
                Actor->EffectVisualSections,
                false,
                BuildError,
                ERedFactionGraphicsPipeline::Original)))
    {
        AddError(BuildError);
        URedFactionImportLibrary::ResetRuntimePreviewCaches();
        return false;
    }

    UMaterialInterface* OriginalMaterial = Actor->EffectMeshComponent->GetMaterial(0);
    const TArray<FVector> LiveVertices = {
        FVector(16.0, 5.0, 9.0),
        FVector(88.0, 5.0, 9.0),
        FVector(16.0, 77.0, 9.0),
    };
    const TArray<FVector2D> EmptyUVs;
    const TArray<FProcMeshTangent> EmptyTangents;
    Actor->EffectMeshComponent->UpdateMeshSection_LinearColor(
        0,
        LiveVertices,
        SourceSection.Normals,
        SourceSection.UV0,
        EmptyUVs,
        EmptyUVs,
        EmptyUVs,
        SourceSection.VertexColors,
        EmptyTangents);

    const FRotator LiveRotation(4.0, 132.0, -6.0);
    const FVector LiveScale(1.4, 1.4, 1.4);
    Actor->EffectMeshComponent->SetRelativeRotation(LiveRotation);
    Actor->EffectMeshComponent->SetRelativeScale3D(LiveScale);
    Actor->ActiveRespawnVfxLogicalFileName = TEXT("respawn");
    Actor->FrameCount = 6;
    Actor->CurrentFrameIndex = 3;
    Actor->FramesPerSecond = 12.0f;
    Actor->DurationSeconds = 0.5f;
    Actor->EffectAgeSeconds = 0.27f;
    Actor->bConfigured = true;

    Actor->RefreshGraphicsPipelineVisual(ERedFactionGraphicsPipeline::Unreal);

    const FProcMeshSection* LiveSection =
        Actor->EffectMeshComponent->GetProcMeshSection(0);
    if (TestNotNull(TEXT("The respawn VFX keeps its live procedural section"), LiveSection))
    {
        TestEqual(TEXT("The respawn VFX keeps its live vertex count"),
            LiveSection->ProcVertexBuffer.Num(), LiveVertices.Num());
        for (int32 VertexIndex = 0; VertexIndex < LiveVertices.Num(); ++VertexIndex)
        {
            TestTrue(
                TEXT("The respawn transition preserves each live vertex"),
                LiveSection->ProcVertexBuffer[VertexIndex].Position.Equals(
                    LiveVertices[VertexIndex],
                    0.01));
        }
    }

    UMaterialInstanceDynamic* UnrealMaterial = Cast<UMaterialInstanceDynamic>(
        Actor->EffectMeshComponent->GetMaterial(0));
    TestNotNull(TEXT("The respawn VFX receives an Unreal material"), UnrealMaterial);
    if (UnrealMaterial)
    {
        TestTrue(TEXT("The respawn VFX replaces its Original material"),
            UnrealMaterial != OriginalMaterial);
        TestTrue(
            TEXT("An eligible respawn VFX surface receives the shipped PBR response"),
            FMath::IsNearlyEqual(
                UnrealMaterial->K2_GetScalarParameterValue(TEXT("PreviewPBREnabled")),
                1.0f));
    }
    TestTrue(TEXT("The respawn VFX keeps its orientation"),
        Actor->EffectMeshComponent->GetRelativeRotation().Equals(LiveRotation, 0.01));
    TestTrue(TEXT("The respawn VFX keeps its scale"),
        Actor->EffectMeshComponent->GetRelativeScale3D().Equals(LiveScale, 0.01));
    TestTrue(
        TEXT("The transition preserves the respawn frame and lifetime clocks"),
        Actor->FrameCount == 6 &&
            Actor->CurrentFrameIndex == 3 &&
            FMath::IsNearlyEqual(Actor->FramesPerSecond, 12.0f) &&
            FMath::IsNearlyEqual(Actor->DurationSeconds, 0.5f) &&
            FMath::IsNearlyEqual(Actor->EffectAgeSeconds, 0.27f));

    URedFactionImportLibrary::ResetRuntimePreviewCaches();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionRespawnFxLiteralSelectionTest,
    "UnrealRed.Respawn.RespawnFxLiteralSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionRespawnFxLiteralSelectionTest::RunTest(const FString& Parameters)
{
    return TestEqual(
        TEXT("Retail multiplayer Entity creation always selects literal respawn.vfx"),
        GetRetailRespawnVfxLogicalFileName(),
        FString(TEXT("respawn")));
}
#endif
