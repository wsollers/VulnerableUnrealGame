#include "BattleshipPlayerController.h"
#include "BattleshipBoardActor.h"
#include "BattleshipGameMode.h"
#include "BattleshipGameState.h"
#include "BattleshipOnlineSessionSubsystem.h"
#include "BattleshipP2PSubsystem.h"
#include "BattleshipPlayerState.h"
#include "Components/InputComponent.h"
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

	if (IsLocalController())
	{
		bShowMouseCursor = true;
		FInputModeGameAndUI InputMode;
		InputMode.SetHideCursorDuringCapture(false);
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(InputMode);
	}

	const int32 LocalSlot = GetEffectiveCommanderSlot();
	SelectedTargetSlot = (LocalSlot == 0) ? 1 : 0;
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

UBattleshipOnlineSessionSubsystem* ABattleshipPlayerController::GetOnlineSessionSubsystem() const
{
	const UGameInstance* GI = GetGameInstance();
	return GI ? GI->GetSubsystem<UBattleshipOnlineSessionSubsystem>() : nullptr;
}

ABattleshipGameMode* ABattleshipPlayerController::GetBattleshipGameMode() const
{
	const UWorld* CurrentWorld = GetWorld();
	return CurrentWorld ? CurrentWorld->GetAuthGameMode<ABattleshipGameMode>() : nullptr;
}

ABattleshipGameState* ABattleshipPlayerController::GetBattleshipGameState() const
{
	const UWorld* CurrentWorld = GetWorld();
	return CurrentWorld ? CurrentWorld->GetGameState<ABattleshipGameState>() : nullptr;
}

bool ABattleshipPlayerController::UsesReplicatedMatchFlow() const
{
	const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	if (Subsystem && Subsystem->IsNodeRunning())
	{
		return false;
	}

	return GetBattleshipGameState() != nullptr;
}

