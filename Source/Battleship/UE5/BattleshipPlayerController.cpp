#include "BattleshipPlayerController.h"
#include "BattleshipBoardActor.h"
#include "BattleshipGameMode.h"
#include "BattleshipP2PSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"

ABattleshipPlayerController::ABattleshipPlayerController()
{
	PrimaryActorTick.bCanEverTick = true;
	bShowMouseCursor = true;
	bEnableClickEvents = true;
	bEnableMouseOverEvents = true;
	DefaultMouseCursor = EMouseCursor::Crosshairs;
}

void ABattleshipPlayerController::BeginPlay()
{
	Super::BeginPlay();

	bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(InputMode);

	if (const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem())
	{
		const int32 LocalSlot = Subsystem->GetLocalSlot();
		SelectedTargetSlot = (LocalSlot == 0) ? 1 : 0;
	}
}

void ABattleshipPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	if (!InputComponent)
	{
		return;
	}

	InputComponent->BindAction(TEXT("FireSalvo"), IE_Pressed, this, &ABattleshipPlayerController::OnFireSalvoPressed);
	InputComponent->BindAction(TEXT("RotateShip"), IE_Pressed, this, &ABattleshipPlayerController::OnRotateShipPressed);
	InputComponent->BindAction(TEXT("NextTargetBoard"), IE_Pressed, this, &ABattleshipPlayerController::OnNextTargetBoardPressed);
	InputComponent->BindAction(TEXT("PrevTargetBoard"), IE_Pressed, this, &ABattleshipPlayerController::OnPrevTargetBoardPressed);
	InputComponent->BindAction(TEXT("AutoPlaceFleet"), IE_Pressed, this, &ABattleshipPlayerController::OnAutoPlaceFleetPressed);
	InputComponent->BindAction(TEXT("ReadyToggle"), IE_Pressed, this, &ABattleshipPlayerController::OnReadyTogglePressed);
}

UBattleshipP2PSubsystem* ABattleshipPlayerController::GetP2PSubsystem() const
{
	const UGameInstance* GI = GetGameInstance();
	return GI ? GI->GetSubsystem<UBattleshipP2PSubsystem>() : nullptr;
}

ABattleshipGameMode* ABattleshipPlayerController::GetBattleshipGameMode() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetAuthGameMode<ABattleshipGameMode>() : nullptr;
}

