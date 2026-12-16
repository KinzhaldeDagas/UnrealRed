#include "RedFactionGlassPipeline.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RedFactionMaterialPhysics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionGlassPipeline, Log, All);

FRedFactionGlassPipelineProfile FRedFactionGlassPipelineProfile::ForPipeline(
    const ERedFactionGlassPipeline Pipeline)
{
    FRedFactionGlassPipelineProfile Profile;
    const FRedFactionMaterialPhysics& GlassPhysics =
        GetRedFactionMaterialPhysics(ERedFactionMaterialId::Glass);
    Profile.Elasticity = GlassPhysics.Elasticity;
    Profile.Friction = GlassPhysics.Friction;
    Profile.DensityKilogramsPerCubicMeter =
        GlassPhysics.DensityKilogramsPerCubicMeter;

    if (ResolveRedFactionGlassPipeline(Pipeline) ==
        ERedFactionGlassPipeline::Unreal)
    {
        Profile.bUseDecodedParticleMotion = false;
        Profile.bUseChaosRigidBodies = true;
        Profile.bPreserveSourceTexture = true;
        Profile.ShardLifetimeSeconds = 8.0f;
        Profile.PaneThicknessCentimeters = 1.5f;
        // Approximately one 25 cm square of pane area per Chaos shard. The
        // actual fragments remain irregular triangles and are still bounded by
        // MaximumChaosShardsPerBreak.
        Profile.UnrealTargetShardAreaSquareCentimeters = 625.0f;
        // Soda-lime window glass is close to IOR 1.52. UE's dielectric
        // specular value 0.5 corresponds to the roughly four-percent normal
        // reflectance of an IOR-1.5 surface; a small roughness prevents a
        // perfectly synthetic mirror finish on RF's aged industrial panes.
        Profile.UnrealSurfaceRoughness = 0.08f;
        Profile.UnrealSurfaceSpecular = 0.5f;
        Profile.UnrealIndexOfRefraction = 1.52f;
    }
    return Profile;
}

URedFactionGlassPipelineSettings::URedFactionGlassPipelineSettings()
{
    DefaultGlassPipeline = ERedFactionGlassPipeline::Original;
}

FName URedFactionGlassPipelineSettings::GetCategoryName() const
{
    return TEXT("Game");
}

