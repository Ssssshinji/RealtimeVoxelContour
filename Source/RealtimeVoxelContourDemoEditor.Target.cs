using UnrealBuildTool;
using System.Collections.Generic;

public class RealtimeVoxelContourDemoEditorTarget : TargetRules
{
	public RealtimeVoxelContourDemoEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		ExtraModuleNames.Add("RealtimeVoxelContourDemo");
	}
}
