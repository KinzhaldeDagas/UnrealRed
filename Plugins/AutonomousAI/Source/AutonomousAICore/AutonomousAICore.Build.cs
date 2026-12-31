using UnrealBuildTool;

public class AutonomousAICore : ModuleRules
{
    public AutonomousAICore(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags" });
        PrivateDependencyModuleNames.AddRange(new[] { "Json", "TraceLog" });
    }
}
