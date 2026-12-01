using UnrealBuildTool;
using System.Collections.Generic;

public class BattleshipEditorTarget : TargetRules
{
	public BattleshipEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Battleship");
	}
}
