#include "BattleshipGameMode.h"
#include "BattleshipBoardActor.h"
#include "BattleshipGameState.h"
#include "BattleshipHUD.h"
#include "BattleshipOnlineSessionSubsystem.h"
#include "BattleshipP2PSubsystem.h"
#include "BattleshipPlayerController.h"
#include "BattleshipPlayerState.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Containers/StringConv.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameSession.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Guid.h"
#include "TimerManager.h"

ABattleshipGameMode::ABattleshipGameMode()
{
	GameStateClass = ABattleshipGameState::StaticClass();
	PlayerStateClass = ABattleshipPlayerState::StaticClass();
	PlayerControllerClass = ABattleshipPlayerController::StaticClass();
	HUDClass = ABattleshipHUD::StaticClass();
	DefaultPawnClass = nullptr;
}

UBattleshipP2PSubsystem* ABattleshipGameMode::GetP2PSubsystem() const
{
	const UGameInstance* GI = GetGameInstance();
	return GI ? GI->GetSubsystem<UBattleshipP2PSubsystem>() : nullptr;
}

ABattleshipGameState* ABattleshipGameMode::GetBattleshipGameState() const
{
	return GetGameState<ABattleshipGameState>();
}

const Battleship::BattleshipGameLogic* ABattleshipGameMode::ResolveActiveGameLogic() const
{
	const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	if (Subsystem && Subsystem->IsNodeRunning() && Subsystem->GetGameLogic())
	{
		return Subsystem->GetGameLogic();
	}

	return &AuthoritativeLogic;
}

int32 ABattleshipGameMode::ResolveLocalViewerSlot() const
{
	const UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem();
	if (Subsystem && Subsystem->IsNodeRunning())
	{
		return Subsystem->GetLocalSlot();
	}

	if (const ABattleshipPlayerController* PrimaryPC = Cast<ABattleshipPlayerController>(UGameplayStatics::GetPlayerController(this, 0)))
	{
		return PrimaryPC->GetEffectiveCommanderSlot();
	}

	return 0;
}

void ABattleshipGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	const FString RuleOption = UGameplayStatics::ParseOption(OptionsString, TEXT("RuleMode"));
	int32 ParsedRuleMode = 0;
	if (!RuleOption.IsEmpty())
	{
		ParsedRuleMode = FMath::Clamp(FCString::Atoi(*RuleOption), 0, 2);
	}

	const FString MaxPlayersOption = UGameplayStatics::ParseOption(OptionsString, TEXT("MaxPlayers"));
	if (!MaxPlayersOption.IsEmpty())
	{
		MaxSessionCommanders = FMath::Clamp(FCString::Atoi(*MaxPlayersOption), 2, 8);
	}
	else
	{
		MaxSessionCommanders = 8;
	}

	HostAdminToken = UGameplayStatics::ParseOption(OptionsString, TEXT("AdminPin"));
	if (HostAdminToken.IsEmpty())
	{
		HostAdminToken = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}

	ReservedSlotTokens[0] = HostAdminToken;
	for (int32 SlotIdx = 1; SlotIdx < 8; ++SlotIdx)
	{
		ReservedSlotTokens[SlotIdx].Empty();
	}

	AuthoritativeLogic.ResetMatch(static_cast<Battleship::EGameRuleMode>(ParsedRuleMode));
	ConnectedCommanderCount = 0;
}