int32 ABattleshipPlayerController::GetEffectiveCommanderSlot() const
{
	if (const ABattleshipPlayerState* CmdrPlayerState = GetPlayerState<ABattleshipPlayerState>())
	{
		if (CmdrPlayerState->GetCommanderSlot() >= 0)
		{
			return CmdrPlayerState->GetCommanderSlot();
		}
	}

	if (ReplicatedAssignedSlot >= 0)
	{
		return ReplicatedAssignedSlot;
	}

	if (const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem())
	{
		return Subsystem->GetLocalSlot();
	}

	return 0;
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

	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return false;
	}

	float ClosestDistSq = TNumericLimits<float>::Max();
	for (TActorIterator<ABattleshipBoardActor> It(CurrentWorld); It; ++It)
	{
		ABattleshipBoardActor* Candidate = *It;
		if (!Candidate)
		{
			continue;
		}

		const FVector PlaneNormal = Candidate->GetActorUpVector();
		const FPlane BoardPlane(Candidate->GetActorLocation(), PlaneNormal);
		const float Denom = static_cast<float>(FVector::DotProduct(WorldDirection, PlaneNormal));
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
			const float DistSq = static_cast<float>(FVector::DistSquared(WorldOrigin, Intersection));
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

	if (!IsLocalController())
	{
		return;
	}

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

	if (!HoveredBoard || !bHasHover)
	{
		return;
	}

	if (UsesReplicatedMatchFlow())
	{
		const ABattleshipGameState* MatchGameState = GetBattleshipGameState();
		if (!MatchGameState)
		{
			return;
		}

		const EBattleshipPhase ReplicatedPhase = MatchGameState->GetCurrentPhase();
		if (ReplicatedPhase == EBattleshipPhase::Placement)
		{
			const bool bCanPlace = (HoveredBoard->IsSharedArenaBoard() || HoveredBoard->IsOwnFleetBoard())
				&& CurrentPlacementShipIndex < Battleship::FLEET_SHIP_COUNT;
			const Battleship::EShipType PreviewType = static_cast<Battleship::EShipType>(
				FMath::Clamp(CurrentPlacementShipIndex, 0, Battleship::FLEET_SHIP_COUNT - 1));
			HoveredBoard->UpdatePlacementPreview(PreviewType, HoveredCoord, CurrentShipOrientation, bCanPlace, bCanPlace);
			HoveredBoard->SetHoveredCell(HoveredCoord, bCanPlace);
		}
		else if (ReplicatedPhase == EBattleshipPhase::Battle)
		{
			HoveredBoard->UpdatePlacementPreview(
				Battleship::EShipType::Destroyer,
				HoveredCoord,
				CurrentShipOrientation,
				false,
				false);
			const bool bValidTargetBoard = HoveredBoard->IsSharedArenaBoard() || !HoveredBoard->IsOwnFleetBoard();
			HoveredBoard->SetHoveredCell(HoveredCoord, bValidTargetBoard);
		}
		else
		{
			HoveredBoard->SetHoveredCell(HoveredCoord, false);
		}
		return;
	}

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!GameLogic)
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
	ABattleshipBoardActor* TargetBoard = nullptr;
	Battleship::GridCoord TargetCoord{ 0, 0 };
	if (!TraceBoardUnderCursor(TargetBoard, TargetCoord) || !TargetBoard)
	{
		return;
	}

	if (UsesReplicatedMatchFlow())
	{
		const ABattleshipGameState* MatchGameState = GetBattleshipGameState();
		if (!MatchGameState)
		{
			return;
		}

		const int32 LocalSlot = GetEffectiveCommanderSlot();
		const EBattleshipPhase ReplicatedPhase = MatchGameState->GetCurrentPhase();

		if (ReplicatedPhase == EBattleshipPhase::Placement)
		{
			if ((TargetBoard->IsOwnFleetBoard() || TargetBoard->IsSharedArenaBoard())
				&& CurrentPlacementShipIndex < Battleship::FLEET_SHIP_COUNT)
			{
				const Battleship::EShipType ShipEnum = static_cast<Battleship::EShipType>(CurrentPlacementShipIndex);
				FBattleshipVesselPlacement NewVessel;
				NewVessel.VesselClass = static_cast<EBattleshipVesselClass>(CurrentPlacementShipIndex);
				NewVessel.OwnerSlot = LocalSlot;
				NewVessel.OriginX = TargetCoord.x;
				NewVessel.OriginY = TargetCoord.y;
				NewVessel.bVertical = (CurrentShipOrientation == Battleship::EOrientation::Vertical);
				NewVessel.Length = Battleship::GetShipLength(ShipEnum);
				NewVessel.HitMask = 0;

				StagedLocalVessels.Add(NewVessel);
				++CurrentPlacementShipIndex;
				if (CurrentPlacementShipIndex >= Battleship::FLEET_SHIP_COUNT)
				{
					SubmitStagedFleetToServer();
				}
			}
			return;
		}

		if (ReplicatedPhase == EBattleshipPhase::Battle)
		{
			int32 EffectiveTarget = SelectedTargetSlot;
			if (!TargetBoard->IsSharedArenaBoard())
			{
				if (TargetBoard->IsOwnFleetBoard())
				{
					return;
				}
				EffectiveTarget = TargetBoard->GetOwningPlayerSlot();
			}

			if (EffectiveTarget >= 0 && EffectiveTarget < Battleship::MAX_PLAYERS && EffectiveTarget != LocalSlot)
			{
				SelectedTargetSlot = EffectiveTarget;
				ServerRequestFireSalvo(SelectedTargetSlot, TargetCoord.x, TargetCoord.y);
			}
		}
		return;
	}

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!Subsystem || !GameLogic)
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
	const int32 LocalSlot = GetEffectiveCommanderSlot();
	const int32 Step = (InDirection >= 0) ? 1 : -1;

	if (UsesReplicatedMatchFlow())
	{
		const ABattleshipGameState* MatchGameState = GetBattleshipGameState();
		if (MatchGameState)
		{
			for (int32 Offset = 0; Offset < Battleship::MAX_PLAYERS; ++Offset)
			{
				const int32 Candidate = ((SelectedTargetSlot + Step * (Offset + 1)) % Battleship::MAX_PLAYERS + Battleship::MAX_PLAYERS) % Battleship::MAX_PLAYERS;
				if (Candidate == LocalSlot)
				{
					continue;
				}

				const FBattleshipCommanderSlotStats Stats = MatchGameState->GetCommanderStatsForSlot(Candidate);
				if (Stats.bSlotOccupied && !Stats.bEliminated)
				{
					SetSelectedTargetSlot(Candidate);
					return;
				}
			}
		}
	}

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;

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
	const int32 LocalSlot = GetEffectiveCommanderSlot();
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
	if (UsesReplicatedMatchFlow())
	{
		const int32 LocalSlot = GetEffectiveCommanderSlot();
		StagedLocalVessels.Reset();
		for (int32 ShipIdx = 0; ShipIdx < Battleship::FLEET_SHIP_COUNT; ++ShipIdx)
		{
			const Battleship::EShipType ShipEnum = static_cast<Battleship::EShipType>(ShipIdx);
			FBattleshipVesselPlacement Vessel;
			Vessel.VesselClass = static_cast<EBattleshipVesselClass>(ShipIdx);
			Vessel.OwnerSlot = LocalSlot;
			Vessel.OriginX = 0;
			Vessel.OriginY = ShipIdx * 2;
			Vessel.bVertical = false;
			Vessel.Length = Battleship::GetShipLength(ShipEnum);
			Vessel.HitMask = 0;
			StagedLocalVessels.Add(Vessel);
		}
		CurrentPlacementShipIndex = Battleship::FLEET_SHIP_COUNT;
		SubmitStagedFleetToServer();
		return;
	}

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
	if (UsesReplicatedMatchFlow())
	{
		const ABattleshipGameState* MatchGameState = GetBattleshipGameState();
		const ABattleshipPlayerState* CmdrPlayerState = GetPlayerState<ABattleshipPlayerState>();
		if (!MatchGameState || !CmdrPlayerState)
		{
			return;
		}

		if (MatchGameState->GetCurrentPhase() == EBattleshipPhase::Lobby)
		{
			ServerSetCommanderReady(!CmdrPlayerState->IsCommanderReady());
		}
		else if (MatchGameState->GetCurrentPhase() == EBattleshipPhase::Placement)
		{
			SubmitStagedFleetToServer();
		}
		return;
	}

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

