#include "BattleshipModule.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY(LogBattleship);
DEFINE_LOG_CATEGORY(LogBattleshipAudio);
DEFINE_LOG_CATEGORY(LogBattleshipHUD);

void FBattleshipModule::StartupModule()
{
	AudioContentDirectory = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Audio"));
	MeshContentDirectory = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Meshes"));

	UE_LOG(
		LogBattleship,
		Log,
		TEXT("Battleship runtime module initialized (AudioDir=%s, MeshDir=%s)."),
		*AudioContentDirectory,
		*MeshContentDirectory);
}

void FBattleshipModule::ShutdownModule()
{
	UE_LOG(LogBattleship, Log, TEXT("Battleship runtime module shut down."));
}

IMPLEMENT_PRIMARY_GAME_MODULE(FBattleshipModule, Battleship, "Battleship");
