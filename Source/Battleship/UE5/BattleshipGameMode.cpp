#include "BattleshipGameMode.h"
#include "BattleshipBoardActor.h"
#include "BattleshipP2PSubsystem.h"
#include "BattleshipPlayerController.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

ABattleshipGameMode::ABattleshipGameMode()
{
	PlayerControllerClass = ABattleshipPlayerController::StaticClass();
	DefaultPawnClass = nullptr;
}

UBattleshipP2PSubsystem* ABattleshipGameMode::GetP2PSubsystem() const
{
	const UGameInstance* GI = GetGameInstance();
	return GI ? GI->GetSubsystem<UBattleshipP2PSubsystem>() : nullptr;
}

void ABattleshipGameMode::BeginPlay()
{
	Super::BeginPlay();

	if (UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem())
	{
		Subsystem->OnShotResolved.AddDynamic(this, &ABattleshipGameMode::HandleShotResolved);
		Subsystem->OnSoundCueTriggered.AddDynamic(this, &ABattleshipGameMode::HandleSoundCueTriggered);
		Subsystem->OnMatchPhaseChanged.AddDynamic(this, &ABattleshipGameMode::HandleMatchPhaseChanged);

		ViewedOpponentSlot = FindInitialOpponentSlot(Subsystem->GetLocalSlot());
	}

	RebuildBoardsForCurrentMode();
}

void ABattleshipGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem())
	{
		Subsystem->OnShotResolved.RemoveDynamic(this, &ABattleshipGameMode::HandleShotResolved);
		Subsystem->OnSoundCueTriggered.RemoveDynamic(this, &ABattleshipGameMode::HandleSoundCueTriggered);
		Subsystem->OnMatchPhaseChanged.RemoveDynamic(this, &ABattleshipGameMode::HandleMatchPhaseChanged);
	}

	DestroySpawnedBoards();

	if (TacticalCamera)
	{
		TacticalCamera->Destroy();
		TacticalCamera = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

int32 ABattleshipGameMode::FindInitialOpponentSlot(int32 InLocalSlot) const
{
	const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;

	if (GameLogic)
	{
		for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
		{
			if (Slot != InLocalSlot)
			{
				const Battleship::PlayerSlotInfo& PlayerInfo = GameLogic->GetPlayer(static_cast<uint8>(Slot));
				if (PlayerInfo.occupied && !PlayerInfo.eliminated)
				{
					return Slot;
				}
			}
		}

		for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
		{
			if (Slot != InLocalSlot && GameLogic->GetPlayer(static_cast<uint8>(Slot)).occupied)
			{
				return Slot;
			}
		}
	}

	return (InLocalSlot == 0) ? 1 : 0;
}

void ABattleshipGameMode::DestroySpawnedBoards()
{
	if (OwnFleetBoard)
	{
		OwnFleetBoard->Destroy();
		OwnFleetBoard = nullptr;
	}

	if (TargetOpponentBoard)
	{
		TargetOpponentBoard->Destroy();
		TargetOpponentBoard = nullptr;
	}

	if (SharedArenaBoard)
	{
		SharedArenaBoard->Destroy();
		SharedArenaBoard = nullptr;
	}
}

void ABattleshipGameMode::PositionTacticalCamera(bool bSharedArena, int32 InArenaGridSize)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (!TacticalCamera)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = this;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		TacticalCamera = World->SpawnActor<ACameraActor>(
			ACameraActor::StaticClass(),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			SpawnParams);

		if (TacticalCamera && TacticalCamera->GetCameraComponent())
		{
			TacticalCamera->GetCameraComponent()->bConstrainAspectRatio = false;
			TacticalCamera->GetCameraComponent()->SetFieldOfView(60.0f);
		}
	}

	if (!TacticalCamera)
	{
		return;
	}

	FVector CamLocation;
	if (bSharedArena)
	{
		const float ArenaSpan = static_cast<float>(FMath::Max(InArenaGridSize, 10)) * 120.0f;
		CamLocation = FVector(-ArenaSpan * 0.68f, 0.0f, ArenaSpan * 0.92f);
	}
	else
	{
		CamLocation = FVector(-1380.0f, 0.0f, 1520.0f);
	}

	const FRotator LookRot = (FVector::ZeroVector - CamLocation).Rotation();
	TacticalCamera->SetActorLocationAndRotation(CamLocation, LookRot);

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		PC->SetViewTargetWithBlend(TacticalCamera, 0.25f);
	}
}

