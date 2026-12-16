#include "RedFactionUnrealGeoImpactFxActor.h"

#include "Components/PointLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "RedFactionGraphicsPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

ARedFactionUnrealGeoImpactFxActor::ARedFactionUnrealGeoImpactFxActor()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(30.0f);
    SetNetCullDistanceSquared(FMath::Square(12000.0f));

    ImpactLightComponent = CreateDefaultSubobject<UPointLightComponent>(TEXT("UnrealGeoImpactLight"));
    SetRootComponent(ImpactLightComponent);
    ImpactLightComponent->SetMobility(EComponentMobility::Movable);
    ImpactLightComponent->SetCastShadows(false);
    ImpactLightComponent->SetUseInverseSquaredFalloff(false);
    ImpactLightComponent->SetLightFalloffExponent(6.0f);
    ImpactLightComponent->SetVolumetricScatteringIntensity(0.65f);
    ImpactLightComponent->SetLightingChannels(true, false, false);
    ImpactLightComponent->SetIntensity(0.0f);

    CavityFillLightComponent = CreateDefaultSubobject<UPointLightComponent>(
        TEXT("UnrealGeoCavityFillLight"));
    CavityFillLightComponent->SetupAttachment(ImpactLightComponent);
    CavityFillLightComponent->SetMobility(EComponentMobility::Movable);
    CavityFillLightComponent->SetCastShadows(true);
    CavityFillLightComponent->SetUseInverseSquaredFalloff(true);
    CavityFillLightComponent->SetVolumetricScatteringIntensity(0.18f);
    CavityFillLightComponent->SetLightingChannels(true, false, false);
    CavityFillLightComponent->SetIntensity(0.0f);
    CavityFillLightComponent->SetVisibility(false);

#if PLATFORM_MAC
    // Keep transient damage lights on the same supported macOS path as the
    // imported movable-light pool.
    ImpactLightComponent->bAllowMegaLights = false;
    CavityFillLightComponent->bAllowMegaLights = false;
#endif
}

void ARedFactionUnrealGeoImpactFxActor::BeginPlay()
{
    Super::BeginPlay();

    if (UGameInstance* GameInstance = GetGameInstance())
    {
        if (URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
                GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>())
        {
            GraphicsPipelineChangedHandle = GraphicsSubsystem->OnGraphicsPipelineChanged().AddUObject(
                this,
                &ARedFactionUnrealGeoImpactFxActor::HandleGraphicsPipelineChanged);
        }
    }

    ApplyGraphicsPipelineProfile();
}

void ARedFactionUnrealGeoImpactFxActor::EndPlay(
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

    Super::EndPlay(EndPlayReason);
}

void ARedFactionUnrealGeoImpactFxActor::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    ImpactAge += FMath::Max(DeltaSeconds, 0.0f);
    const float SafeDuration = FMath::Max(ImpactState.Duration, 0.01f);
    const float LifeAlpha = FMath::Clamp(ImpactAge / SafeDuration, 0.0f, 1.0f);
    const float Fade = FMath::Pow(1.0f - LifeAlpha, 2.4f);
    const bool bImpactLightAlive =
        bImpactFlashLightingEnabled && LifeAlpha < 1.0f;
    ImpactLightComponent->SetIntensity(
        bImpactLightAlive ? ImpactState.PeakIntensity * Fade : 0.0f);
    ImpactLightComponent->SetVisibility(bImpactLightAlive);

    const float SafeCavityDuration = FMath::Max(
        ImpactState.CavityDuration,
        0.01f);
    const float CavityLifeAlpha = FMath::Clamp(
        ImpactAge / SafeCavityDuration,
        0.0f,
        1.0f);
    const float CavityFade = FMath::Pow(1.0f - CavityLifeAlpha, 1.65f);
    const bool bCavityLightAlive =
        bCavityFillLightingEnabled && CavityLifeAlpha < 1.0f;
    CavityFillLightComponent->SetIntensity(
        bCavityLightAlive
            ? ImpactState.CavityPeakIntensity * CavityFade
            : 0.0f);
    CavityFillLightComponent->SetVisibility(bCavityLightAlive);

    if (ImpactAge >= FMath::Max(SafeDuration, SafeCavityDuration))
    {
        CavityFillLightComponent->SetVisibility(false);
        SetActorTickEnabled(false);
    }
}

void ARedFactionUnrealGeoImpactFxActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(ARedFactionUnrealGeoImpactFxActor, ImpactState);
}