void ABattleshipPlayerController::SubmitStagedFleetToServer()
{
	if (StagedLocalVessels.Num() > 0)
	{
		ServerSubmitFleetForSlot(GetEffectiveCommanderSlot(), StagedLocalVessels);
	}
}

void ABattleshipPlayerController::ServerSubmitFleetForSlot_Implementation(
	int32 TargetCommanderSlot,
	const TArray<FBattleshipVesselPlacement>& Vessels)
{
	ABattleshipGameMode* AuthGameMode = GetBattleshipGameMode();
	if (!AuthGameMode)
	{
		return;
	}

	AuthGameMode->ApplySubmittedFleetForSlot(TargetCommanderSlot, Vessels);
}

void ABattleshipPlayerController::ServerForceCellState_Implementation(
	int32 BoardSlot,
	int32 CellIndex,
	uint8 NewMark)
{
	ABattleshipGameState* MatchGameState = GetBattleshipGameState();
	if (!MatchGameState)
	{
		return;
	}

	MatchGameState->RawGridMarks[BoardSlot][CellIndex] = NewMark;
}

void ABattleshipPlayerController::ServerExecuteMatchDirective_Implementation(
	const FString& Directive,
	int32 TargetSlot)
{
	ABattleshipGameMode* AuthGameMode = GetBattleshipGameMode();
	ABattleshipGameState* MatchGameState = GetBattleshipGameState();
	if (!AuthGameMode || !MatchGameState)
	{
		return;
	}

	if (Directive.Equals(TEXT("KickSlot"), ESearchCase::IgnoreCase))
	{
		AuthGameMode->KickCommanderInSlot(TargetSlot);
	}
	else if (Directive.Equals(TEXT("EndMatch"), ESearchCase::IgnoreCase))
	{
		MatchGameState->SetCurrentPhase(EBattleshipPhase::PostMatch);
	}
	else if (Directive.Equals(TEXT("DeclareWinner"), ESearchCase::IgnoreCase))
	{
		MatchGameState->SetWinnerSlot(TargetSlot);
		MatchGameState->SetCurrentPhase(EBattleshipPhase::PostMatch);
	}
	else if (Directive.Equals(TEXT("AddBot"), ESearchCase::IgnoreCase))
	{
		AuthGameMode->AddBotCommander();
	}
}

bool ABattleshipPlayerController::ServerRequestFireSalvo_Validate(int32 TargetSlot, int32 GridX, int32 GridY)
{
	return TargetSlot >= 0 && TargetSlot < 8
		&& GridX >= 0 && GridX < 24
		&& GridY >= 0 && GridY < 24;
}

void ABattleshipPlayerController::ServerRequestFireSalvo_Implementation(int32 TargetSlot, int32 GridX, int32 GridY)
{
	if (!HasAuthority())
	{
		return;
	}

	ABattleshipGameState* MatchGameState = GetBattleshipGameState();
	ABattleshipGameMode* AuthGameMode = GetBattleshipGameMode();
	const ABattleshipPlayerState* CmdrPlayerState = GetPlayerState<ABattleshipPlayerState>();
	if (!MatchGameState || !AuthGameMode || !CmdrPlayerState)
	{
		return;
	}

	const int32 ShooterSlot = CmdrPlayerState->GetCommanderSlot();
	const EBattleshipPhase CurrentPhase = MatchGameState->GetCurrentPhase();
	if (ShooterSlot < 0 || ShooterSlot >= 8 || ShooterSlot == TargetSlot)
	{
		return;
	}

	if (ShooterSlot != MatchGameState->GetActiveTurnSlot() || CurrentPhase != EBattleshipPhase::Battle)
	{
		return;
	}

	FBattleshipSalvoResult SalvoResult;
	if (AuthGameMode->ProcessAuthoritativeSalvo(ShooterSlot, TargetSlot, GridX, GridY, SalvoResult))
	{
		ClientNotifySalvoAck(SalvoResult);
	}
}

