using UnrealBuildTool;
using System.Collections.Generic;

public class UnrealRedTarget : TargetRules
{
    public UnrealRedTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V6;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("UnrealRed");
    }
}