void ARedFactionUnrealGeoImpactFxActor::ConfigureImpact(const FUnrealGeoImpactFxState& InState)
{
    ImpactState = InState;
    ImpactState.PeakIntensity = FMath::Max(ImpactState.PeakIntensity, 0.0f);
    ImpactState.AttenuationRadius = FMath::Max(ImpactState.AttenuationRadius, 100.0f);
    ImpactState.Duration = FMath::Clamp(ImpactState.Duration, 0.05f, 1.0f);
    if (ImpactState.CavityLightOffset.ContainsNaN())
    {
        ImpactState.CavityLightOffset = FVector::ZeroVector;
    }
    ImpactState.CavityPeakIntensity = FMath::Max(
        ImpactState.CavityPeakIntensity,
        0.0f);
    ImpactState.CavityAttenuationRadius = FMath::Max(
        ImpactState.CavityAttenuationRadius,
        100.0f);
    ImpactState.CavityDuration = FMath::Clamp(
        ImpactState.CavityDuration,
        0.05f,
        8.0f);
    ImpactAge = 0.0f;
    ApplyImpactState();
    ApplyGraphicsPipelineProfile();
    SetLifeSpan(FMath::Max(ImpactState.Duration, ImpactState.CavityDuration) + 0.5f);
    ForceNetUpdate();
}

void ARedFactionUnrealGeoImpactFxActor::OnRep_ImpactState()
{
    ImpactAge = 0.0f;
    ApplyImpactState();
    ApplyGraphicsPipelineProfile();
}

void ARedFactionUnrealGeoImpactFxActor::ApplyImpactState()
{
    ImpactLightComponent->SetLightColor(ImpactState.LightColor, false);
    ImpactLightComponent->SetAttenuationRadius(ImpactState.AttenuationRadius);
    ImpactLightComponent->SetIntensity(ImpactState.PeakIntensity);
    ImpactLightComponent->SetVisibility(true);
    CavityFillLightComponent->SetRelativeLocation(ImpactState.CavityLightOffset);
    CavityFillLightComponent->SetLightColor(
        ImpactState.CavityLightColor,
        false);
    CavityFillLightComponent->SetAttenuationRadius(
        ImpactState.CavityAttenuationRadius);
    CavityFillLightComponent->SetIntensity(0.0f);
    CavityFillLightComponent->SetVisibility(false);
    SetActorTickEnabled(true);
}

