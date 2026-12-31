using UnrealBuildTool;
public class LegacyPBREditor : ModuleRules
{
    public LegacyPBREditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "LegacyPBR", "Projects", "RenderCore", "RHI", "UnrealEd", "MaterialEditor", "Slate", "SlateCore", "ToolMenus", "Json", "AssetRegistry", "ImageCore", "DesktopPlatform", "InputCore" });
    }
}