bool ABattleshipPlayerController::TraceBoardUnderCursor(
	ABattleshipBoardActor*& OutBoard,
	Battleship::GridCoord& OutCoord) const
{
	OutBoard = nullptr;

	FHitResult CursorHit;
	if (GetHitResultUnderCursor(ECC_Visibility, false, CursorHit))
	{
		ABattleshipBoardActor* HitBoard = Cast<ABattleshipBoardActor>(CursorHit.GetActor());
		if (!HitBoard && CursorHit.GetActor())
		{
			HitBoard = Cast<ABattleshipBoardActor>(CursorHit.GetActor()->GetOwner());
		}

		if (HitBoard && HitBoard->WorldToGridCoord(CursorHit.ImpactPoint, OutCoord))
		{
			OutBoard = HitBoard;
			return true;
		}
	}

	FVector WorldOrigin = FVector::ZeroVector;
	FVector WorldDirection = FVector::ZeroVector;
	if (!DeprojectMousePositionToWorld(WorldOrigin, WorldDirection))
	{
		return false;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	float ClosestDistSq = TNumericLimits<float>::Max();
	for (TActorIterator<ABattleshipBoardActor> It(World); It; ++It)
	{
		ABattleshipBoardActor* Candidate = *It;
		if (!Candidate)
		{
			continue;
		}

		const FVector PlaneNormal = Candidate->GetActorUpVector();
		const FPlane BoardPlane(Candidate->GetActorLocation(), PlaneNormal);
		const float Denom = FVector::DotProduct(WorldDirection, PlaneNormal);
		if (FMath::Abs(Denom) <= KINDA_SMALL_NUMBER)
		{
			continue;
		}

		const FVector Intersection = FMath::LinePlaneIntersection(
			WorldOrigin,
			WorldOrigin + WorldDirection * 25000.0f,
			BoardPlane);

		Battleship::GridCoord CandidateCoord;
		if (Candidate->WorldToGridCoord(Intersection, CandidateCoord))
		{
			const float DistSq = FVector::DistSquared(WorldOrigin, Intersection);
			if (DistSq < ClosestDistSq)
			{
				ClosestDistSq = DistSq;
				OutBoard = Candidate;
				OutCoord = CandidateCoord;
			}
		}
	}

	return OutBoard != nullptr;
}

void ABattleshipPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;

	ABattleshipBoardActor* HoveredBoard = nullptr;
	Battleship::GridCoord HoveredCoord{ 0, 0 };
	const bool bHasHover = TraceBoardUnderCursor(HoveredBoard, HoveredCoord);

	if (LastHoveredBoard.IsValid() && LastHoveredBoard.Get() != HoveredBoard)
	{
		LastHoveredBoard->SetHoveredCell(Battleship::GridCoord{ -1, -1 }, false);
		LastHoveredBoard->UpdatePlacementPreview(
			Battleship::EShipType::Destroyer,
			Battleship::GridCoord{ 0, 0 },
			CurrentShipOrientation,
			false,
			false);
	}

	LastHoveredBoard = HoveredBoard;

	if (!GameLogic || !HoveredBoard || !bHasHover)
	{
		return;
	}

	const Battleship::EMatchPhase Phase = GameLogic->GetPhase();
	const uint8 LocalSlot = static_cast<uint8>(Subsystem->GetLocalSlot());

	if (Phase == Battleship::EMatchPhase::Placement)
	{
		AdvanceToNextUnplacedShip();

		const bool bCanPlaceOnThisBoard = HoveredBoard->IsSharedArenaBoard() || HoveredBoard->IsOwnFleetBoard();
		if (bCanPlaceOnThisBoard && CurrentPlacementShipIndex < Battleship::FLEET_SHIP_COUNT)
		{
			const Battleship::EShipType ShipType = static_cast<Battleship::EShipType>(CurrentPlacementShipIndex);
			bool bValidPlacement = false;

			if (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
			{
				const Battleship::SectorBounds Sector = GameLogic->GetPlacementBoundsForSlot(LocalSlot);
				bValidPlacement = GameLogic->GetSharedBoard().CanPlaceShip(
					LocalSlot, ShipType, HoveredCoord, CurrentShipOrientation, &Sector);
			}
			else
			{
				bValidPlacement = GameLogic->GetIndividualBoard(LocalSlot).CanPlaceShip(
					LocalSlot, ShipType, HoveredCoord, CurrentShipOrientation, nullptr);
			}

			HoveredBoard->UpdatePlacementPreview(ShipType, HoveredCoord, CurrentShipOrientation, bValidPlacement, true);
			HoveredBoard->SetHoveredCell(HoveredCoord, true);
		}
		else
		{
			HoveredBoard->UpdatePlacementPreview(
				Battleship::EShipType::Destroyer,
				HoveredCoord,
				CurrentShipOrientation,
				false,
				false);
			HoveredBoard->SetHoveredCell(HoveredCoord, false);
		}
	}
	else if (Phase == Battleship::EMatchPhase::Battle)
	{
		HoveredBoard->UpdatePlacementPreview(
			Battleship::EShipType::Destroyer,
			HoveredCoord,
			CurrentShipOrientation,
			false,
			false);

		const bool bValidBattleTargetBoard = HoveredBoard->IsSharedArenaBoard() || !HoveredBoard->IsOwnFleetBoard();
		HoveredBoard->SetHoveredCell(HoveredCoord, bValidBattleTargetBoard);
	}
	else
	{
		HoveredBoard->SetHoveredCell(HoveredCoord, false);
	}
}

void ABattleshipPlayerController::AdvanceToNextUnplacedShip()
{
	const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!GameLogic)
	{
		return;
	}

	const uint8 LocalSlot = static_cast<uint8>(Subsystem->GetLocalSlot());
	const Battleship::BattleshipBoard& Board = (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
		? GameLogic->GetSharedBoard()
		: GameLogic->GetIndividualBoard(LocalSlot);

	const std::vector<Battleship::ShipInstance> OwnedShips = Board.GetPlayerShips(LocalSlot);
	bool PlacedMask[Battleship::FLEET_SHIP_COUNT] = { false, false, false, false, false };
	for (const Battleship::ShipInstance& Ship : OwnedShips)
	{
		const int32 TypeIdx = static_cast<int32>(Ship.type);
		if (Ship.placed && TypeIdx >= 0 && TypeIdx < Battleship::FLEET_SHIP_COUNT)
		{
			PlacedMask[TypeIdx] = true;
		}
	}

	if (CurrentPlacementShipIndex >= 0
		&& CurrentPlacementShipIndex < Battleship::FLEET_SHIP_COUNT
		&& !PlacedMask[CurrentPlacementShipIndex])
	{
		return;
	}

	for (int32 Idx = 0; Idx < Battleship::FLEET_SHIP_COUNT; ++Idx)
	{
		if (!PlacedMask[Idx])
		{
			CurrentPlacementShipIndex = Idx;
			return;
		}
	}

	CurrentPlacementShipIndex = Battleship::FLEET_SHIP_COUNT;
}

void ABattleshipPlayerController::OnFireSalvoPressed()
{
	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!Subsystem || !GameLogic)
	{
		return;
	}

	ABattleshipBoardActor* TargetBoard = nullptr;
	Battleship::GridCoord TargetCoord{ 0, 0 };
	if (!TraceBoardUnderCursor(TargetBoard, TargetCoord) || !TargetBoard)
	{
		return;
	}

	const Battleship::EMatchPhase Phase = GameLogic->GetPhase();
	const int32 LocalSlot = Subsystem->GetLocalSlot();

	if (Phase == Battleship::EMatchPhase::Placement)
	{
		if ((TargetBoard->IsOwnFleetBoard() || TargetBoard->IsSharedArenaBoard())
			&& CurrentPlacementShipIndex < Battleship::FLEET_SHIP_COUNT)
		{
			const bool bVertical = (CurrentShipOrientation == Battleship::EOrientation::Vertical);
			if (Subsystem->PlaceLocalShip(CurrentPlacementShipIndex, TargetCoord.x, TargetCoord.y, bVertical))
			{
				AdvanceToNextUnplacedShip();
				if (ABattleshipGameMode* GM = GetBattleshipGameMode())
				{
					GM->RefreshAllBoards();
				}
			}
		}
		return;
	}

	if (Phase == Battleship::EMatchPhase::Battle)
	{
		if (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
		{
			if (!TargetBoard->IsSharedArenaBoard())
			{
				return;
			}

			int32 EffectiveTargetSlot = SelectedTargetSlot;
			if (EffectiveTargetSlot == LocalSlot
				|| !GameLogic->GetPlayer(static_cast<uint8>(EffectiveTargetSlot)).occupied
				|| GameLogic->GetPlayer(static_cast<uint8>(EffectiveTargetSlot)).eliminated)
			{
				CycleTargetOpponent(1);
				EffectiveTargetSlot = SelectedTargetSlot;
			}

			Subsystem->FireAtCell(EffectiveTargetSlot, TargetCoord.x, TargetCoord.y);
		}
		else
		{
			if (TargetBoard->IsOwnFleetBoard())
			{
				return;
			}

			const int32 BoardOwnerSlot = TargetBoard->GetOwningPlayerSlot();
			if (BoardOwnerSlot >= 0 && BoardOwnerSlot < Battleship::MAX_PLAYERS && BoardOwnerSlot != LocalSlot)
			{
				SelectedTargetSlot = BoardOwnerSlot;
				Subsystem->FireAtCell(SelectedTargetSlot, TargetCoord.x, TargetCoord.y);
			}
		}
	}
}

void ABattleshipPlayerController::OnRotateShipPressed()
{
	CurrentShipOrientation = (CurrentShipOrientation == Battleship::EOrientation::Horizontal)
		? Battleship::EOrientation::Vertical
		: Battleship::EOrientation::Horizontal;
}

void ABattleshipPlayerController::OnNextTargetBoardPressed()
{
	CycleTargetOpponent(1);
}

void ABattleshipPlayerController::OnPrevTargetBoardPressed()
{
	CycleTargetOpponent(-1);
}

void ABattleshipPlayerController::CycleTargetOpponent(int32 InDirection)
{
	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : 0;
	const int32 Step = (InDirection >= 0) ? 1 : -1;

	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		int32 Candidate = SelectedTargetSlot;
		for (int32 Offset = 0; Offset < Battleship::MAX_PLAYERS; ++Offset)
		{
			Candidate = ((Candidate + Step) % Battleship::MAX_PLAYERS + Battleship::MAX_PLAYERS) % Battleship::MAX_PLAYERS;
			if (Candidate == LocalSlot)
			{
				continue;
			}

			if (!GameLogic)
			{
				SetSelectedTargetSlot(Candidate);
				return;
			}

			const Battleship::PlayerSlotInfo& Info = GameLogic->GetPlayer(static_cast<uint8>(Candidate));
			const bool bPreferSurviving = (Pass == 0);
			if (bPreferSurviving)
			{
				if (Info.occupied && !Info.eliminated)
				{
					SetSelectedTargetSlot(Candidate);
					return;
				}
			}
			else if (Info.occupied)
			{
				SetSelectedTargetSlot(Candidate);
				return;
			}
		}
	}

	const int32 Fallback = ((SelectedTargetSlot + Step) % Battleship::MAX_PLAYERS + Battleship::MAX_PLAYERS) % Battleship::MAX_PLAYERS;
	SetSelectedTargetSlot((Fallback == LocalSlot) ? ((Fallback + 1) % Battleship::MAX_PLAYERS) : Fallback);
}

