#include "BattleshipP2PSubsystem.h"
#include "BattleshipModule.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

void UBattleshipP2PSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PeerNode = MakeUnique<Battleship::P2PPeerNode>();
	LastObservedPhase = PeerNode->GetGame().GetPhase();
	BindPeerCallbacks();
}

void UBattleshipP2PSubsystem::Deinitialize()
{
	if (PeerNode.IsValid())
	{
		PeerNode->SetShotEventCallback(nullptr);
		PeerNode->SetSoundCueCallback(nullptr);
		PeerNode->SetStatusCallback(nullptr);
		PeerNode->StopNode();
		PeerNode.Reset();
	}

	Super::Deinitialize();
}

void UBattleshipP2PSubsystem::BindPeerCallbacks()
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	PeerNode->SetShotEventCallback([this](const Battleship::ShotRecord& InRecord)
	{
		LastResolvedShot = InRecord;
		OnShotResolved.Broadcast(
			static_cast<int32>(InRecord.shooterSlot),
			static_cast<int32>(InRecord.targetSlot),
			InRecord.coord.x,
			InRecord.coord.y,
			static_cast<int32>(InRecord.outcome),
			static_cast<int32>(InRecord.sunkShipType));
		CheckAndBroadcastPhaseChange();
	});

	PeerNode->SetSoundCueCallback([this](Battleship::ESoundCue InCue)
	{
		OnSoundCueTriggered.Broadcast(static_cast<int32>(InCue));
	});

	PeerNode->SetStatusCallback([this](const std::string& InMessage)
	{
		LastStatusMessage = UTF8_TO_TCHAR(InMessage.c_str());
		UE_LOG(LogBattleship, Log, TEXT("[P2P] %s"), *LastStatusMessage);
	});
}

void UBattleshipP2PSubsystem::Tick(float DeltaTime)
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	PeerNode->PollNetwork(DeltaTime);
	CheckAndBroadcastPhaseChange();
}

TStatId UBattleshipP2PSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBattleshipP2PSubsystem, STATGROUP_Tickables);
}

bool UBattleshipP2PSubsystem::IsTickable() const
{
	return !IsTemplate() && PeerNode.IsValid();
}

ETickableTickType UBattleshipP2PSubsystem::GetTickableTickType() const
{
	return IsTemplate() ? ETickableTickType::Never : ETickableTickType::Conditional;
}

UWorld* UBattleshipP2PSubsystem::GetTickableGameObjectWorld() const
{
	const UGameInstance* GI = GetGameInstance();
	return GI ? GI->GetWorld() : nullptr;
}

void UBattleshipP2PSubsystem::CheckAndBroadcastPhaseChange()
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	const Battleship::EMatchPhase CurrentPhase = PeerNode->GetGame().GetPhase();
	if (CurrentPhase != LastObservedPhase)
	{
		const int32 OldPhaseIndex = static_cast<int32>(LastObservedPhase);
		const int32 NewPhaseIndex = static_cast<int32>(CurrentPhase);
		LastObservedPhase = CurrentPhase;
		OnMatchPhaseChanged.Broadcast(OldPhaseIndex, NewPhaseIndex);
	}
}

bool UBattleshipP2PSubsystem::HostMatch(int32 RuleModeIndex, int32 Port, const FString& PlayerName)
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	if (PeerNode->IsRunning())
	{
		PeerNode->StopNode();
	}

	const int32 ClampedMode = FMath::Clamp(RuleModeIndex, 0, 2);
	const uint16 BindPort = static_cast<uint16>(FMath::Clamp(Port, 1024, 65535));
	const std::string SafeName = PlayerName.IsEmpty() ? "Commander" : std::string(TCHAR_TO_UTF8(*PlayerName));

	if (!PeerNode->StartNode(BindPort, SafeName))
	{
		return false;
	}

	const Battleship::EMatchPhase PreviousPhase = LastObservedPhase;
	const Battleship::EGameRuleMode Mode = static_cast<Battleship::EGameRuleMode>(ClampedMode);
	PeerNode->HostNewLobby(Mode, "Naval Fleet Match");
	LastObservedPhase = PeerNode->GetGame().GetPhase();
	OnMatchPhaseChanged.Broadcast(static_cast<int32>(PreviousPhase), static_cast<int32>(LastObservedPhase));
	return true;
}

