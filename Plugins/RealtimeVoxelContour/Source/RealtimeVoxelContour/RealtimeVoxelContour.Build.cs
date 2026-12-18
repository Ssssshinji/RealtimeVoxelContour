using UnrealBuildTool;

public class RealtimeVoxelContour : ModuleRules
{
    public RealtimeVoxelContour(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "ProceduralMeshComponent", "InputCore" });
    }
}