void ABattleshipGameMode::RebuildBoardsForCurrentMode()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	DestroySpawnedBoards();

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;

	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : 0;
	if (ViewedOpponentSlot == LocalSlot)
	{
		ViewedOpponentSlot = FindInitialOpponentSlot(LocalSlot);
	}

	const Battleship::EGameRuleMode Mode = GameLogic
		? GameLogic->GetRuleMode()
		: Battleship::EGameRuleMode::IndividualClassic;
	SpawnedRuleMode = Mode;

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	if (Mode == Battleship::EGameRuleMode::SharedOceanArena)
	{
		int32 ArenaSize = Battleship::ComputeSharedArenaSize(GameLogic ? FMath::Max(GameLogic->GetOccupiedPlayerCount(), 2) : 2);
		if (GameLogic && GameLogic->GetSharedBoard().GetWidth() > 0)
		{
			ArenaSize = GameLogic->GetSharedBoard().GetWidth();
		}
		SpawnedArenaDimension = ArenaSize;

		SharedArenaBoard = World->SpawnActor<ABattleshipBoardActor>(
			ABattleshipBoardActor::StaticClass(),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			SpawnParams);

		if (SharedArenaBoard)
		{
			SharedArenaBoard->InitializeBoard(ArenaSize, ArenaSize, LocalSlot, false, true);
		}

		PositionTacticalCamera(true, ArenaSize);
	}
	else
	{
		SpawnedArenaDimension = Battleship::STANDARD_GRID_SIZE;
		const float HalfOffsetY = DualBoardSeparationY * 0.5f;

		OwnFleetBoard = World->SpawnActor<ABattleshipBoardActor>(
			ABattleshipBoardActor::StaticClass(),
			FVector(0.0f, -HalfOffsetY, 0.0f),
			FRotator::ZeroRotator,
			SpawnParams);
		if (OwnFleetBoard)
		{
			OwnFleetBoard->InitializeBoard(
				Battleship::STANDARD_GRID_SIZE,
				Battleship::STANDARD_GRID_SIZE,
				LocalSlot,
				true,
				false);
		}

		TargetOpponentBoard = World->SpawnActor<ABattleshipBoardActor>(
			ABattleshipBoardActor::StaticClass(),
			FVector(0.0f, HalfOffsetY, 0.0f),
			FRotator::ZeroRotator,
			SpawnParams);
		if (TargetOpponentBoard)
		{
			TargetOpponentBoard->InitializeBoard(
				Battleship::STANDARD_GRID_SIZE,
				Battleship::STANDARD_GRID_SIZE,
				ViewedOpponentSlot,
				false,
				false);
		}

		PositionTacticalCamera(false, Battleship::STANDARD_GRID_SIZE);
	}

	RefreshAllBoards();
}

void ABattleshipGameMode::RefreshAllBoards()
{
	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!Subsystem || !GameLogic)
	{
		return;
	}

	const uint8 LocalSlot = static_cast<uint8>(Subsystem->GetLocalSlot());
	const bool bRevealAll = (GameLogic->GetPhase() == Battleship::EMatchPhase::GameOver);

	if (GameLogic->GetRuleMode() != SpawnedRuleMode)
	{
		RebuildBoardsForCurrentMode();
		return;
	}

	if (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
	{
		const Battleship::BattleshipBoard& ArenaBoard = GameLogic->GetSharedBoard();
		if (!SharedArenaBoard || ArenaBoard.GetWidth() != SpawnedArenaDimension)
		{
			RebuildBoardsForCurrentMode();
			return;
		}
		SharedArenaBoard->SyncFromBoardState(ArenaBoard, LocalSlot, bRevealAll);
	}
	else
	{
		if (OwnFleetBoard)
		{
			OwnFleetBoard->SetOwningPlayerSlot(static_cast<int32>(LocalSlot));
			OwnFleetBoard->SyncFromBoardState(GameLogic->GetIndividualBoard(LocalSlot), LocalSlot, true);
		}

		if (TargetOpponentBoard)
		{
			if (ViewedOpponentSlot == static_cast<int32>(LocalSlot))
			{
				ViewedOpponentSlot = FindInitialOpponentSlot(static_cast<int32>(LocalSlot));
			}
			TargetOpponentBoard->SetOwningPlayerSlot(ViewedOpponentSlot);
			TargetOpponentBoard->SyncFromBoardState(
				GameLogic->GetIndividualBoard(static_cast<uint8>(ViewedOpponentSlot)),
				LocalSlot,
				bRevealAll);
		}
	}
}

void ABattleshipGameMode::SelectOpponentBoard(int32 InOpponentSlot)
{
	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : 0;
	if (InOpponentSlot < 0 || InOpponentSlot >= Battleship::MAX_PLAYERS || InOpponentSlot == LocalSlot)
	{
		return;
	}

	if (ViewedOpponentSlot != InOpponentSlot)
	{
		ViewedOpponentSlot = InOpponentSlot;
		if (TargetOpponentBoard)
		{
			TargetOpponentBoard->ClearDynamicVisuals();
			TargetOpponentBoard->SetOwningPlayerSlot(ViewedOpponentSlot);
		}
	}

	RefreshAllBoards();
}

