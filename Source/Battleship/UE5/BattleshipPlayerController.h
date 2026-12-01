#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Core/BattleshipTypes.h"
#include "BattleshipUE5Types.h"
#include "BattleshipPlayerController.generated.h"

class ABattleshipBoardActor;
class ABattleshipGameMode;
class ABattleshipGameState;
class UBattleshipOnlineSessionSubsystem;
class UBattleshipP2PSubsystem;

UCLASS()
class BATTLESHIP_API ABattleshipPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ABattleshipPlayerController();

	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Input")
	void SetSelectedTargetSlot(int32 InTargetSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|Input")
	int32 GetSelectedTargetSlot() const { return SelectedTargetSlot; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Input")
	int32 GetCurrentPlacementShipIndex() const { return CurrentPlacementShipIndex; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Input")
	bool IsPlacementVertical() const { return CurrentShipOrientation == Battleship::EOrientation::Vertical; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Input")
	int32 GetEffectiveCommanderSlot() const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Input")
	void SubmitStagedFleetToServer();

	UFUNCTION(Server, Reliable, BlueprintCallable, Category = "Battleship|RPC")
	void ServerSubmitFleetForSlot(int32 TargetCommanderSlot, const TArray<FBattleshipVesselPlacement>& Vessels);

	UFUNCTION(Server, Reliable, BlueprintCallable, Category = "Battleship|RPC")
	void ServerForceCellState(int32 BoardSlot, int32 CellIndex, uint8 NewMark);

	UFUNCTION(Server, Reliable, BlueprintCallable, Category = "Battleship|RPC")
	void ServerExecuteMatchDirective(const FString& Directive, int32 TargetSlot);

	UFUNCTION(Server, Reliable, WithValidation, BlueprintCallable, Category = "Battleship|RPC")
	void ServerRequestFireSalvo(int32 TargetSlot, int32 GridX, int32 GridY);

	UFUNCTION(Server, Reliable, WithValidation, BlueprintCallable, Category = "Battleship|RPC")
	void ServerSelectRuleVariant(EBattleshipRuleVariant NewVariant);

	UFUNCTION(Server, Reliable, WithValidation, BlueprintCallable, Category = "Battleship|RPC")
	void ServerSetCommanderReady(bool bNewReady);

	UFUNCTION(Server, Reliable, WithValidation, BlueprintCallable, Category = "Battleship|RPC")
	void ServerSendChatMessage(const FString& ChatMessage);

	UFUNCTION(Client, Reliable)
	void ClientSyncAssignedCommanderSlot(int32 AssignedSlot, const FString& JoinTicket);

	UFUNCTION(Client, Reliable)
	void ClientReceiveFogFilteredFleet(const TArray<FBattleshipVesselPlacement>& VisibleVessels);

	UFUNCTION(Client, Reliable)
	void ClientNotifySalvoAck(const FBattleshipSalvoResult& SalvoResult);

	UFUNCTION(Client, Reliable)
	void ClientReceivePeerRedirect(const FString& RedirectEndpoint);

	UFUNCTION(BlueprintPure, Category = "Battleship|Replication")
	const TArray<FBattleshipVesselPlacement>& GetClientVisibleVessels() const { return ClientVisibleVessels; }

private:
	void OnFireSalvoPressed();
	void OnRotateShipPressed();
	void OnNextTargetBoardPressed();
	void OnPrevTargetBoardPressed();
	void OnAutoPlaceFleetPressed();
	void OnReadyTogglePressed();

	void CycleTargetOpponent(int32 InDirection);
	void AdvanceToNextUnplacedShip();
	bool UsesReplicatedMatchFlow() const;
	bool TraceBoardUnderCursor(ABattleshipBoardActor*& OutBoard, Battleship::GridCoord& OutCoord) const;
	UBattleshipP2PSubsystem* GetP2PSubsystem() const;
	UBattleshipOnlineSessionSubsystem* GetOnlineSessionSubsystem() const;
	ABattleshipGameMode* GetBattleshipGameMode() const;
	ABattleshipGameState* GetBattleshipGameState() const;

	int32 SelectedTargetSlot = 1;
	int32 ReplicatedAssignedSlot = -1;
	int32 CurrentPlacementShipIndex = 0;
	Battleship::EOrientation CurrentShipOrientation = Battleship::EOrientation::Horizontal;
	FString CachedSessionTicket;

	UPROPERTY()
	TArray<FBattleshipVesselPlacement> StagedLocalVessels;

	UPROPERTY()
	TArray<FBattleshipVesselPlacement> ClientVisibleVessels;

	UPROPERTY()
	FBattleshipSalvoResult LastAcknowledgedSalvo;

	UPROPERTY()
	TWeakObjectPtr<ABattleshipBoardActor> LastHoveredBoard;
};