void ARedFactionUnrealGeoImpactFxActor::ApplyGraphicsPipelineProfile()
{
    if (!ImpactLightComponent || !CavityFillLightComponent)
    {
        return;
    }

    const ERedFactionGraphicsPipeline GraphicsPipeline =
        URedFactionGraphicsPipelineSubsystem::ResolveGraphicsPipeline(this);
    const FRedFactionGraphicsPipelineProfile PipelineProfile =
        FRedFactionGraphicsPipelineProfile::ForPipeline(GraphicsPipeline);
    const bool bUseOriginalGraphicsPipeline =
        GraphicsPipeline == ERedFactionGraphicsPipeline::Original;
    bImpactFlashLightingEnabled = !bUseOriginalGraphicsPipeline;
    bCavityFillLightingEnabled =
        PipelineProfile.bUseUnrealGeoCavityFillLight;
    // Both lights are UnrealGeo compatibility effects. RF's decoded ordinary
    // impact/VClip/explosion closure creates no renderer point light, so the
    // Original pipeline disables them instead of approximating one.
    ImpactLightComponent->SetLightingChannels(
        true,
        false,
        false);
    CavityFillLightComponent->SetLightingChannels(
        !bUseOriginalGraphicsPipeline,
        false,
        false);
    ImpactLightComponent->SetCastShadows(PipelineProfile.bCastDynamicMeshShadows);
    ImpactLightComponent->SetUseInverseSquaredFalloff(
        PipelineProfile.bUseInverseSquaredRuntimeLightFalloff);
    ImpactLightComponent->SetLightFalloffExponent(6.0f);
    ImpactLightComponent->SetVolumetricScatteringIntensity(
        PipelineProfile.bUseVolumetricFog ? 0.65f : 0.0f);

    CavityFillLightComponent->SetCastShadows(
        PipelineProfile.bCastDynamicMeshShadows);
    CavityFillLightComponent->SetUseInverseSquaredFalloff(
        PipelineProfile.bUseInverseSquaredRuntimeLightFalloff);
    CavityFillLightComponent->SetLightFalloffExponent(4.0f);
    CavityFillLightComponent->SetVolumetricScatteringIntensity(
        PipelineProfile.bUseVolumetricFog ? 0.18f : 0.0f);
    CavityFillLightComponent->SetAffectGlobalIllumination(
        bCavityFillLightingEnabled);
    CavityFillLightComponent->SetIndirectLightingIntensity(
        PipelineProfile.UnrealGeoCavityLightIndirectIntensity);
    CavityFillLightComponent->SetInverseExposureBlend(
        PipelineProfile.UnrealGeoCavityLightInverseExposureBlend);
    const float SourceRadius = FMath::Clamp(
        ImpactState.CavityAttenuationRadius * 0.08f,
        12.0f,
        80.0f);
    CavityFillLightComponent->SetSourceRadius(SourceRadius);
    CavityFillLightComponent->SetSoftSourceRadius(SourceRadius * 0.5f);

    const float SafeImpactDuration = FMath::Max(
        ImpactState.Duration,
        0.01f);
    const float ImpactLifeAlpha = FMath::Clamp(
        ImpactAge / SafeImpactDuration,
        0.0f,
        1.0f);
    const bool bImpactLightAlive =
        bImpactFlashLightingEnabled && ImpactLifeAlpha < 1.0f;
    ImpactLightComponent->SetIntensity(
        bImpactLightAlive
            ? ImpactState.PeakIntensity *
                FMath::Pow(1.0f - ImpactLifeAlpha, 2.4f)
            : 0.0f);
    ImpactLightComponent->SetVisibility(bImpactLightAlive);

    const float SafeCavityDuration = FMath::Max(
        ImpactState.CavityDuration,
        0.01f);
    const float CavityLifeAlpha = FMath::Clamp(
        ImpactAge / SafeCavityDuration,
        0.0f,
        1.0f);
    const bool bCavityLightAlive =
        bCavityFillLightingEnabled && CavityLifeAlpha < 1.0f;
    CavityFillLightComponent->SetIntensity(
        bCavityLightAlive
            ? ImpactState.CavityPeakIntensity *
                FMath::Pow(1.0f - CavityLifeAlpha, 1.65f)
            : 0.0f);
    CavityFillLightComponent->SetVisibility(bCavityLightAlive);
    ImpactLightComponent->MarkRenderStateDirty();
    CavityFillLightComponent->MarkRenderStateDirty();
}

