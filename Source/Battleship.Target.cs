using UnrealBuildTool;
using System.Collections.Generic;

public class BattleshipTarget : TargetRules
{
	public BattleshipTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Battleship");
	}
}
