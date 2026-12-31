using UnrealBuildTool;
public class AGREditor : ModuleRules
{
	public AGREditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "AGR", "AGRCore" });
		PrivateDependencyModuleNames.AddRange(new[] { "GeometryCore", "GeometryFramework", "GeometryScriptingCore", "DynamicMesh",
			"MeshConversion", "MeshDescription", "StaticMeshDescription", "PhysicsCore", "ImageCore", "Json", "JsonUtilities", "Projects",
			"RenderCore", "RHI", "UnrealEd", "MaterialEditor", "AssetRegistry", "ToolMenus", "ContentBrowser", "Slate", "SlateCore" });
	}
}
