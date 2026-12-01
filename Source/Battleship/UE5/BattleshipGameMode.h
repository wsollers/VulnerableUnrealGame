#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Core/BattleshipTypes.h"
#include "BattleshipGameMode.generated.h"

class ABattleshipBoardActor;
class ACameraActor;
class UBattleshipP2PSubsystem;

UCLASS()
class BATTLESHIP_API ABattleshipGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ABattleshipGameMode();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void RebuildBoardsForCurrentMode();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void RefreshAllBoards();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void SelectOpponentBoard(int32 InOpponentSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|Match")
	ABattleshipBoardActor* GetOwnFleetBoard() const { return OwnFleetBoard; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Match")
	ABattleshipBoardActor* GetTargetOpponentBoard() const { return TargetOpponentBoard; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Match")
	ABattleshipBoardActor* GetSharedArenaBoard() const { return SharedArenaBoard; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Match")
	int32 GetViewedOpponentSlot() const { return ViewedOpponentSlot; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Match")
	float DualBoardSeparationY = 1520.0f;

protected:
	UFUNCTION()
	void HandleShotResolved(
		int32 ShooterSlot,
		int32 TargetSlot,
		int32 GridX,
		int32 GridY,
		int32 OutcomeIndex,
		int32 SunkShipTypeIndex);

	UFUNCTION()
	void HandleSoundCueTriggered(int32 SoundCueIndex);

	UFUNCTION()
	void HandleMatchPhaseChanged(int32 OldPhaseIndex, int32 NewPhaseIndex);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Boards")
	TObjectPtr<ABattleshipBoardActor> OwnFleetBoard;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Boards")
	TObjectPtr<ABattleshipBoardActor> TargetOpponentBoard;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Boards")
	TObjectPtr<ABattleshipBoardActor> SharedArenaBoard;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battleship|Camera")
	TObjectPtr<ACameraActor> TacticalCamera;

private:
	void DestroySpawnedBoards();
	void PositionTacticalCamera(bool bSharedArena, int32 InArenaGridSize);
	int32 FindInitialOpponentSlot(int32 InLocalSlot) const;
	UBattleshipP2PSubsystem* GetP2PSubsystem() const;

	int32 ViewedOpponentSlot = 1;
	Battleship::EGameRuleMode SpawnedRuleMode = Battleship::EGameRuleMode::IndividualClassic;
	int32 SpawnedArenaDimension = Battleship::STANDARD_GRID_SIZE;
};