void ABattleshipGameMode::PreLogin(
	const FString& Options,
	const FString& Address,
	const FUniqueNetIdRepl& InUniqueId,
	FString& ErrorMessage)
{
	Super::PreLogin(Options, Address, InUniqueId, ErrorMessage);
	if (!ErrorMessage.IsEmpty())
	{
		return;
	}

	if (ConnectedCommanderCount >= MaxSessionCommanders)
	{
		ErrorMessage = TEXT("SessionFull");
		return;
	}

	const FString AdminPinOption = UGameplayStatics::ParseOption(Options, TEXT("AdminPin"));
	const FString SlotOverrideOption = UGameplayStatics::ParseOption(Options, TEXT("SlotOverride"));
	if (!SlotOverrideOption.IsEmpty())
	{
		const int32 RequestedSlot = FCString::Atoi(*SlotOverrideOption);
		if (RequestedSlot < 8)
		{
			const FString& ExpectedSlotToken = ReservedSlotTokens[RequestedSlot];
			if (!ExpectedSlotToken.IsEmpty() && ExpectedSlotToken != AdminPinOption)
			{
				ErrorMessage = TEXT("ReservedSlotPinMismatch");
				return;
			}
		}
		else
		{
			ErrorMessage = TEXT("SlotOutOfRange");
			return;
		}
	}

	const FString TicketOption = UGameplayStatics::ParseOption(Options, TEXT("Ticket"));
	if (!TicketOption.IsEmpty())
	{
		if (const UGameInstance* GI = GetGameInstance())
		{
			if (const UBattleshipOnlineSessionSubsystem* OnlineSub = GI->GetSubsystem<UBattleshipOnlineSessionSubsystem>())
			{
				if (!OnlineSub->ValidateSessionJoinTicket(TicketOption))
				{
					ErrorMessage = TEXT("InvalidJoinTicket");
					return;
				}
			}
		}
	}
}

void ABattleshipGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);

	if (!NewPlayer)
	{
		return;
	}

	ABattleshipPlayerState* CmdrPlayerState = NewPlayer->GetPlayerState<ABattleshipPlayerState>();
	if (!CmdrPlayerState)
	{
		return;
	}

	FString DesiredCallsign = CmdrPlayerState->GetPlayerName();
	if (DesiredCallsign.IsEmpty())
	{
		DesiredCallsign = FString::Printf(TEXT("Commander_%d"), ConnectedCommanderCount + 1);
	}

	FTCHARToUTF8 Utf8Callsign(*DesiredCallsign);
	const uint32 AssignedPeerId = NextSyntheticPeerId++;
	int32 AssignedSlot = AuthoritativeLogic.AssignNextFreeSlot(AssignedPeerId, Utf8Callsign.Get(), false);
	if (AssignedSlot < 0)
	{
		AssignedSlot = FMath::Clamp(ConnectedCommanderCount, 0, 7);
		AuthoritativeLogic.AddOrUpdatePlayer(static_cast<uint8>(AssignedSlot), AssignedPeerId, Utf8Callsign.Get(), false);
	}

	++ConnectedCommanderCount;

	FString IssuedTicket;
	if (UGameInstance* GI = GetGameInstance())
	{
		if (UBattleshipOnlineSessionSubsystem* OnlineSub = GI->GetSubsystem<UBattleshipOnlineSessionSubsystem>())
		{
			IssuedTicket = OnlineSub->IssueSessionJoinTicket(AssignedSlot);
		}
	}

	CmdrPlayerState->SetCommanderSlot(AssignedSlot);
	CmdrPlayerState->SetCommanderCallsign(DesiredCallsign);
	CmdrPlayerState->SetShipsRemaining(Battleship::FLEET_SHIP_COUNT);
	CmdrPlayerState->SetAssignedJoinTicket(IssuedTicket);
	if (AssignedSlot == 0)
	{
		CmdrPlayerState->SetExpectedHostToken(HostAdminToken);
	}

	if (ABattleshipPlayerController* BattleshipPC = Cast<ABattleshipPlayerController>(NewPlayer))
	{
		BattleshipPC->ClientSyncAssignedCommanderSlot(AssignedSlot, IssuedTicket);
	}

	SyncGameStateFromAuthoritativeLogic();
}

