using UnrealBuildTool;

public class RealtimeVoxelContourDemo : ModuleRules
{
	public RealtimeVoxelContourDemo(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"RealtimeVoxelContour",
		});
	}
}