void URedFactionGlassPipelineSubsystem::Initialize(
    FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    if (const URedFactionGlassPipelineSettings* Settings =
            GetDefault<URedFactionGlassPipelineSettings>())
    {
        GlassPipeline = ResolveRedFactionGlassPipeline(
            Settings->DefaultGlassPipeline);
    }

    FString CommandLinePipeline;
    if (FParse::Value(
            FCommandLine::Get(),
            TEXT("RFGlassPipeline="),
            CommandLinePipeline))
    {
        CommandLinePipeline.TrimStartAndEndInline();
        if (CommandLinePipeline.Equals(TEXT("Original"), ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(TEXT("OriginalGlass"), ESearchCase::IgnoreCase))
        {
            GlassPipeline = ERedFactionGlassPipeline::Original;
        }
        else if (CommandLinePipeline.Equals(TEXT("Unreal"), ESearchCase::IgnoreCase) ||
            CommandLinePipeline.Equals(TEXT("UnrealGlass"), ESearchCase::IgnoreCase))
        {
            GlassPipeline = ERedFactionGlassPipeline::Unreal;
        }
        else
        {
            UE_LOG(
                LogRedFactionGlassPipeline,
                Warning,
                TEXT("Ignoring unknown -RFGlassPipeline value '%s'; expected Original or Unreal."),
                *CommandLinePipeline);
        }
    }

    UE_LOG(
        LogRedFactionGlassPipeline,
        Log,
        TEXT("Initialized Red Faction glass pipeline: %s."),
        *DescribeGlassPipeline(GlassPipeline));
}

void URedFactionGlassPipelineSubsystem::SetGlassPipeline(
    const ERedFactionGlassPipeline NewPipeline)
{
    const ERedFactionGlassPipeline ResolvedPipeline =
        ResolveRedFactionGlassPipeline(NewPipeline);
    if (GlassPipeline == ResolvedPipeline)
    {
        return;
    }

    GlassPipeline = ResolvedPipeline;
    UE_LOG(
        LogRedFactionGlassPipeline,
        Log,
        TEXT("Selected Red Faction glass pipeline: %s."),
        *DescribeGlassPipeline(GlassPipeline));
    GlassPipelineChanged.Broadcast(GlassPipeline);
}

ERedFactionGlassPipeline URedFactionGlassPipelineSubsystem::ResolveGlassPipeline(
    const UObject* WorldContextObject)
{
    const UWorld* World = WorldContextObject
        ? WorldContextObject->GetWorld()
        : nullptr;
    const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
    if (const URedFactionGlassPipelineSubsystem* Subsystem = GameInstance
            ? GameInstance->GetSubsystem<URedFactionGlassPipelineSubsystem>()
            : nullptr)
    {
        return Subsystem->GetGlassPipeline();
    }

    if (const URedFactionGlassPipelineSettings* Settings =
            GetDefault<URedFactionGlassPipelineSettings>())
    {
        return ResolveRedFactionGlassPipeline(Settings->DefaultGlassPipeline);
    }
    return ERedFactionGlassPipeline::Original;
}

FString URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(
    const ERedFactionGlassPipeline Pipeline)
{
    return ResolveRedFactionGlassPipeline(Pipeline) ==
            ERedFactionGlassPipeline::Unreal
        ? TEXT("Unreal Glass")
        : TEXT("Original Glass");
}

bool IsRedFactionGlassTextureName(const FString& TextureName)
{
    return ResolveRedFactionBitmapMaterialId(TextureName) ==
        ERedFactionMaterialId::Glass;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRedFactionGlassPipelineProfileTest,
    "UnrealRed.Glass.PipelineProfiles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionGlassPipelineProfileTest::RunTest(const FString& Parameters)
{
    const FRedFactionGlassPipelineProfile Original =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Original);
    const FRedFactionGlassPipelineProfile Unreal =
        FRedFactionGlassPipelineProfile::ForPipeline(
            ERedFactionGlassPipeline::Unreal);

    TestTrue(
        TEXT("Original Glass keeps decoded particle motion"),
        Original.bUseDecodedParticleMotion);
    TestFalse(
        TEXT("Original Glass does not delegate shards to Chaos"),
        Original.bUseChaosRigidBodies);
    TestEqual(TEXT("RF clutter emits exactly sixteen glass particles"), Original.ShardsPerOriginalBurst, 16);
    TestEqual(TEXT("RF owns a 384-entry glass registry"), Original.MaximumActiveShards, 384);
    TestEqual(TEXT("RF owns 64 glass room/solid buckets"), Original.MaximumShardBuckets, 64);
    TestEqual(TEXT("RF caps pane grids at sixteen vertices per axis"), Original.MaximumOriginalGridVerticesPerAxis, 16);
    TestEqual(TEXT("RF pane shards begin with at least three impacts"), Original.MinimumOriginalCollisionCount, 3);
    TestEqual(TEXT("RF pane shards begin with at most five impacts"), Original.MaximumOriginalCollisionCount, 5);
    TestEqual(TEXT("RF radial reactivation resets at most four impacts"), Original.MaximumOriginalRadialCollisionCount, 4);
    TestEqual(TEXT("RF creates four pane divisions per meter"), Original.OriginalGridDivisionsPerMeter, 4.0f);
    TestEqual(TEXT("RF jitters interior pane vertices by 0.45 cells"), Original.OriginalGridJitterFraction, 0.45f);
    TestEqual(TEXT("RF immediately launches directional shards within 50 cm"), Original.OriginalDirectionalActivationRadiusCentimeters, 50.0f);
    TestEqual(TEXT("RF directional pane launch starts at 100 cm/s"), Original.OriginalDirectionalMinimumLaunchSpeedCentimeters, 100.0f);
    TestEqual(TEXT("RF directional pane launch ends at 800 cm/s"), Original.OriginalDirectionalMaximumLaunchSpeedCentimeters, 800.0f);
    TestEqual(TEXT("RF radial pane launch is 400 cm/s"), Original.OriginalPaneRadialLaunchSpeedCentimeters, 400.0f);
    TestEqual(TEXT("RF radial reactivation launch is 1000 cm/s"), Original.OriginalRadialReactivationSpeedCentimeters, 1000.0f);
    TestEqual(TEXT("RF directional delay advances two ms per cm"), Original.OriginalDirectionalDelaySecondsPerCentimeter, 0.002f);
    TestEqual(TEXT("RF launch cone has a 0.97 minimum dot"), Original.OriginalLaunchConeMinimumDot, 0.97f);
    TestEqual(TEXT("RF bounce cone has a 0.98 minimum dot"), Original.OriginalBounceConeMinimumDot, 0.98f);
    TestEqual(TEXT("RF bounce response starts at 0.1"), Original.OriginalBounceResponseMinimum, 0.1f);
    TestEqual(TEXT("RF bounce response ends at 0.4"), Original.OriginalBounceResponseMaximum, 0.4f);
    TestEqual(TEXT("RF submerged glass travels at one fifth speed"), Original.OriginalLiquidMotionScale, 0.2f);
    TestEqual(TEXT("RF Glass Drop accumulation starts above 200 cm/s"), Original.OriginalDropMinimumImpactSpeedCentimeters, 200.0f);
    TestEqual(TEXT("RF Glass Drop impact speed caps at 1000 cm/s"), Original.OriginalDropMaximumImpactSpeedCentimeters, 1000.0f);
    TestEqual(TEXT("RF Glass Drop requires more than five contacts"), Original.OriginalDropMinimumImpactCount, 6);
    TestEqual(TEXT("RF Glass Drop reaches full density at 192 contacts"), Original.OriginalDropFullDensityImpactCount, 192);
    TestEqual(TEXT("RF Glass Drop starts at half volume"), Original.OriginalDropBaseVolume, 0.5f);
    TestEqual(TEXT("RF Glass Drop adds half normalized impact speed"), Original.OriginalDropImpactVolumeScale, 0.5f);
    TestEqual(TEXT("RF Glass Drop cooldown is at most 200 ms"), Original.OriginalDropMaximumCooldownSeconds, 0.2f);
    TestTrue(TEXT("Unreal Glass uses Chaos"), Unreal.bUseChaosRigidBodies);
    TestTrue(TEXT("Unreal Glass preserves the source pane texture"), Unreal.bPreserveSourceTexture);
    TestEqual(TEXT("Unreal Glass targets one shard per 25 cm square of pane area"), Unreal.UnrealTargetShardAreaSquareCentimeters, 625.0f);
    TestEqual(TEXT("Unreal Glass uses a lightly weathered optical roughness"), Unreal.UnrealSurfaceRoughness, 0.08f);
    TestEqual(TEXT("Unreal Glass uses UE's standard dielectric specular response"), Unreal.UnrealSurfaceSpecular, 0.5f);
    TestEqual(TEXT("Unreal Glass uses soda-lime window glass IOR"), Unreal.UnrealIndexOfRefraction, 1.52f);
    TestEqual(TEXT("Glass restitution comes from RF material id 9"), Unreal.Elasticity, 0.5f);
    TestEqual(TEXT("Glass friction comes from RF material id 9"), Unreal.Friction, 0.2f);
    TestEqual(TEXT("Glass density comes from RF material id 9"), Unreal.DensityKilogramsPerCubicMeter, 750.0f);
    TestTrue(TEXT("gls_ bitmap prefixes classify as Glass"), IsRedFactionGlassTextureName(TEXT("gls_window.tga")));
    TestFalse(TEXT("rock bitmap prefixes do not classify as Glass"), IsRedFactionGlassTextureName(TEXT("rck_wall.tga")));
    TestEqual(
        TEXT("Invalid serialized glass modes fail closed to Original Glass"),
        ResolveRedFactionGlassPipeline(static_cast<ERedFactionGlassPipeline>(255)),
        ERedFactionGlassPipeline::Original);
    TestEqual(
        TEXT("Original mode has the exact Dev Menu label"),
        URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(
            ERedFactionGlassPipeline::Original),
        FString(TEXT("Original Glass")));
    return TestEqual(
        TEXT("Unreal mode has the exact Dev Menu label"),
        URedFactionGlassPipelineSubsystem::DescribeGlassPipeline(
            ERedFactionGlassPipeline::Unreal),
        FString(TEXT("Unreal Glass")));
}
#endif