void ABattleshipGameMode::Logout(AController* Exiting)
{
	if (Exiting)
	{
		if (const ABattleshipPlayerState* CmdrPlayerState = Exiting->GetPlayerState<ABattleshipPlayerState>())
		{
			const int32 ExitingSlot = CmdrPlayerState->GetCommanderSlot();
			if (ExitingSlot >= 0 && ExitingSlot < Battleship::MAX_PLAYERS)
			{
				AuthoritativeLogic.RemovePlayer(static_cast<uint8>(ExitingSlot));
				ConnectedCommanderCount = FMath::Max(0, ConnectedCommanderCount - 1);
				if (AuthoritativeLogic.GetPhase() == Battleship::EMatchPhase::Battle
					&& static_cast<int32>(AuthoritativeLogic.GetActiveTurnSlot()) == ExitingSlot)
				{
					AuthoritativeLogic.AdvanceToNextSurvivingPlayer();
				}
				SyncGameStateFromAuthoritativeLogic();
			}
		}
	}

	Super::Logout(Exiting);
}

void ABattleshipGameMode::BeginPlay()
{
	Super::BeginPlay();

	if (UBattleshipP2PSubsystem* Subsystem = GetP2PSubsystem())
	{
		Subsystem->OnShotResolved.AddDynamic(this, &ABattleshipGameMode::HandleShotResolved);
		Subsystem->OnSoundCueTriggered.AddDynamic(this, &ABattleshipGameMode::HandleSoundCueTriggered);
		Subsystem->OnMatchPhaseChanged.AddDynamic(this, &ABattleshipGameMode::HandleMatchPhaseChanged);
	}

	ViewedOpponentSlot = FindInitialOpponentSlot(ResolveLocalViewerSlot());
	SyncGameStateFromAuthoritativeLogic();
	RebuildBoardsForCurrentMode();
}

void ABattleshipGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* CurrentWorld = GetWorld())
	{
		CurrentWorld->GetTimerManager().ClearTimer(BotTurnTimerHandle);
	}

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

void ABattleshipGameMode::ConfigureMatchRuleVariant(EBattleshipRuleVariant NewVariant)
{
	if (AuthoritativeLogic.GetPhase() != Battleship::EMatchPhase::Lobby)
	{
		return;
	}

	const Battleship::EGameRuleMode CoreMode = static_cast<Battleship::EGameRuleMode>(
		FMath::Clamp(static_cast<int32>(NewVariant), 0, 2));
	AuthoritativeLogic.SetRuleMode(CoreMode);
	SyncGameStateFromAuthoritativeLogic();
	RebuildBoardsForCurrentMode();
}

void ABattleshipGameMode::UpdateCommanderReadyStatus(int32 CommanderSlot, bool bIsReady)
{
	if (CommanderSlot < 0 || CommanderSlot >= Battleship::MAX_PLAYERS)
	{
		return;
	}

	if (AuthoritativeLogic.GetPhase() != Battleship::EMatchPhase::Lobby)
	{
		return;
	}

	AuthoritativeLogic.SetPlayerReady(static_cast<uint8>(CommanderSlot), bIsReady);
	if (ABattleshipGameState* MatchGameState = GetBattleshipGameState())
	{
		if (ABattleshipPlayerState* CmdrPS = MatchGameState->FindCommanderPlayerState(CommanderSlot))
		{
			CmdrPS->SetCommanderReady(bIsReady);
		}
	}

	if (AuthoritativeLogic.CanStartMatch() && AuthoritativeLogic.StartPlacementPhase())
	{
		for (int32 SlotIdx = 0; SlotIdx < Battleship::MAX_PLAYERS; ++SlotIdx)
		{
			const Battleship::PlayerSlotInfo& Info = AuthoritativeLogic.GetPlayer(static_cast<uint8>(SlotIdx));
			if (Info.occupied && Info.isBot)
			{
				AuthoritativeLogic.AutoPlaceForPlayer(static_cast<uint8>(SlotIdx), static_cast<uint32>(FMath::Rand()));
				AuthoritativeLogic.MarkPlacementComplete(static_cast<uint8>(SlotIdx));
			}
		}
		RebuildBoardsForCurrentMode();
	}

	SyncGameStateFromAuthoritativeLogic();
}

