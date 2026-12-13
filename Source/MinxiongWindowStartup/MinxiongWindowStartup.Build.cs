using UnrealBuildTool;

public class MinxiongWindowStartup : ModuleRules
{
    public MinxiongWindowStartup(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "ApplicationCore", "Engine", "Slate", "SlateCore" });
    }
}