bool UBattleshipP2PSubsystem::JoinMatch(const FString& HostIp, int32 Port, const FString& PlayerName)
{
	if (!PeerNode.IsValid() || HostIp.IsEmpty())
	{
		return false;
	}

	const std::string SafeName = PlayerName.IsEmpty() ? "Commander" : std::string(TCHAR_TO_UTF8(*PlayerName));
	if (!PeerNode->IsRunning())
	{
		if (!PeerNode->StartNode(0, SafeName))
		{
			return false;
		}
	}

	const uint16 RemotePort = static_cast<uint16>(FMath::Clamp(Port, 1, 65535));
	const bool bJoined = PeerNode->JoinPeer(std::string(TCHAR_TO_UTF8(*HostIp)), RemotePort);
	CheckAndBroadcastPhaseChange();
	return bJoined;
}

void UBattleshipP2PSubsystem::ScanForSessions()
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	if (!PeerNode->IsRunning())
	{
		PeerNode->StartNode(0, "Commander");
	}

	PeerNode->BroadcastDiscoveryQuery();
}

TArray<FString> UBattleshipP2PSubsystem::GetDiscoveredSessions() const
{
	TArray<FString> Result;
	if (!PeerNode.IsValid())
	{
		return Result;
	}

	const std::vector<Battleship::DiscoveredSession>& Sessions = PeerNode->GetDiscoveredSessions();
	for (const Battleship::DiscoveredSession& Entry : Sessions)
	{
		const FString Title = UTF8_TO_TCHAR(Entry.sessionTitle.c_str());
		const FString Ip = UTF8_TO_TCHAR(Entry.hostIp.c_str());
		const FString ModeName = UTF8_TO_TCHAR(Battleship::GetRuleModeName(Entry.ruleMode));
		Result.Add(FString::Printf(TEXT("%s (%s:%d) [%d/%d] - %s"),
			*Title, *Ip, static_cast<int32>(Entry.hostPort),
			static_cast<int32>(Entry.currentPlayers), static_cast<int32>(Entry.maxPlayers),
			*ModeName));
	}

	return Result;
}

bool UBattleshipP2PSubsystem::JoinDiscoveredSession(int32 SessionIndex, const FString& PlayerName)
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	const std::vector<Battleship::DiscoveredSession>& Sessions = PeerNode->GetDiscoveredSessions();
	if (SessionIndex < 0 || SessionIndex >= static_cast<int32>(Sessions.size()))
	{
		return false;
	}

	const Battleship::DiscoveredSession& Target = Sessions[static_cast<size_t>(SessionIndex)];
	return JoinMatch(UTF8_TO_TCHAR(Target.hostIp.c_str()), static_cast<int32>(Target.hostPort), PlayerName);
}

bool UBattleshipP2PSubsystem::AddBot()
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	return PeerNode->AddBotOpponent();
}

bool UBattleshipP2PSubsystem::PlaceLocalShip(int32 ShipTypeIndex, int32 GridX, int32 GridY, bool bVertical)
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	if (ShipTypeIndex < 0 || ShipTypeIndex >= static_cast<int32>(Battleship::EShipType::Count))
	{
		return false;
	}

	const uint8 LocalSlot = PeerNode->GetLocalSlot();
	const Battleship::EShipType Type = static_cast<Battleship::EShipType>(ShipTypeIndex);
	const Battleship::EOrientation Orient = bVertical
		? Battleship::EOrientation::Vertical
		: Battleship::EOrientation::Horizontal;

	return PeerNode->GetGame().PlacePlayerShip(LocalSlot, Type, Battleship::GridCoord{GridX, GridY}, Orient);
}

void UBattleshipP2PSubsystem::ClearLocalFleet()
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	PeerNode->GetGame().ClearPlayerShips(PeerNode->GetLocalSlot());
}