bool ABattleshipGameMode::ApplySubmittedFleetForSlot(
	int32 TargetCommanderSlot,
	const TArray<FBattleshipVesselPlacement>& Vessels)
{
	if (TargetCommanderSlot < 0 || TargetCommanderSlot >= Battleship::MAX_PLAYERS)
	{
		return false;
	}

	if (AuthoritativeLogic.GetPhase() != Battleship::EMatchPhase::Placement)
	{
		return false;
	}

	const uint8 SlotByte = static_cast<uint8>(TargetCommanderSlot);
	AuthoritativeLogic.ClearPlayerShips(SlotByte);

	for (const FBattleshipVesselPlacement& Entry : Vessels)
	{
		const int32 TypeIdx = FMath::Clamp(static_cast<int32>(Entry.VesselClass), 0, Battleship::FLEET_SHIP_COUNT - 1);
		const Battleship::EShipType ShipType = static_cast<Battleship::EShipType>(TypeIdx);
		const Battleship::EOrientation ShipOrient = Entry.bVertical
			? Battleship::EOrientation::Vertical
			: Battleship::EOrientation::Horizontal;
		AuthoritativeLogic.PlacePlayerShip(SlotByte, ShipType, Battleship::GridCoord{ Entry.OriginX, Entry.OriginY }, ShipOrient);
	}

	if (!AuthoritativeLogic.MarkPlacementComplete(SlotByte))
	{
		AuthoritativeLogic.AutoPlaceForPlayer(SlotByte, static_cast<uint32>(FMath::Rand()));
		AuthoritativeLogic.MarkPlacementComplete(SlotByte);
	}

	if (ABattleshipGameState* MatchGameState = GetBattleshipGameState())
	{
		MatchGameState->ReplaceAuthoritativeSlotFleet(TargetCommanderSlot, Vessels);
		if (ABattleshipPlayerState* CmdrPS = MatchGameState->FindCommanderPlayerState(TargetCommanderSlot))
		{
			CmdrPS->SetFleetCommitted(true);
		}
	}

	if (AuthoritativeLogic.AreAllPlacementsComplete() && AuthoritativeLogic.TryBeginBattlePhase())
	{
		if (ABattleshipGameState* MatchGameState = GetBattleshipGameState())
		{
			const TArray<FBattleshipVesselPlacement> FullPlacements = CollectAllAuthoritativePlacements();
			MatchGameState->SetAllAuthoritativePlacements(FullPlacements);
			MatchGameState->MulticastSyncFullBoardPlacements(FullPlacements);
		}
		DispatchFogFilteredFleetsToClients();
		ScheduleBotTurnIfNeeded();
	}

	SyncGameStateFromAuthoritativeLogic();
	RefreshAllBoards();
	return true;
}

