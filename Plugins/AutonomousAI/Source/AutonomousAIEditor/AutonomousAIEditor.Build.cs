using UnrealBuildTool;

public class AutonomousAIEditor : ModuleRules
{
    public AutonomousAIEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "Slate", "SlateCore", "InputCore", "UnrealEd", "AssetTools",
            "WorkspaceMenuStructure", "GameplayTags", "AutonomousAICore", "AutonomousAI"
        });
    }
}
