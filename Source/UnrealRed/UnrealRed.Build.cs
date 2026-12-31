using UnrealBuildTool;

public class UnrealRed : ModuleRules
{
    public UnrealRed(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        // Source files reuse anonymous-namespace helper names and do not compile as
        // unity blobs. UBT only hid this while the project was not a git repository.
        bUseUnity = false;

        PublicDependencyModuleNames.AddRange(
            new[]
            {
                "Core",
                "CoreUObject",
                "DeveloperSettings",
                "Engine",
                "GeometryCore",
                "InputCore",
                "MediaAssets",
                "AIModule",
                "NavigationSystem",
                "PhysicsCore",
                "ProceduralMeshComponent"
            });

        PrivateDependencyModuleNames.AddRange(
            new[]
            {
                "AnimationCore",
                "AudioExtensions",
                "AudioMixer",
                "LegacyPBR",
                "Json",
                "AutonomousAI",
                "AutonomousAICore",
                "GameplayTags",
                "CoreOnline",
                "RHI",
                "RenderCore",
                "Slate",
                "SlateCore"
            });

        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(
                new[]
                {
                    "AssetRegistry",
                    "DesktopPlatform",
                    "ImageCore",
                    "TextureCompressor",
                    "UMG",
                    "UnrealEd"
                });
        }
        if (Target.Platform == UnrealTargetPlatform.Mac)
        {
            PrivateDependencyModuleNames.Add("UnrealRedDK2");
            PrivateDependencyModuleNames.Add("ApplicationCore");
            PublicFrameworks.AddRange(new[] { "AppKit", "CoreHaptics", "GameController" });
        }
    }
}
