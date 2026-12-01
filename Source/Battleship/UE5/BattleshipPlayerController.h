#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Core/BattleshipTypes.h"
#include "BattleshipPlayerController.generated.h"

class ABattleshipBoardActor;
class ABattleshipGameMode;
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

private:
	void OnFireSalvoPressed();
	void OnRotateShipPressed();
	void OnNextTargetBoardPressed();
	void OnPrevTargetBoardPressed();
	void OnAutoPlaceFleetPressed();
	void OnReadyTogglePressed();

	void CycleTargetOpponent(int32 InDirection);
	void AdvanceToNextUnplacedShip();
	bool TraceBoardUnderCursor(ABattleshipBoardActor*& OutBoard, Battleship::GridCoord& OutCoord) const;
	UBattleshipP2PSubsystem* GetP2PSubsystem() const;
	ABattleshipGameMode* GetBattleshipGameMode() const;

	int32 SelectedTargetSlot = 1;
	int32 CurrentPlacementShipIndex = 0;
	Battleship::EOrientation CurrentShipOrientation = Battleship::EOrientation::Horizontal;

	UPROPERTY()
	TWeakObjectPtr<ABattleshipBoardActor> LastHoveredBoard;
};