void ABattleshipPlayerController::SetSelectedTargetSlot(int32 InTargetSlot)
{
	const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : 0;
	const int32 Clamped = FMath::Clamp(InTargetSlot, 0, Battleship::MAX_PLAYERS - 1);
	if (Clamped == LocalSlot)
	{
		return;
	}

	SelectedTargetSlot = Clamped;
	if (ABattleshipGameMode* GM = GetBattleshipGameMode())
	{
		GM->SelectOpponentBoard(SelectedTargetSlot);
	}
}

void ABattleshipPlayerController::OnAutoPlaceFleetPressed()
{
	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	if (!Subsystem)
	{
		return;
	}

	if (Subsystem->AutoPlaceLocalFleet())
	{
		CurrentPlacementShipIndex = Battleship::FLEET_SHIP_COUNT;
		if (ABattleshipGameMode* GM = GetBattleshipGameMode())
		{
			GM->RefreshAllBoards();
		}
	}
}

void ABattleshipPlayerController::OnReadyTogglePressed()
{
	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!Subsystem || !GameLogic)
	{
		return;
	}

	const Battleship::EMatchPhase Phase = GameLogic->GetPhase();
	if (Phase == Battleship::EMatchPhase::Lobby)
	{
		Subsystem->ToggleLocalReady();
		if (Subsystem->GetPeerNode() && Subsystem->GetPeerNode()->IsLobbyLeader() && GameLogic->CanStartMatch())
		{
			Subsystem->RequestStartMatch();
		}
	}
	else if (Phase == Battleship::EMatchPhase::Placement)
	{
		if (Subsystem->ConfirmFleetPlacement())
		{
			if (ABattleshipGameMode* GM = GetBattleshipGameMode())
			{
				GM->RefreshAllBoards();
			}
		}
	}
}