bool ABattleshipGameMode::ProcessAuthoritativeSalvo(
	int32 ShooterSlot,
	int32 TargetSlot,
	int32 GridX,
	int32 GridY,
	FBattleshipSalvoResult& OutResult)
{
	if (ShooterSlot < 0 || ShooterSlot >= Battleship::MAX_PLAYERS
		|| TargetSlot < 0 || TargetSlot >= Battleship::MAX_PLAYERS)
	{
		return false;
	}

	const Battleship::GridCoord TargetCoord{ GridX, GridY };
	if (!AuthoritativeLogic.CanPlayerFire(
		static_cast<uint8>(ShooterSlot),
		static_cast<uint8>(TargetSlot),
		TargetCoord))
	{
		return false;
	}

	const Battleship::ShotRecord Record = AuthoritativeLogic.ExecuteShot(
		static_cast<uint8>(ShooterSlot),
		static_cast<uint8>(TargetSlot),
		TargetCoord);

	if (Record.outcome == Battleship::EShotOutcome::Invalid
		|| Record.outcome == Battleship::EShotOutcome::AlreadyShot)
	{
		return false;
	}

	OutResult.ShooterSlot = static_cast<int32>(Record.shooterSlot);
	OutResult.TargetSlot = static_cast<int32>(Record.targetSlot);
	OutResult.GridX = Record.coord.x;
	OutResult.GridY = Record.coord.y;
	OutResult.OutcomeCode = static_cast<int32>(Record.outcome);
	OutResult.ImpactedOwnerSlot = (Record.impactedOwnerSlot == 0xFF) ? -1 : static_cast<int32>(Record.impactedOwnerSlot);
	OutResult.bShipSunk = (Record.outcome == Battleship::EShotOutcome::Sunk
		|| Record.outcome == Battleship::EShotOutcome::PlayerEliminated);
	OutResult.bPlayerEliminated = (Record.outcome == Battleship::EShotOutcome::PlayerEliminated);

	if (OutResult.bShipSunk)
	{
		OutResult.RevealedVessel.VesselClass = static_cast<EBattleshipVesselClass>(
			FMath::Clamp(static_cast<int32>(Record.revealedShip.type), 0, 4));
		OutResult.RevealedVessel.OwnerSlot = static_cast<int32>(Record.revealedShip.ownerSlot);
		OutResult.RevealedVessel.OriginX = Record.revealedShip.origin.x;
		OutResult.RevealedVessel.OriginY = Record.revealedShip.origin.y;
		OutResult.RevealedVessel.bVertical = (Record.revealedShip.orientation == Battleship::EOrientation::Vertical);
		OutResult.RevealedVessel.Length = static_cast<int32>(Record.revealedShip.length);
		OutResult.RevealedVessel.HitMask = static_cast<int32>(Record.revealedShip.hitMask);
	}

	SyncGameStateFromAuthoritativeLogic();

	if (ABattleshipGameState* MatchGameState = GetBattleshipGameState())
	{
		const TArray<FBattleshipVesselPlacement> UpdatedPlacements = CollectAllAuthoritativePlacements();
		MatchGameState->SetAllAuthoritativePlacements(UpdatedPlacements);
		MatchGameState->MulticastNotifySalvoImpact(OutResult);
	}

	if (OutResult.bShipSunk)
	{
		DispatchFogFilteredFleetsToClients();
	}

	RefreshAllBoards();
	ScheduleBotTurnIfNeeded();
	return true;
}

bool ABattleshipGameMode::AddBotCommander()
{
	if (AuthoritativeLogic.GetPhase() != Battleship::EMatchPhase::Lobby)
	{
		return false;
	}

	const FString BotName = FString::Printf(TEXT("AI_Admiral_%d"), AuthoritativeLogic.GetOccupiedPlayerCount() + 1);
	FTCHARToUTF8 Utf8BotName(*BotName);
	const int32 BotSlot = AuthoritativeLogic.AssignNextFreeSlot(NextSyntheticPeerId++, Utf8BotName.Get(), true);
	if (BotSlot < 0)
	{
		return false;
	}

	AuthoritativeLogic.SetPlayerReady(static_cast<uint8>(BotSlot), true);
	SyncGameStateFromAuthoritativeLogic();
	return true;
}

bool ABattleshipGameMode::KickCommanderInSlot(int32 TargetSlot)
{
	if (TargetSlot < 0 || TargetSlot >= Battleship::MAX_PLAYERS)
	{
		return false;
	}

	UWorld* CurrentWorld = GetWorld();
	if (CurrentWorld && GameSession)
	{
		for (FConstPlayerControllerIterator It = CurrentWorld->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* CandidatePC = It->Get();
			if (!CandidatePC)
			{
				continue;
			}

			const ABattleshipPlayerState* CmdrPS = CandidatePC->GetPlayerState<ABattleshipPlayerState>();
			if (CmdrPS && CmdrPS->GetCommanderSlot() == TargetSlot)
			{
				GameSession->KickPlayer(CandidatePC, FText::FromString(TEXT("Removed from match")));
				break;
			}
		}
	}

	AuthoritativeLogic.RemovePlayer(static_cast<uint8>(TargetSlot));
	SyncGameStateFromAuthoritativeLogic();
	return true;
}

