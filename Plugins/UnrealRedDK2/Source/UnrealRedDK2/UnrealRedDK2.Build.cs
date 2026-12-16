using UnrealBuildTool;
public class UnrealRedDK2 : ModuleRules
{
    public UnrealRedDK2(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core" });
        PrivateDependencyModuleNames.AddRange(new[] { "CoreUObject", "Engine", "HeadMountedDisplay", "XRBase", "RHI", "RenderCore" });
    }
}
