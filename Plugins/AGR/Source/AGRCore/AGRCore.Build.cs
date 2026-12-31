using UnrealBuildTool;
public class AGRCore : ModuleRules
{
	public AGRCore(ReadOnlyTargetRules Target) : base(Target)
	{
		// Plain C++ that Tools/agr_cli.cpp also builds without Unreal.
		PCHUsage = PCHUsageMode.NoPCHs;
		bUseUnity = false;
		PrivateDependencyModuleNames.Add("Core");
	}
}