bool UBattleshipP2PSubsystem::AutoPlaceLocalFleet()
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	const uint32 Seed = static_cast<uint32>(FPlatformTime::Cycles() ^ static_cast<uint32>(FMath::Rand()));
	return PeerNode->GetGame().AutoPlaceForPlayer(PeerNode->GetLocalSlot(), Seed);
}

bool UBattleshipP2PSubsystem::ConfirmFleetPlacement()
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	const bool bSubmitted = PeerNode->SubmitLocalFleetPlacement();
	CheckAndBroadcastPhaseChange();
	return bSubmitted;
}

bool UBattleshipP2PSubsystem::FireAtCell(int32 TargetSlot, int32 GridX, int32 GridY)
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	if (TargetSlot < 0 || TargetSlot >= Battleship::MAX_PLAYERS)
	{
		return false;
	}

	const bool bSent = PeerNode->SendFireShot(static_cast<uint8>(TargetSlot), Battleship::GridCoord{GridX, GridY});
	CheckAndBroadcastPhaseChange();
	return bSent;
}

void UBattleshipP2PSubsystem::SendChatMessage(const FString& Message)
{
	if (!PeerNode.IsValid() || Message.IsEmpty())
	{
		return;
	}

	PeerNode->SendChat(std::string(TCHAR_TO_UTF8(*Message)));
}

void UBattleshipP2PSubsystem::SetLocalPlayerReady(bool bReady)
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	PeerNode->SetLocalReady(bReady);
	CheckAndBroadcastPhaseChange();
}

void UBattleshipP2PSubsystem::ToggleLocalReady()
{
	if (!PeerNode.IsValid())
	{
		return;
	}

	const uint8 LocalSlot = PeerNode->GetLocalSlot();
	const bool bCurrentlyReady = PeerNode->GetGame().GetPlayer(LocalSlot).ready;
	PeerNode->SetLocalReady(!bCurrentlyReady);
	CheckAndBroadcastPhaseChange();
}

bool UBattleshipP2PSubsystem::RequestStartMatch()
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	const bool bStarted = PeerNode->RequestStartMatch();
	CheckAndBroadcastPhaseChange();
	return bStarted;
}

int32 UBattleshipP2PSubsystem::GetLocalSlot() const
{
	return PeerNode.IsValid() ? static_cast<int32>(PeerNode->GetLocalSlot()) : 0;
}

int32 UBattleshipP2PSubsystem::GetActiveTurnSlot() const
{
	return PeerNode.IsValid() ? static_cast<int32>(PeerNode->GetGame().GetActiveTurnSlot()) : 0;
}

int32 UBattleshipP2PSubsystem::GetShotsRemainingInTurn() const
{
	return PeerNode.IsValid() ? PeerNode->GetGame().GetShotsRemainingInTurn() : 0;
}

int32 UBattleshipP2PSubsystem::GetWinnerSlot() const
{
	return PeerNode.IsValid() ? PeerNode->GetGame().GetWinnerSlot() : -1;
}

int32 UBattleshipP2PSubsystem::GetMatchPhaseIndex() const
{
	return PeerNode.IsValid() ? static_cast<int32>(PeerNode->GetGame().GetPhase()) : 0;
}

int32 UBattleshipP2PSubsystem::GetRuleModeIndex() const
{
	return PeerNode.IsValid() ? static_cast<int32>(PeerNode->GetGame().GetRuleMode()) : 0;
}

bool UBattleshipP2PSubsystem::IsLocalPlayersTurn() const
{
	if (!PeerNode.IsValid())
	{
		return false;
	}

	const Battleship::BattleshipGameLogic& Game = PeerNode->GetGame();
	return Game.GetPhase() == Battleship::EMatchPhase::Battle
		&& Game.GetActiveTurnSlot() == PeerNode->GetLocalSlot();
}

bool UBattleshipP2PSubsystem::IsNodeRunning() const
{
	return PeerNode.IsValid() && PeerNode->IsRunning();
}

Battleship::BattleshipGameLogic* UBattleshipP2PSubsystem::GetGameLogic() const
{
	return PeerNode.IsValid() ? &PeerNode->GetGame() : nullptr;
}