void ARedFactionUnrealGeoImpactFxActor::HandleGraphicsPipelineChanged(
    const ERedFactionGraphicsPipeline NewPipeline)
{
    static_cast<void>(NewPipeline);
    ApplyGraphicsPipelineProfile();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionUnrealGeoCavityImpactLightingTest,
    "UnrealRed.UnrealGeo.Rendering.CavityImpactLighting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionUnrealGeoCavityImpactLightingTest::RunTest(
    const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FScopedCavityLightingWorld
    {
        UGameInstance* GameInstance = nullptr;
        UWorld* World = nullptr;
        ARedFactionUnrealGeoImpactFxActor* ImpactFx = nullptr;

        ~FScopedCavityLightingWorld()
        {
            if (IsValid(ImpactFx))
            {
                ImpactFx->Destroy();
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
            TEXT("UnrealGeoCavityLighting_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.GameInstance->GetWorld();
    if (!TestNotNull(
            TEXT("The cavity-lighting fixture has a game world"),
            Fixture.World))
    {
        return false;
    }

    URedFactionGraphicsPipelineSubsystem* GraphicsSubsystem =
        Fixture.GameInstance->GetSubsystem<URedFactionGraphicsPipelineSubsystem>();
    if (!TestNotNull(
            TEXT("The cavity-lighting fixture has a graphics subsystem"),
            GraphicsSubsystem))
    {
        return false;
    }
    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Original);
    Fixture.ImpactFx =
        Fixture.World->SpawnActor<ARedFactionUnrealGeoImpactFxActor>();
    if (!TestNotNull(
            TEXT("The cavity-lighting fixture spawns an impact actor"),
            Fixture.ImpactFx))
    {
        return false;
    }
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    if (!Fixture.ImpactFx->HasActorBegunPlay())
    {
        // Commandlet dummy worlds do not always dispatch transient FX actors.
        Fixture.ImpactFx->DispatchBeginPlay();
    }
    TestTrue(
        TEXT("The cavity-lighting actor entered its production lifecycle"),
        Fixture.ImpactFx->HasActorBegunPlay());

    FUnrealGeoImpactFxState ImpactState;
    ImpactState.PeakIntensity = 4000.0f;
    ImpactState.Duration = 0.22f;
    ImpactState.CavityLightOffset = FVector(125.0f, -40.0f, 20.0f);
    ImpactState.CavityPeakIntensity = 1600.0f;
    ImpactState.CavityAttenuationRadius = 1100.0f;
    ImpactState.CavityDuration = 1.6f;
    Fixture.ImpactFx->ConfigureImpact(ImpactState);

    TestFalse(
        TEXT("Original does not synthesize an impact renderer light absent from RF"),
        Fixture.ImpactFx->ImpactLightComponent->IsVisible());
    TestEqual(
        TEXT("Original impact compatibility-light energy is zero"),
        Fixture.ImpactFx->ImpactLightComponent->Intensity,
        0.0f);
    TestFalse(
        TEXT("Original does not add the Unreal cavity fill"),
        Fixture.ImpactFx->CavityFillLightComponent->IsVisible());
    TestFalse(
        TEXT("Original impact compatibility light never targets the projected-world channel"),
        Fixture.ImpactFx->ImpactLightComponent->LightingChannels.bChannel1);
    TestTrue(
        TEXT("The replicated offset places the fill inside the committed cavity"),
        Fixture.ImpactFx->CavityFillLightComponent->GetRelativeLocation().Equals(
            ImpactState.CavityLightOffset,
            0.01f));

    GraphicsSubsystem->SetGraphicsPipeline(
        ERedFactionGraphicsPipeline::Unreal);
    TestTrue(
        TEXT("Switching to Unreal activates the compatibility impact flash"),
        Fixture.ImpactFx->ImpactLightComponent->IsVisible() &&
            Fixture.ImpactFx->ImpactLightComponent->Intensity > 0.0f);
    TestTrue(
        TEXT("Switching to Unreal activates the interior fill"),
        Fixture.ImpactFx->CavityFillLightComponent->IsVisible() &&
            Fixture.ImpactFx->CavityFillLightComponent->Intensity > 0.0f);
    TestTrue(
        TEXT("Unreal uses inverse-square cavity-light falloff"),
        Fixture.ImpactFx->CavityFillLightComponent->bUseInverseSquaredFalloff);
    TestTrue(
        TEXT("Unreal cavity lighting can contribute to modern indirect lighting"),
        Fixture.ImpactFx->CavityFillLightComponent->bAffectGlobalIllumination);
    TestTrue(
        TEXT("Unreal retains physically grounded cavity-light shadows"),
        Fixture.ImpactFx->CavityFillLightComponent->CastShadows);
    TestTrue(
        TEXT("Unreal uses neutral one-to-one indirect bounce energy"),
        FMath::IsNearlyEqual(
            Fixture.ImpactFx->CavityFillLightComponent->IndirectLightingIntensity,
            1.0f));
    TestTrue(
        TEXT("Unreal damage lights target the modern world channel only"),
        Fixture.ImpactFx->ImpactLightComponent->LightingChannels.bChannel0 &&
            !Fixture.ImpactFx->ImpactLightComponent->LightingChannels.bChannel1 &&
            Fixture.ImpactFx->CavityFillLightComponent->LightingChannels.bChannel0 &&
            !Fixture.ImpactFx->CavityFillLightComponent->LightingChannels.bChannel1);
#if PLATFORM_MAC
    TestFalse(
        TEXT("The breach light avoids unsupported macOS MegaLights presentation"),
        Fixture.ImpactFx->ImpactLightComponent->bAllowMegaLights);
    TestFalse(
        TEXT("The cavity fill avoids unsupported macOS MegaLights presentation"),
        Fixture.ImpactFx->CavityFillLightComponent->bAllowMegaLights);
#endif

    Fixture.ImpactFx->Tick(0.30f);
    TestFalse(
        TEXT("The breach flash expires independently"),
        Fixture.ImpactFx->ImpactLightComponent->IsVisible());
    TestTrue(
        TEXT("The deeper cavity fill remains while the breach flash expires"),
        Fixture.ImpactFx->CavityFillLightComponent->IsVisible() &&
            Fixture.ImpactFx->CavityFillLightComponent->Intensity > 0.0f);

    Fixture.ImpactFx->Tick(1.40f);
    TestFalse(
        TEXT("The Unreal cavity fill is bounded rather than persistent"),
        Fixture.ImpactFx->CavityFillLightComponent->IsVisible());
    return !HasAnyErrors();
}
#endif