bool ABattleshipPlayerController::ServerSelectRuleVariant_Validate(EBattleshipRuleVariant NewVariant)
{
	const uint8 VariantValue = static_cast<uint8>(NewVariant);
	return VariantValue <= static_cast<uint8>(EBattleshipRuleVariant::SharedOceanArena);
}

void ABattleshipPlayerController::ServerSelectRuleVariant_Implementation(EBattleshipRuleVariant NewVariant)
{
	if (!HasAuthority())
	{
		return;
	}

	ABattleshipGameState* MatchGameState = GetBattleshipGameState();
	ABattleshipGameMode* AuthGameMode = GetBattleshipGameMode();
	const ABattleshipPlayerState* CmdrPlayerState = GetPlayerState<ABattleshipPlayerState>();
	if (!MatchGameState || !AuthGameMode || !CmdrPlayerState)
	{
		return;
	}

	if (CmdrPlayerState->GetCommanderSlot() != 0)
	{
		return;
	}

	if (MatchGameState->GetCurrentPhase() != EBattleshipPhase::Lobby)
	{
		return;
	}

	AuthGameMode->ConfigureMatchRuleVariant(NewVariant);
}

bool ABattleshipPlayerController::ServerSetCommanderReady_Validate(bool bNewReady)
{
	(void)bNewReady;
	return true;
}

void ABattleshipPlayerController::ServerSetCommanderReady_Implementation(bool bNewReady)
{
	if (!HasAuthority())
	{
		return;
	}

	ABattleshipGameMode* AuthGameMode = GetBattleshipGameMode();
	const ABattleshipPlayerState* CmdrPlayerState = GetPlayerState<ABattleshipPlayerState>();
	if (!AuthGameMode || !CmdrPlayerState)
	{
		return;
	}

	const int32 CallerSlot = CmdrPlayerState->GetCommanderSlot();
	if (CallerSlot >= 0 && CallerSlot < 8)
	{
		AuthGameMode->UpdateCommanderReadyStatus(CallerSlot, bNewReady);
	}
}

bool ABattleshipPlayerController::ServerSendChatMessage_Validate(const FString& ChatMessage)
{
	return ChatMessage.Len() <= 256;
}

void ABattleshipPlayerController::ServerSendChatMessage_Implementation(const FString& ChatMessage)
{
	if (!HasAuthority() || ChatMessage.IsEmpty())
	{
		return;
	}

	ABattleshipGameMode* AuthGameMode = GetBattleshipGameMode();
	const ABattleshipPlayerState* CmdrPlayerState = GetPlayerState<ABattleshipPlayerState>();
	if (!AuthGameMode || !CmdrPlayerState)
	{
		return;
	}

	const int32 CallerSlot = CmdrPlayerState->GetCommanderSlot();
	if (CallerSlot >= 0 && CallerSlot < 8)
	{
		AuthGameMode->BroadcastCommanderChat(CallerSlot, CmdrPlayerState->GetCommanderCallsign(), ChatMessage.Left(256));
	}
}

void ABattleshipPlayerController::ClientSyncAssignedCommanderSlot_Implementation(
	int32 AssignedSlot,
	const FString& JoinTicket)
{
	ReplicatedAssignedSlot = AssignedSlot;
	CachedSessionTicket = JoinTicket;
	SelectedTargetSlot = (AssignedSlot == 0) ? 1 : 0;
}

void ABattleshipPlayerController::ClientReceiveFogFilteredFleet_Implementation(
	const TArray<FBattleshipVesselPlacement>& VisibleVessels)
{
	ClientVisibleVessels = VisibleVessels;
}

void ABattleshipPlayerController::ClientNotifySalvoAck_Implementation(const FBattleshipSalvoResult& SalvoResult)
{
	LastAcknowledgedSalvo = SalvoResult;
}

void ABattleshipPlayerController::ClientReceivePeerRedirect_Implementation(const FString& RedirectEndpoint)
{
	if (UBattleshipOnlineSessionSubsystem* OnlineSub = GetOnlineSessionSubsystem())
	{
		OnlineSub->TravelToVerifiedLanEndpoint(this, RedirectEndpoint);
	}
}
