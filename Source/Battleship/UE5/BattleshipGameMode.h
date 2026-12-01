#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Core/BattleshipGameLogic.h"
#include "Core/BattleshipTypes.h"
#include "BattleshipUE5Types.h"
#include "BattleshipGameMode.generated.h"

class ABattleshipBoardActor;
class ABattleshipGameState;
class ACameraActor;
class UBattleshipP2PSubsystem;

UCLASS()
class BATTLESHIP_API ABattleshipGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ABattleshipGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void PreLogin(
		const FString& Options,
		const FString& Address,
		const FUniqueNetIdRepl& InUniqueId,
		FString& ErrorMessage) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void RebuildBoardsForCurrentMode();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void RefreshAllBoards();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void SelectOpponentBoard(int32 InOpponentSlot);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void ConfigureMatchRuleVariant(EBattleshipRuleVariant NewVariant);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void UpdateCommanderReadyStatus(int32 CommanderSlot, bool bIsReady);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	bool ApplySubmittedFleetForSlot(int32 TargetCommanderSlot, const TArray<FBattleshipVesselPlacement>& Vessels);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	bool ProcessAuthoritativeSalvo(
		int32 ShooterSlot,
		int32 TargetSlot,
		int32 GridX,
		int32 GridY,
		FBattleshipSalvoResult& OutResult);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	bool AddBotCommander();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	bool KickCommanderInSlot(int32 TargetSlot);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Match")
	void BroadcastCommanderChat(int32 SenderSlot, const FString& SenderCallsign, const FString& ChatMessage);

	UFUNCTION(BlueprintPure, Category = "Battleship|AI")
	float ComputeBotJitterDelay() const;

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
	int32 ResolveLocalViewerSlot() const;
	const Battleship::BattleshipGameLogic* ResolveActiveGameLogic() const;
	UBattleshipP2PSubsystem* GetP2PSubsystem() const;
	ABattleshipGameState* GetBattleshipGameState() const;

	void SyncGameStateFromAuthoritativeLogic();
	TArray<FBattleshipVesselPlacement> CollectAllAuthoritativePlacements() const;
	void DispatchFogFilteredFleetsToClients();
	void ScheduleBotTurnIfNeeded();
	void ExecuteScheduledBotTurn();

	Battleship::BattleshipGameLogic AuthoritativeLogic;
	FString ReservedSlotTokens[8];
	FString HostAdminToken;
	int32 MaxSessionCommanders = 8;
	int32 ConnectedCommanderCount = 0;
	uint32 NextSyntheticPeerId = 1000;
	FTimerHandle BotTurnTimerHandle;

	int32 ViewedOpponentSlot = 1;
	Battleship::EGameRuleMode SpawnedRuleMode = Battleship::EGameRuleMode::IndividualClassic;
	int32 SpawnedArenaDimension = Battleship::STANDARD_GRID_SIZE;
};