void ABattleshipGameMode::BroadcastCommanderChat(
	int32 SenderSlot,
	const FString& SenderCallsign,
	const FString& ChatMessage)
{
	FTCHARToUTF8 Utf8Name(*SenderCallsign);
	FTCHARToUTF8 Utf8Text(*ChatMessage);
	AuthoritativeLogic.AddChatMessage(
		static_cast<uint8>(FMath::Clamp(SenderSlot, 0, 7)),
		Utf8Name.Get(),
		Utf8Text.Get());

	if (ABattleshipGameState* MatchGameState = GetBattleshipGameState())
	{
		MatchGameState->MulticastReceiveChatLine(SenderSlot, SenderCallsign, ChatMessage);
	}
}

float ABattleshipGameMode::ComputeBotJitterDelay() const
{
	return FMath::FRandRange(0.35f, 0.75f);
}

void ABattleshipGameMode::ScheduleBotTurnIfNeeded()
{
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return;
	}

	CurrentWorld->GetTimerManager().ClearTimer(BotTurnTimerHandle);

	if (AuthoritativeLogic.GetPhase() != Battleship::EMatchPhase::Battle)
	{
		return;
	}

	const uint8 ActiveSlot = AuthoritativeLogic.GetActiveTurnSlot();
	const Battleship::PlayerSlotInfo& ActiveInfo = AuthoritativeLogic.GetPlayer(ActiveSlot);
	if (ActiveInfo.occupied && ActiveInfo.isBot && !ActiveInfo.eliminated)
	{
		GetWorldTimerManager().SetTimer(
			BotTurnTimerHandle,
			this,
			&ABattleshipGameMode::ExecuteScheduledBotTurn,
			ComputeBotJitterDelay(),
			false);
	}
}

void ABattleshipGameMode::ExecuteScheduledBotTurn()
{
	if (AuthoritativeLogic.GetPhase() != Battleship::EMatchPhase::Battle)
	{
		return;
	}

	const uint8 BotSlot = AuthoritativeLogic.GetActiveTurnSlot();
	const Battleship::PlayerSlotInfo& BotInfo = AuthoritativeLogic.GetPlayer(BotSlot);
	if (!BotInfo.occupied || !BotInfo.isBot || BotInfo.eliminated)
	{
		return;
	}

	uint8 BotTargetSlot = 0;
	Battleship::GridCoord BotCoord{ 0, 0 };
	if (AuthoritativeLogic.ComputeBotMove(BotSlot, BotTargetSlot, BotCoord, static_cast<uint32>(FMath::Rand())))
	{
		FBattleshipSalvoResult BotSalvoResult;
		ProcessAuthoritativeSalvo(
			static_cast<int32>(BotSlot),
			static_cast<int32>(BotTargetSlot),
			BotCoord.x,
			BotCoord.y,
			BotSalvoResult);
	}
}

