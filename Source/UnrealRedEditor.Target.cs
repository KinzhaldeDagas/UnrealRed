using UnrealBuildTool;
using System.Collections.Generic;

public class UnrealRedEditorTarget : TargetRules
{
    public UnrealRedEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V6;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("UnrealRed");
    }
}