void ABattleshipGameMode::HandleShotResolved(
	int32 ShooterSlot,
	int32 TargetSlot,
	int32 GridX,
	int32 GridY,
	int32 OutcomeIndex,
	int32 SunkShipTypeIndex)
{
	(void)ShooterSlot;
	(void)GridX;
	(void)GridY;
	(void)OutcomeIndex;
	(void)SunkShipTypeIndex;

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const Battleship::BattleshipGameLogic* GameLogic = Subsystem ? Subsystem->GetGameLogic() : nullptr;
	if (!Subsystem || !GameLogic)
	{
		return;
	}

	const Battleship::ShotRecord& Shot = Subsystem->GetLastResolvedShot();
	const int32 LocalSlot = Subsystem->GetLocalSlot();

	if (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
	{
		if (SharedArenaBoard)
		{
			SharedArenaBoard->HandleShotImpact(Shot);
			const bool bRevealAll = (GameLogic->GetPhase() == Battleship::EMatchPhase::GameOver);
			SharedArenaBoard->SyncFromBoardState(GameLogic->GetSharedBoard(), static_cast<uint8>(LocalSlot), bRevealAll);
		}
		return;
	}

	if (TargetSlot == LocalSlot)
	{
		if (OwnFleetBoard)
		{
			OwnFleetBoard->HandleShotImpact(Shot);
			OwnFleetBoard->SyncFromBoardState(
				GameLogic->GetIndividualBoard(static_cast<uint8>(LocalSlot)),
				static_cast<uint8>(LocalSlot),
				true);
		}
	}
	else if (TargetSlot >= 0 && TargetSlot < Battleship::MAX_PLAYERS)
	{
		if (ViewedOpponentSlot != TargetSlot)
		{
			SelectOpponentBoard(TargetSlot);
			if (ABattleshipPlayerController* PC = Cast<ABattleshipPlayerController>(UGameplayStatics::GetPlayerController(this, 0)))
			{
				PC->SetSelectedTargetSlot(TargetSlot);
			}
		}

		if (TargetOpponentBoard)
		{
			TargetOpponentBoard->HandleShotImpact(Shot);
			const bool bRevealAll = (GameLogic->GetPhase() == Battleship::EMatchPhase::GameOver);
			TargetOpponentBoard->SyncFromBoardState(
				GameLogic->GetIndividualBoard(static_cast<uint8>(ViewedOpponentSlot)),
				static_cast<uint8>(LocalSlot),
				bRevealAll);
		}
	}
}

void ABattleshipGameMode::HandleSoundCueTriggered(int32 SoundCueIndex)
{
	const int32 ClampedCue = FMath::Clamp(SoundCueIndex, 0, 7);
	const Battleship::ESoundCue Cue = static_cast<Battleship::ESoundCue>(ClampedCue);

	ABattleshipBoardActor* AudioBoard = SharedArenaBoard ? SharedArenaBoard.Get() : OwnFleetBoard.Get();
	if (!AudioBoard)
	{
		AudioBoard = TargetOpponentBoard.Get();
	}

	if (AudioBoard)
	{
		AudioBoard->PlayNavalSoundCue(Cue, AudioBoard->GetActorLocation());
	}
}

void ABattleshipGameMode::HandleMatchPhaseChanged(int32 OldPhaseIndex, int32 NewPhaseIndex)
{
	(void)OldPhaseIndex;

	UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : 0;
	ViewedOpponentSlot = FindInitialOpponentSlot(LocalSlot);

	RebuildBoardsForCurrentMode();

	const Battleship::EMatchPhase NewPhase = static_cast<Battleship::EMatchPhase>(FMath::Clamp(NewPhaseIndex, 0, 3));
	if (NewPhase == Battleship::EMatchPhase::Battle)
	{
		HandleSoundCueTriggered(static_cast<int32>(Battleship::ESoundCue::SonarPing));
	}
	else if (NewPhase == Battleship::EMatchPhase::GameOver && Subsystem)
	{
		const int32 WinnerSlot = Subsystem->GetWinnerSlot();
		const Battleship::ESoundCue EndCue = (WinnerSlot == LocalSlot)
			? Battleship::ESoundCue::VictoryFanfare
			: Battleship::ESoundCue::DefeatHorn;
		HandleSoundCueTriggered(static_cast<int32>(EndCue));
	}
}
