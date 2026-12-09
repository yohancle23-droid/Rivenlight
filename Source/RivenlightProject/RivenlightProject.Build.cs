using UnrealBuildTool;

public class RivenlightProject : ModuleRules
{
	public RivenlightProject(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"Niagara",
			"EnhancedInput",
			"AIModule",
			"GameplayTasks",
			"UMG",
			"Slate",
			"SlateCore"
		});
	}
}
