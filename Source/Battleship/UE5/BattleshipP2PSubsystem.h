#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "Core/BattleshipTypes.h"
#include "Network/P2PPeerNode.h"
#include "BattleshipP2PSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_SixParams(
	FOnShotResolved,
	int32, ShooterSlot,
	int32, TargetSlot,
	int32, GridX,
	int32, GridY,
	int32, OutcomeIndex,
	int32, SunkShipTypeIndex);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnSoundCueTriggered,
	int32, SoundCueIndex);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnMatchPhaseChanged,
	int32, OldPhaseIndex,
	int32, NewPhaseIndex);

UCLASS()
class BATTLESHIP_API UBattleshipP2PSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override;
	virtual ETickableTickType GetTickableTickType() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool HostMatch(int32 RuleModeIndex = 0, int32 Port = 27777, const FString& PlayerName = TEXT("Commander"));

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool JoinMatch(const FString& HostIp, int32 Port = 27777, const FString& PlayerName = TEXT("Commander"));

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void ScanForSessions();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	TArray<FString> GetDiscoveredSessions() const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool JoinDiscoveredSession(int32 SessionIndex, const FString& PlayerName = TEXT("Commander"));

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool AddBot();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool PlaceLocalShip(int32 ShipTypeIndex, int32 GridX, int32 GridY, bool bVertical);

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void ClearLocalFleet();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool AutoPlaceLocalFleet();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool ConfirmFleetPlacement();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool FireAtCell(int32 TargetSlot, int32 GridX, int32 GridY);

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void SendChatMessage(const FString& Message);

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void SetLocalPlayerReady(bool bReady);

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void ToggleLocalReady();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool RequestStartMatch();

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetLocalSlot() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetActiveTurnSlot() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetShotsRemainingInTurn() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetWinnerSlot() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetMatchPhaseIndex() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetRuleModeIndex() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	bool IsLocalPlayersTurn() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	bool IsNodeRunning() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	FString GetLastStatusMessage() const { return LastStatusMessage; }

	Battleship::P2PPeerNode* GetPeerNode() const { return PeerNode.Get(); }
	Battleship::BattleshipGameLogic* GetGameLogic() const;
	const Battleship::ShotRecord& GetLastResolvedShot() const { return LastResolvedShot; }

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnShotResolved OnShotResolved;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnSoundCueTriggered OnSoundCueTriggered;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnMatchPhaseChanged OnMatchPhaseChanged;

private:
	void BindPeerCallbacks();
	void CheckAndBroadcastPhaseChange();

	TUniquePtr<Battleship::P2PPeerNode> PeerNode;
	Battleship::EMatchPhase LastObservedPhase = Battleship::EMatchPhase::Lobby;
	Battleship::ShotRecord LastResolvedShot{};
	FString LastStatusMessage;
};
