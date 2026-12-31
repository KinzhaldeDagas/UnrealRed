using UnrealBuildTool;

public class AutonomousAI : ModuleRules
{
    public AutonomousAI(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "GameplayTags", "GameplayTasks", "DeveloperSettings",
            "AIModule", "NavigationSystem", "MassEntity", "SmartObjectsModule",
            "StateTreeModule", "GameplayStateTreeModule", "NNE", "AutonomousAICore"
        });
        PrivateDependencyModuleNames.AddRange(new[] { "GeometryCollectionEngine", "HTTP", "Json" });
        SetupGameplayDebuggerSupport(Target);
    }
}
