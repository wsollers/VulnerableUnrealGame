#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogBattleship, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogBattleshipAudio, Log, All);
DECLARE_LOG_CATEGORY_EXTERN(LogBattleshipHUD, Log, All);

class BATTLESHIP_API FBattleshipModule : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual bool SupportsDynamicReloading() override { return true; }

	static FBattleshipModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FBattleshipModule>(TEXT("Battleship"));
	}

	static bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded(TEXT("Battleship"));
	}

	const FString& GetAudioContentDirectory() const { return AudioContentDirectory; }
	const FString& GetMeshContentDirectory() const { return MeshContentDirectory; }

private:
	FString AudioContentDirectory;
	FString MeshContentDirectory;
};