TArray<FBattleshipVesselPlacement> ABattleshipGameMode::CollectAllAuthoritativePlacements() const
{
	TArray<FBattleshipVesselPlacement> AllPlacements;

	if (AuthoritativeLogic.GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
	{
		for (const Battleship::ShipInstance& Ship : AuthoritativeLogic.GetSharedBoard().GetShips())
		{
			if (!Ship.placed)
			{
				continue;
			}
			FBattleshipVesselPlacement Entry;
			Entry.VesselClass = static_cast<EBattleshipVesselClass>(FMath::Clamp(static_cast<int32>(Ship.type), 0, 4));
			Entry.OwnerSlot = static_cast<int32>(Ship.ownerSlot);
			Entry.OriginX = Ship.origin.x;
			Entry.OriginY = Ship.origin.y;
			Entry.bVertical = (Ship.orientation == Battleship::EOrientation::Vertical);
			Entry.Length = static_cast<int32>(Ship.length);
			Entry.HitMask = static_cast<int32>(Ship.hitMask);
			AllPlacements.Add(Entry);
		}
	}
	else
	{
		for (int32 SlotIdx = 0; SlotIdx < Battleship::MAX_PLAYERS; ++SlotIdx)
		{
			for (const Battleship::ShipInstance& Ship : AuthoritativeLogic.GetIndividualBoard(static_cast<uint8>(SlotIdx)).GetShips())
			{
				if (!Ship.placed)
				{
					continue;
				}
				FBattleshipVesselPlacement Entry;
				Entry.VesselClass = static_cast<EBattleshipVesselClass>(FMath::Clamp(static_cast<int32>(Ship.type), 0, 4));
				Entry.OwnerSlot = SlotIdx;
				Entry.OriginX = Ship.origin.x;
				Entry.OriginY = Ship.origin.y;
				Entry.bVertical = (Ship.orientation == Battleship::EOrientation::Vertical);
				Entry.Length = static_cast<int32>(Ship.length);
				Entry.HitMask = static_cast<int32>(Ship.hitMask);
				AllPlacements.Add(Entry);
			}
		}
	}

	return AllPlacements;
}

void ABattleshipGameMode::DispatchFogFilteredFleetsToClients()
{
	UWorld* CurrentWorld = GetWorld();
	ABattleshipGameState* MatchGameState = GetBattleshipGameState();
	if (!CurrentWorld || !MatchGameState)
	{
		return;
	}

	for (FConstPlayerControllerIterator It = CurrentWorld->GetPlayerControllerIterator(); It; ++It)
	{
		ABattleshipPlayerController* CmdrPC = Cast<ABattleshipPlayerController>(It->Get());
		if (!CmdrPC)
		{
			continue;
		}

		const int32 ViewerSlot = CmdrPC->GetEffectiveCommanderSlot();
		CmdrPC->ClientReceiveFogFilteredFleet(MatchGameState->BuildFogFilteredVesselsForViewer(ViewerSlot));
	}
}

void ABattleshipGameMode::SyncGameStateFromAuthoritativeLogic()
{
	ABattleshipGameState* MatchGameState = GetBattleshipGameState();
	if (!MatchGameState)
	{
		return;
	}

	MatchGameState->SetRuleVariant(static_cast<EBattleshipRuleVariant>(static_cast<uint8>(AuthoritativeLogic.GetRuleMode())));
	MatchGameState->SetCurrentPhase(static_cast<EBattleshipPhase>(static_cast<uint8>(AuthoritativeLogic.GetPhase())));
	MatchGameState->SetActiveTurnSlot(static_cast<int32>(AuthoritativeLogic.GetActiveTurnSlot()));
	MatchGameState->SetShotsRemainingInTurn(AuthoritativeLogic.GetShotsRemainingInTurn());
	MatchGameState->SetWinnerSlot(AuthoritativeLogic.GetWinnerSlot());

	if (AuthoritativeLogic.GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
	{
		const int32 SharedWidth = AuthoritativeLogic.GetSharedBoard().GetWidth();
		MatchGameState->SetSharedArenaDimension(SharedWidth > 0 ? SharedWidth : Battleship::STANDARD_GRID_SIZE);
	}

	TArray<FBattleshipPeerDescriptor> Roster;
	for (int32 SlotIdx = 0; SlotIdx < Battleship::MAX_PLAYERS; ++SlotIdx)
	{
		const Battleship::PlayerSlotInfo& Info = AuthoritativeLogic.GetPlayer(static_cast<uint8>(SlotIdx));
		FBattleshipCommanderSlotStats Stats;
		Stats.CommanderSlot = SlotIdx;
		Stats.ShipsRemaining = static_cast<int32>(Info.shipsRemaining);
		Stats.HitsScored = static_cast<int32>(Info.hitsScored);
		Stats.ShotsFired = static_cast<int32>(Info.shotsFired);
		Stats.bSlotOccupied = Info.occupied;
		Stats.bEliminated = Info.eliminated;
		MatchGameState->SetCommanderStatsForSlot(SlotIdx, Stats);

		if (ABattleshipPlayerState* CmdrPS = MatchGameState->FindCommanderPlayerState(SlotIdx))
		{
			CmdrPS->SetShipsRemaining(static_cast<int32>(Info.shipsRemaining));
			CmdrPS->SetHitsScored(static_cast<int32>(Info.hitsScored));
			CmdrPS->SetShotsFired(static_cast<int32>(Info.shotsFired));
			CmdrPS->SetCommanderReady(Info.ready);
			CmdrPS->SetFleetCommitted(Info.placementDone);
			CmdrPS->SetCommanderEliminated(Info.eliminated);
		}

		if (Info.occupied)
		{
			FBattleshipPeerDescriptor Desc;
			Desc.PeerSlot = SlotIdx;
			Desc.PeerHashId = static_cast<int32>(Info.peerId);
			Desc.Callsign = UTF8_TO_TCHAR(Info.playerName);
			Desc.bIsBot = Info.isBot;
			Desc.bReady = Info.ready;
			Desc.bFleetCommitted = Info.placementDone;
			Desc.bEliminated = Info.eliminated;
			Desc.ShipsRemaining = static_cast<int32>(Info.shipsRemaining);
			Desc.HitsScored = static_cast<int32>(Info.hitsScored);
			Desc.ShotsFired = static_cast<int32>(Info.shotsFired);
			Roster.Add(Desc);
		}
	}

	MatchGameState->SetCommanderRoster(Roster);
}

int32 ABattleshipGameMode::FindInitialOpponentSlot(int32 InLocalSlot) const
{
	const Battleship::BattleshipGameLogic* GameLogic = ResolveActiveGameLogic();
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
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return;
	}

	if (!TacticalCamera)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = this;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		TacticalCamera = CurrentWorld->SpawnActor<ACameraActor>(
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

	if (APlayerController* PrimaryPC = UGameplayStatics::GetPlayerController(this, 0))
	{
		PrimaryPC->SetViewTargetWithBlend(TacticalCamera, 0.25f);
	}
}

void ABattleshipGameMode::RebuildBoardsForCurrentMode()
{
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return;
	}

	DestroySpawnedBoards();

	const Battleship::BattleshipGameLogic* GameLogic = ResolveActiveGameLogic();
	const int32 LocalSlot = ResolveLocalViewerSlot();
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

		SharedArenaBoard = CurrentWorld->SpawnActor<ABattleshipBoardActor>(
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

		OwnFleetBoard = CurrentWorld->SpawnActor<ABattleshipBoardActor>(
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

		TargetOpponentBoard = CurrentWorld->SpawnActor<ABattleshipBoardActor>(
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
	const Battleship::BattleshipGameLogic* GameLogic = ResolveActiveGameLogic();
	if (!GameLogic)
	{
		return;
	}

	const uint8 LocalSlot = static_cast<uint8>(FMath::Clamp(ResolveLocalViewerSlot(), 0, 7));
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
	const int32 LocalSlot = ResolveLocalViewerSlot();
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
			if (ABattleshipPlayerController* PrimaryPC = Cast<ABattleshipPlayerController>(UGameplayStatics::GetPlayerController(this, 0)))
			{
				PrimaryPC->SetSelectedTargetSlot(TargetSlot);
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
	const int32 LocalSlot = Subsystem ? Subsystem->GetLocalSlot() : ResolveLocalViewerSlot();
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
