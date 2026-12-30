using UnrealBuildTool;

// The provider interface is header-only, so the sample takes EngineWire's include path and links nothing of it.
public class EngineWireMeshy : ModuleRules
{
    public EngineWireMeshy(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Json", "HTTP" });
        PrivateIncludePathModuleNames.Add("EngineWire");
    }
}
