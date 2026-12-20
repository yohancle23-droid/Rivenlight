using UnrealBuildTool;

public class RivenlightProject : ModuleRules
{
	public RivenlightProject(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// 파일 하나를 새로 만들면 묶음 구성이 바뀌어 여러 파일의 같은 이름 함수(IsScreenDebugOn, Tune 등)가 한 묶음에서 부딪친다.
		// 파일마다 따로 컴파일하면 이 문제가 없다(처음 한 번만 조금 오래 걸림).
		bUseUnity = false;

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
