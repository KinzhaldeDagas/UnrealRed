using UnrealBuildTool;

public class AutonomousAITests : ModuleRules
{
    public AutonomousAITests(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "GameplayTags", "AIModule", "NavigationSystem", "MassEntity", "GameplayTasks",
            "StateTreeModule", "StateTreeEditorModule", "GameplayStateTreeModule", "PropertyBindingUtils", "SmartObjectsModule",
            "UnrealEd", "AutonomousAICore", "AutonomousAI"
        });
    }
}
