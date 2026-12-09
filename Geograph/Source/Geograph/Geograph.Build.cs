using UnrealBuildTool;

public class Geograph : ModuleRules
{
    public Geograph(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "FactoryGame", "SML", "UMG",
            "Slate", "SlateCore", "InputCore", "ProceduralMeshComponent"
        });
    }
}
