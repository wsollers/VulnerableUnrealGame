#include "BattleshipModule.h"

DEFINE_LOG_CATEGORY(LogBattleship);

void FBattleshipModule::StartupModule()
{
	UE_LOG(LogBattleship, Log, TEXT("Battleship runtime module initialized."));
}

void FBattleshipModule::ShutdownModule()
{
	UE_LOG(LogBattleship, Log, TEXT("Battleship runtime module shut down."));
}

IMPLEMENT_PRIMARY_GAME_MODULE(FBattleshipModule, Battleship, "Battleship");
