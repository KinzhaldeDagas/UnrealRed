using UnrealBuildTool;

public class UnrealRed : ModuleRules
{
    public UnrealRed(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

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
                "AudioExtensions",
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
                    "UnrealEd"
                });
        }
        if (Target.Platform == UnrealTargetPlatform.Mac)
        {
            PrivateDependencyModuleNames.Add("UnrealRedDK2");
            PrivateDependencyModuleNames.Add("ApplicationCore");
            PublicFrameworks.Add("AppKit");
        }
    }
}
