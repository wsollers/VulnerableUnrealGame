#include "BattleshipP2PSubsystem.h"
#include "BattleshipModule.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ByteSwap.h"
#include "Misc/Crc.h"

namespace
{
	constexpr uint32 MeshPacketMagic = 0x42535032u;
	constexpr int32 DiscoveryUdpPort = 27770;
	constexpr int32 DefaultMeshPortMin = 27777;
	constexpr int32 DefaultMeshPortMax = 27788;
	constexpr int32 MeshHeaderSizeBytes = 16;
	constexpr double PeerSilenceTimeoutSeconds = 8.0;
	constexpr double SessionExpirySeconds = 12.0;
}

void UBattleshipP2PSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	GameLogic = MakeUnique<Battleship::BattleshipGameLogic>();
	LocalPeerId = GenerateLocalPeerIdentifier();
	LastObservedPhase = GameLogic->GetPhase();
}

void UBattleshipP2PSubsystem::Deinitialize()
{
	ShutdownMeshSockets();
	GameLogic.Reset();

	Super::Deinitialize();
}

void UBattleshipP2PSubsystem::Tick(float DeltaTime)
{
	if (!GameLogic.IsValid() || !bMeshRunning)
	{
		return;
	}

	PollDiscoverySocket();
	PollUdpMeshSocket();

	const double CurrentSeconds = FPlatformTime::Seconds();

	KeepaliveTimer += DeltaTime;
	if (KeepaliveTimer >= 1.5f)
	{
		KeepaliveTimer = 0.0f;
		BroadcastPacketToMesh(EMeshPacketOp::KeepalivePing, nullptr, 0);
		PruneTimedOutPeers(CurrentSeconds);
	}

	BeaconBroadcastTimer += DeltaTime;
	if (BeaconBroadcastTimer >= 2.0f)
	{
		BeaconBroadcastTimer = 0.0f;
		if (IsLobbyLeader() && GameLogic->GetOccupiedPlayerCount() > 0)
		{
			ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
			if (SocketSub != nullptr)
			{
				TSharedRef<FInternetAddr> BroadcastAddr = SocketSub->CreateInternetAddr();
				BroadcastAddr->SetBroadcastAddress();
				BroadcastAddr->SetPort(DiscoveryUdpPort);
				SendLanDiscoveryBeacon(*BroadcastAddr);
			}
		}
	}

	ProcessBotTurnStep(DeltaTime);
	CheckAndBroadcastPhaseChange();
}

TStatId UBattleshipP2PSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBattleshipP2PSubsystem, STATGROUP_Tickables);
}

bool UBattleshipP2PSubsystem::IsTickable() const
{
	return !IsTemplate() && GameLogic.IsValid();
}

ETickableTickType UBattleshipP2PSubsystem::GetTickableTickType() const
{
	return IsTemplate() ? ETickableTickType::Never : ETickableTickType::Conditional;
}

UWorld* UBattleshipP2PSubsystem::GetTickableGameObjectWorld() const
{
	const UGameInstance* GameInst = GetGameInstance();
	return GameInst ? GameInst->GetWorld() : nullptr;
}

uint32 UBattleshipP2PSubsystem::GenerateLocalPeerIdentifier() const
{
	const uint64 CycleSeed = FPlatformTime::Cycles64();
	const uint32 ProcPart = FPlatformProcess::GetCurrentProcessId();
	uint32 Combined = FCrc::MemCrc32(&CycleSeed, sizeof(CycleSeed), ProcPart);
	if (Combined == 0)
	{
		Combined = 0xA53C9E11u;
	}
	return Combined;
}

void UBattleshipP2PSubsystem::UpdateStatusMessage(const FString& InMessage)
{
	LastStatusMessage = InMessage;
	UE_LOG(LogBattleship, Log, TEXT("[MeshP2P] %s"), *LastStatusMessage);
}

void UBattleshipP2PSubsystem::CheckAndBroadcastPhaseChange()
{
	if (!GameLogic.IsValid())
	{
		return;
	}

	const Battleship::EMatchPhase CurrentPhase = GameLogic->GetPhase();
	if (CurrentPhase != LastObservedPhase)
	{
		const int32 OldPhaseIndex = static_cast<int32>(LastObservedPhase);
		const int32 NewPhaseIndex = static_cast<int32>(CurrentPhase);
		LastObservedPhase = CurrentPhase;
		OnMatchPhaseChanged.Broadcast(OldPhaseIndex, NewPhaseIndex);
	}
}

bool UBattleshipP2PSubsystem::StartMeshSockets(int32 PreferredPort, const FString& PlayerCallsign)
{
	ShutdownMeshSockets();

	LocalCallsign = PlayerCallsign.IsEmpty() ? TEXT("Commander") : PlayerCallsign;
	if (LocalPeerId == 0)
	{
		LocalPeerId = GenerateLocalPeerIdentifier();
	}

	TArray<int32> CandidatePorts;
	if (PreferredPort > 0)
	{
		CandidatePorts.Add(FMath::Clamp(PreferredPort, 1024, 65535));
	}
	for (int32 PortCursor = DefaultMeshPortMin; PortCursor <= DefaultMeshPortMax; ++PortCursor)
	{
		CandidatePorts.AddUnique(PortCursor);
	}
	CandidatePorts.Add(0);

	for (int32 CandidatePort : CandidatePorts)
	{
		const FIPv4Endpoint BindEndpoint(FIPv4Address::Any, static_cast<uint16>(CandidatePort));
		UdpSocket = FUdpSocketBuilder(TEXT("BattleshipMeshUdp"))
			.AsNonBlocking()
			.AsReusable()
			.WithBroadcast()
			.BoundToEndpoint(BindEndpoint)
			.WithReceiveBufferSize(262144)
			.WithSendBufferSize(262144)
			.Build();

		if (UdpSocket != nullptr)
		{
			BoundListenPort = UdpSocket->GetPortNo();
			if (BoundListenPort <= 0 && CandidatePort > 0)
			{
				BoundListenPort = CandidatePort;
			}
			break;
		}
	}

	if (UdpSocket == nullptr)
	{
		UpdateStatusMessage(TEXT("Unable to bind native UE5 mesh UDP socket."));
		return false;
	}

	const FIPv4Endpoint DiscoveryEndpoint(FIPv4Address::Any, static_cast<uint16>(DiscoveryUdpPort));
	DiscoverySocket = FUdpSocketBuilder(TEXT("BattleshipLanDiscoveryUdp"))
		.AsNonBlocking()
		.AsReusable()
		.WithBroadcast()
		.BoundToEndpoint(DiscoveryEndpoint)
		.WithReceiveBufferSize(65536)
		.WithSendBufferSize(65536)
		.Build();

	bMeshRunning = true;
	KeepaliveTimer = 0.0f;
	BeaconBroadcastTimer = 0.0f;
	BotTurnTimer = 0.0f;
	return true;
}

void UBattleshipP2PSubsystem::ShutdownMeshSockets()
{
	if (bMeshRunning && UdpSocket != nullptr)
	{
		BroadcastPacketToMesh(EMeshPacketOp::PeerLeaveNotice, nullptr, 0);
	}

	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	if (UdpSocket != nullptr)
	{
		UdpSocket->Close();
		if (SocketSub != nullptr)
		{
			SocketSub->DestroySocket(UdpSocket);
		}
		UdpSocket = nullptr;
	}

	if (DiscoverySocket != nullptr)
	{
		DiscoverySocket->Close();
		if (SocketSub != nullptr)
		{
			SocketSub->DestroySocket(DiscoverySocket);
		}
		DiscoverySocket = nullptr;
	}

	MeshPeers.Empty();
	bMeshRunning = false;
	BoundListenPort = 0;
}

bool UBattleshipP2PSubsystem::HostMatch(int32 RuleModeIndex, int32 Port, const FString& PlayerName)
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	const int32 ClampedMode = FMath::Clamp(RuleModeIndex, 0, 2);
	const int32 RequestedPort = FMath::Clamp(Port, 1024, 65535);
	const FString ResolvedCallsign = PlayerName.IsEmpty() ? TEXT("Commander") : PlayerName;

	if (!StartMeshSockets(RequestedPort, ResolvedCallsign))
	{
		return false;
	}

	const Battleship::EMatchPhase PreviousPhase = LastObservedPhase;
	const Battleship::EGameRuleMode SelectedMode = static_cast<Battleship::EGameRuleMode>(ClampedMode);
	ActiveSessionTitle = FString::Printf(TEXT("%s's Fleet"), *LocalCallsign);

	MeshPeers.Empty();
	GameLogic->ResetMatch(SelectedMode);
	LocalSlotIndex = 0;

	const FTCHARToUTF8 CallsignUtf8(*LocalCallsign);
	GameLogic->AddOrUpdatePlayer(LocalSlotIndex, LocalPeerId, CallsignUtf8.Get(), false);
	GameLogic->SetPlayerReady(LocalSlotIndex, true);

	LastObservedPhase = GameLogic->GetPhase();
	OnMatchPhaseChanged.Broadcast(static_cast<int32>(PreviousPhase), static_cast<int32>(LastObservedPhase));
	OnMeshRosterChanged.Broadcast(GameLogic->GetOccupiedPlayerCount());
	UpdateStatusMessage(FString::Printf(TEXT("Hosting P2P naval lobby on UDP port %d"), BoundListenPort));
	return true;
}

bool UBattleshipP2PSubsystem::JoinMatch(const FString& HostIp, int32 Port, const FString& PlayerName)
{
	if (!GameLogic.IsValid() || HostIp.IsEmpty())
	{
		return false;
	}

	const FString ResolvedCallsign = PlayerName.IsEmpty() ? TEXT("Commander") : PlayerName;
	if (!bMeshRunning)
	{
		if (!StartMeshSockets(0, ResolvedCallsign))
		{
			return false;
		}
	}
	else
	{
		LocalCallsign = ResolvedCallsign;
	}

	FIPv4Address RemoteAddress = FIPv4Address::InternalLoopback;
	if (!HostIp.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
	{
		if (!FIPv4Address::Parse(HostIp, RemoteAddress))
		{
			ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
			if (SocketSub == nullptr)
			{
				return false;
			}
			TSharedRef<FInternetAddr> ParsedAddr = SocketSub->CreateInternetAddr();
			bool bAddressOk = false;
			ParsedAddr->SetIp(*HostIp, bAddressOk);
			if (!bAddressOk)
			{
				return false;
			}
			uint32 HostOrderIp = 0;
			ParsedAddr->GetIp(HostOrderIp);
			RemoteAddress = FIPv4Address(HostOrderIp);
		}
	}

	const uint16 RemotePort = static_cast<uint16>(FMath::Clamp(Port, 1, 65535));
	const FIPv4Endpoint TargetEndpoint(RemoteAddress, RemotePort);

	FBufferArchive JoinPayload;
	uint8 CapOptionBlock[6] = { 0x01, 0x04, 0x07, 0x00, 0x00, 0x00 };
	uint16 OptionLen = sizeof(CapOptionBlock);
	JoinPayload << OptionLen;
	JoinPayload.Serialize(CapOptionBlock, sizeof(CapOptionBlock));

	const FTCHARToUTF8 CallsignUtf8(*LocalCallsign);
	const int32 CallsignBytesWithNull = CallsignUtf8.Length() + 1;
	JoinPayload.Serialize(const_cast<ANSICHAR*>(CallsignUtf8.Get()), CallsignBytesWithNull);

	SendPacketToEndpoint(EMeshPacketOp::JoinRequest, JoinPayload.GetData(), JoinPayload.Num(), TargetEndpoint);
	UpdateStatusMessage(FString::Printf(TEXT("Sent P2P join request to %s"), *TargetEndpoint.ToString()));
	CheckAndBroadcastPhaseChange();
	return true;
}

void UBattleshipP2PSubsystem::ScanForSessions()
{
	if (!GameLogic.IsValid())
	{
		return;
	}

	if (!bMeshRunning)
	{
		if (!StartMeshSockets(0, LocalCallsign))
		{
			return;
		}
	}

	LastDiscoveryQuerySentSeconds = FPlatformTime::Seconds();

	FBufferArchive QueryPayload;
	uint16 RequesterPort = static_cast<uint16>(FMath::Clamp(BoundListenPort, 0, 65535));
	QueryPayload << RequesterPort;

	const FIPv4Endpoint BroadcastEndpoint(FIPv4Address::LanBroadcast, static_cast<uint16>(DiscoveryUdpPort));
	SendPacketToEndpoint(EMeshPacketOp::DiscoveryQuery, QueryPayload.GetData(), QueryPayload.Num(), BroadcastEndpoint);

	for (int32 ScanPort = DefaultMeshPortMin; ScanPort <= DefaultMeshPortMax; ++ScanPort)
	{
		if (ScanPort == BoundListenPort)
		{
			continue;
		}
		const FIPv4Endpoint LoopbackTarget(FIPv4Address::InternalLoopback, static_cast<uint16>(ScanPort));
		SendPacketToEndpoint(EMeshPacketOp::DiscoveryQuery, QueryPayload.GetData(), QueryPayload.Num(), LoopbackTarget);
	}
}

TArray<FString> UBattleshipP2PSubsystem::GetDiscoveredSessions() const
{
	TArray<FString> Result;
	FScopeLock ScopeLock(&SessionListMutex);

	for (const FLanBeaconSessionRecord& Entry : DiscoveredSessions)
	{
		const FString ModeLabel = UTF8_TO_TCHAR(Battleship::GetRuleModeName(Entry.RuleMode));
		Result.Add(FString::Printf(TEXT("%s (%s) [%d/%d] - %s"),
			*Entry.SessionTitle,
			*Entry.HostEndpoint.ToString(),
			static_cast<int32>(Entry.CurrentPlayers),
			static_cast<int32>(Entry.MaxPlayers),
			*ModeLabel));
	}

	return Result;
}

TArray<FBattleshipLanSessionEntry> UBattleshipP2PSubsystem::GetLanSessionEntries() const
{
	TArray<FBattleshipLanSessionEntry> Entries;
	FScopeLock ScopeLock(&SessionListMutex);

	for (int32 Index = 0; Index < DiscoveredSessions.Num(); ++Index)
	{
		const FLanBeaconSessionRecord& Src = DiscoveredSessions[Index];
		FBattleshipLanSessionEntry Item;
		Item.SearchResultIndex = Index;
		Item.HostCallsign = Src.SessionTitle;
		Item.EndpointString = Src.HostEndpoint.ToString();
		Item.RuleVariant = static_cast<EBattleshipRuleVariant>(FMath::Clamp(static_cast<int32>(Src.RuleMode), 0, 2));
		Item.CurrentPlayers = static_cast<int32>(Src.CurrentPlayers);
		Item.MaxPlayers = static_cast<int32>(Src.MaxPlayers);
		Item.PingMs = Src.EstimatedPingMs;
		Entries.Add(Item);
	}

	return Entries;
}

TArray<FBattleshipPeerDescriptor> UBattleshipP2PSubsystem::GetPeerDescriptors() const
{
	TArray<FBattleshipPeerDescriptor> Result;
	if (!GameLogic.IsValid())
	{
		return Result;
	}

	for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
	{
		const Battleship::PlayerSlotInfo& Info = GameLogic->GetPlayer(static_cast<uint8>(Slot));
		if (!Info.occupied)
		{
			continue;
		}

		FBattleshipPeerDescriptor Desc;
		Desc.PeerSlot = Slot;
		Desc.PeerHashId = static_cast<int32>(Info.peerId);
		Desc.Callsign = UTF8_TO_TCHAR(Info.playerName);
		Desc.bIsBot = Info.isBot;
		Desc.bReady = Info.ready;
		Desc.bFleetCommitted = Info.placementDone;
		Desc.bEliminated = Info.eliminated;
		Desc.ShipsRemaining = static_cast<int32>(Info.shipsRemaining);
		Desc.HitsScored = static_cast<int32>(Info.hitsScored);
		Desc.ShotsFired = static_cast<int32>(Info.shotsFired);

		if (Slot == static_cast<int32>(LocalSlotIndex))
		{
			Desc.EndpointAddress = TEXT("127.0.0.1");
			Desc.ListenPort = BoundListenPort;
		}
		else if (const FMeshPeerEntry* MeshEntry = MeshPeers.Find(Info.peerId))
		{
			Desc.EndpointAddress = MeshEntry->Endpoint.Address.ToString();
			Desc.ListenPort = static_cast<int32>(MeshEntry->Endpoint.Port);
		}

		Result.Add(Desc);
	}

	return Result;
}

bool UBattleshipP2PSubsystem::JoinDiscoveredSession(int32 SessionIndex, const FString& PlayerName)
{
	FIPv4Endpoint TargetEndpoint;
	{
		FScopeLock ScopeLock(&SessionListMutex);
		if (SessionIndex < 0 || SessionIndex >= DiscoveredSessions.Num())
		{
			return false;
		}
		TargetEndpoint = DiscoveredSessions[SessionIndex].HostEndpoint;
	}

	return JoinMatch(TargetEndpoint.Address.ToString(), static_cast<int32>(TargetEndpoint.Port), PlayerName);
}

bool UBattleshipP2PSubsystem::AddBot()
{
	if (!GameLogic.IsValid() || !IsLobbyLeader() || GameLogic->GetPhase() != Battleship::EMatchPhase::Lobby)
	{
		return false;
	}

	const int32 NextBotNumber = GameLogic->GetOccupiedPlayerCount() + 1;
	const FString BotLabel = FString::Printf(TEXT("AdmiralBot_%d"), NextBotNumber);
	const FTCHARToUTF8 BotUtf8(*BotLabel);
	const uint32 BotPeerId = 0xB0700000u | static_cast<uint32>(NextBotNumber);

	const int32 AssignedSlot = GameLogic->AssignNextFreeSlot(BotPeerId, BotUtf8.Get(), true);
	if (AssignedSlot < 0)
	{
		return false;
	}

	GameLogic->SetPlayerReady(static_cast<uint8>(AssignedSlot), true);
	BroadcastPeerRosterSync();
	OnMeshRosterChanged.Broadcast(GameLogic->GetOccupiedPlayerCount());
	return true;
}

void UBattleshipP2PSubsystem::SetRuleVariantAndBroadcast(EBattleshipRuleVariant NewVariant)
{
	if (!GameLogic.IsValid() || !IsLobbyLeader() || GameLogic->GetPhase() != Battleship::EMatchPhase::Lobby)
	{
		return;
	}

	const int32 Clamped = FMath::Clamp(static_cast<int32>(NewVariant), 0, 2);
	GameLogic->SetRuleMode(static_cast<Battleship::EGameRuleMode>(Clamped));
	BroadcastPeerRosterSync();
}

bool UBattleshipP2PSubsystem::PlaceLocalShip(int32 ShipTypeIndex, int32 GridX, int32 GridY, bool bVertical)
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	if (ShipTypeIndex < 0 || ShipTypeIndex >= static_cast<int32>(Battleship::EShipType::Count))
	{
		return false;
	}

	const Battleship::EShipType VesselType = static_cast<Battleship::EShipType>(ShipTypeIndex);
	const Battleship::EOrientation Orientation = bVertical
		? Battleship::EOrientation::Vertical
		: Battleship::EOrientation::Horizontal;

	return GameLogic->PlacePlayerShip(LocalSlotIndex, VesselType, Battleship::GridCoord{ GridX, GridY }, Orientation);
}

void UBattleshipP2PSubsystem::ClearLocalFleet()
{
	if (GameLogic.IsValid())
	{
		GameLogic->ClearPlayerShips(LocalSlotIndex);
	}
}

bool UBattleshipP2PSubsystem::AutoPlaceLocalFleet()
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	const uint32 PlacementSeed = static_cast<uint32>(FPlatformTime::Cycles() ^ static_cast<uint32>(FMath::Rand()));
	return GameLogic->AutoPlaceForPlayer(LocalSlotIndex, PlacementSeed);
}

bool UBattleshipP2PSubsystem::ConfirmFleetPlacement()
{
	if (!GameLogic.IsValid() || GameLogic->GetPhase() != Battleship::EMatchPhase::Placement)
	{
		return false;
	}

	if (!GameLogic->MarkPlacementComplete(LocalSlotIndex))
	{
		return false;
	}

	BroadcastCommittedFleetForSlot(LocalSlotIndex);

	if (IsLobbyLeader() && GameLogic->AreAllPlacementsComplete())
	{
		if (GameLogic->TryBeginBattlePhase())
		{
			BotTurnTimer = 0.0f;
			FBufferArchive BattleWriter;
			uint8 FirstTurnSlot = GameLogic->GetActiveTurnSlot();
			int32 InitialShots = GameLogic->GetShotsRemainingInTurn();
			BattleWriter << FirstTurnSlot;
			BattleWriter << InitialShots;
			BroadcastPacketToMesh(EMeshPacketOp::BeginBattle, BattleWriter.GetData(), BattleWriter.Num());
		}
	}

	CheckAndBroadcastPhaseChange();
	return true;
}

bool UBattleshipP2PSubsystem::FireAtCell(int32 TargetSlot, int32 GridX, int32 GridY)
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	if (TargetSlot < 0 || TargetSlot >= Battleship::MAX_PLAYERS)
	{
		return false;
	}

	const Battleship::GridCoord TargetCoord{ GridX, GridY };
	if (!GameLogic->CanPlayerFire(LocalSlotIndex, static_cast<uint8>(TargetSlot), TargetCoord))
	{
		return false;
	}

	OnSoundCueTriggered.Broadcast(static_cast<int32>(Battleship::ESoundCue::CannonFire));

	if (IsLobbyLeader())
	{
		const bool bResolved = ExecuteAuthoritativeShotAndBroadcast(LocalSlotIndex, static_cast<uint8>(TargetSlot), TargetCoord);
		CheckAndBroadcastPhaseChange();
		return bResolved;
	}

	FBufferArchive FireRequest;
	uint8 Shooter = LocalSlotIndex;
	uint8 Target = static_cast<uint8>(TargetSlot);
	int32 CoordX = GridX;
	int32 CoordY = GridY;
	FireRequest << Shooter;
	FireRequest << Target;
	FireRequest << CoordX;
	FireRequest << CoordY;

	BroadcastPacketToMesh(EMeshPacketOp::SalvoFireRequest, FireRequest.GetData(), FireRequest.Num());
	CheckAndBroadcastPhaseChange();
	return true;
}

void UBattleshipP2PSubsystem::SendChatMessage(const FString& Message)
{
	if (!GameLogic.IsValid() || Message.IsEmpty())
	{
		return;
	}

	const FTCHARToUTF8 SenderUtf8(*LocalCallsign);
	const FTCHARToUTF8 TextUtf8(*Message);
	GameLogic->AddChatMessage(LocalSlotIndex, SenderUtf8.Get(), TextUtf8.Get());

	FBufferArchive ChatWriter;
	uint8 SlotByte = LocalSlotIndex;
	FString SenderCopy = LocalCallsign;
	FString TextCopy = Message.Left(256);
	ChatWriter << SlotByte;
	ChatWriter << SenderCopy;
	ChatWriter << TextCopy;

	BroadcastPacketToMesh(EMeshPacketOp::ChatLineSync, ChatWriter.GetData(), ChatWriter.Num());
}

void UBattleshipP2PSubsystem::SetLocalPlayerReady(bool bReady)
{
	if (!GameLogic.IsValid())
	{
		return;
	}

	GameLogic->SetPlayerReady(LocalSlotIndex, bReady);

	FBufferArchive ReadyWriter;
	uint8 SlotByte = LocalSlotIndex;
	uint8 ReadyFlag = bReady ? 1 : 0;
	uint8 ModeByte = static_cast<uint8>(GameLogic->GetRuleMode());
	ReadyWriter << SlotByte;
	ReadyWriter << ReadyFlag;
	ReadyWriter << ModeByte;

	BroadcastPacketToMesh(EMeshPacketOp::LobbyReadyState, ReadyWriter.GetData(), ReadyWriter.Num());
	if (IsLobbyLeader())
	{
		BroadcastPeerRosterSync();
	}
	CheckAndBroadcastPhaseChange();
}

void UBattleshipP2PSubsystem::ToggleLocalReady()
{
	if (!GameLogic.IsValid())
	{
		return;
	}

	const bool bCurrentlyReady = GameLogic->GetPlayer(LocalSlotIndex).ready;
	SetLocalPlayerReady(!bCurrentlyReady);
}

bool UBattleshipP2PSubsystem::RequestStartMatch()
{
	if (!GameLogic.IsValid() || !IsLobbyLeader() || !GameLogic->CanStartMatch())
	{
		return false;
	}

	if (!GameLogic->StartPlacementPhase())
	{
		return false;
	}

	FBufferArchive PlacementStartWriter;
	uint8 ModeByte = static_cast<uint8>(GameLogic->GetRuleMode());
	int32 SharedDimension = GameLogic->GetSharedBoard().GetWidth();
	PlacementStartWriter << ModeByte;
	PlacementStartWriter << SharedDimension;
	BroadcastPacketToMesh(EMeshPacketOp::BeginPlacement, PlacementStartWriter.GetData(), PlacementStartWriter.Num());

	for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
	{
		const Battleship::PlayerSlotInfo& SlotPlayer = GameLogic->GetPlayer(static_cast<uint8>(Slot));
		if (SlotPlayer.occupied && SlotPlayer.isBot && SlotPlayer.placementDone)
		{
			BroadcastCommittedFleetForSlot(static_cast<uint8>(Slot));
		}
	}

	CheckAndBroadcastPhaseChange();
	return true;
}

bool UBattleshipP2PSubsystem::IsLobbyLeader() const
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	if (MeshPeers.Num() == 0)
	{
		return true;
	}

	for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
	{
		const Battleship::PlayerSlotInfo& SlotInfo = GameLogic->GetPlayer(static_cast<uint8>(Slot));
		if (SlotInfo.occupied && !SlotInfo.isBot && SlotInfo.connected)
		{
			return Slot == static_cast<int32>(LocalSlotIndex);
		}
	}

	return true;
}

int32 UBattleshipP2PSubsystem::GetLocalSlot() const
{
	return static_cast<int32>(LocalSlotIndex);
}

int32 UBattleshipP2PSubsystem::GetActiveTurnSlot() const
{
	return GameLogic.IsValid() ? static_cast<int32>(GameLogic->GetActiveTurnSlot()) : 0;
}

int32 UBattleshipP2PSubsystem::GetShotsRemainingInTurn() const
{
	return GameLogic.IsValid() ? GameLogic->GetShotsRemainingInTurn() : 0;
}

int32 UBattleshipP2PSubsystem::GetWinnerSlot() const
{
	return GameLogic.IsValid() ? GameLogic->GetWinnerSlot() : -1;
}

int32 UBattleshipP2PSubsystem::GetMatchPhaseIndex() const
{
	return GameLogic.IsValid() ? static_cast<int32>(GameLogic->GetPhase()) : 0;
}

int32 UBattleshipP2PSubsystem::GetRuleModeIndex() const
{
	return GameLogic.IsValid() ? static_cast<int32>(GameLogic->GetRuleMode()) : 0;
}

bool UBattleshipP2PSubsystem::IsLocalPlayersTurn() const
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	return GameLogic->GetPhase() == Battleship::EMatchPhase::Battle
		&& GameLogic->GetActiveTurnSlot() == LocalSlotIndex;
}

bool UBattleshipP2PSubsystem::IsNodeRunning() const
{
	return bMeshRunning && UdpSocket != nullptr;
}

bool UBattleshipP2PSubsystem::MatchMeshPacketMagic(const uint8* Data, int32 BytesRead, uint32 ExpectedMagic) const
{
	if (Data != nullptr && BytesRead >= static_cast<int32>(sizeof(uint32)))
	{
		uint32 MagicWord = 0;
		FMemory::Memcpy(&MagicWord, Data, sizeof(uint32));
		MagicWord = INTEL_ORDER32(MagicWord);
		return MagicWord == ExpectedMagic;
	}

	return false;
}

void UBattleshipP2PSubsystem::SendLanDiscoveryBeacon(const FInternetAddr& TargetAddr)
{
	if (UdpSocket == nullptr || !GameLogic.IsValid())
	{
		return;
	}

	uint8 OutboundBeacon[64];
	FMemory::Memzero(OutboundBeacon, sizeof(OutboundBeacon));

	const uint32 WireMagic = INTEL_ORDER32(MeshPacketMagic);
	FMemory::Memcpy(OutboundBeacon, &WireMagic, sizeof(uint32));
	OutboundBeacon[4] = static_cast<uint8>(EMeshPacketOp::DiscoveryBeacon);
	OutboundBeacon[5] = LocalSlotIndex;

	const uint16 HostPort16 = static_cast<uint16>(FMath::Clamp(BoundListenPort, 0, 65535));
	FMemory::Memcpy(OutboundBeacon + 6, &HostPort16, sizeof(uint16));
	OutboundBeacon[8] = static_cast<uint8>(GameLogic->GetRuleMode());
	OutboundBeacon[9] = static_cast<uint8>(FMath::Clamp(GameLogic->GetOccupiedPlayerCount(), 1, Battleship::MAX_PLAYERS));
	OutboundBeacon[10] = static_cast<uint8>(Battleship::MAX_PLAYERS);
	OutboundBeacon[11] = static_cast<uint8>(GameLogic->GetPhase());

	const FTCHARToUTF8 TitleUtf8(*ActiveSessionTitle);
	ANSICHAR* BeaconTitleField = reinterpret_cast<ANSICHAR*>(OutboundBeacon + 16);
	FCStringAnsi::Strncpy(BeaconTitleField, TitleUtf8.Get(), 48);
	BeaconTitleField[47] = '\0';

	int32 BytesSent = 0;
	UdpSocket->SendTo(OutboundBeacon, sizeof(OutboundBeacon), BytesSent, TargetAddr);
}

bool UBattleshipP2PSubsystem::ParseLanBeaconPacket(const uint8* Data, int32 BytesRead, const FIPv4Endpoint& SenderEndpoint)
{
	constexpr int32 BeaconTitleOffset = 16;
	ANSICHAR TitleBuf[48];

	if (!MatchMeshPacketMagic(Data, BytesRead, MeshPacketMagic))
	{
		return false;
	}

	if (BytesRead < BeaconTitleOffset + static_cast<int32>(sizeof(TitleBuf)))
	{
		return false;
	}

	if (Data[4] != static_cast<uint8>(EMeshPacketOp::DiscoveryBeacon))
	{
		return false;
	}

	uint16 HostListenPort = 0;
	FMemory::Memcpy(&HostListenPort, Data + 6, sizeof(uint16));
	if (HostListenPort == 0)
	{
		HostListenPort = SenderEndpoint.Port;
	}

	if (SenderEndpoint.Address == FIPv4Address::InternalLoopback && static_cast<int32>(HostListenPort) == BoundListenPort)
	{
		return false;
	}

	const ANSICHAR* RawTitlePtr = reinterpret_cast<const ANSICHAR*>(Data + BeaconTitleOffset);
	FCStringAnsi::Strncpy(TitleBuf, RawTitlePtr, sizeof(TitleBuf));
	TitleBuf[sizeof(TitleBuf) - 1] = '\0';

	const FIPv4Endpoint ResolvedHost(SenderEndpoint.Address, HostListenPort);
	const double CurrentSeconds = FPlatformTime::Seconds();
	const int32 MeasuredRttMs = (LastDiscoveryQuerySentSeconds > 0.0)
		? FMath::Clamp(FMath::RoundToInt((CurrentSeconds - LastDiscoveryQuerySentSeconds) * 1000.0), 1, 999)
		: 5;

	FScopeLock ScopeLock(&SessionListMutex);
	DiscoveredSessions.RemoveAll([CurrentSeconds](const FLanBeaconSessionRecord& Existing)
	{
		return (CurrentSeconds - Existing.LastBeaconTime) > SessionExpirySeconds;
	});

	FLanBeaconSessionRecord* ExistingRecord = DiscoveredSessions.FindByPredicate([&ResolvedHost](const FLanBeaconSessionRecord& Item)
	{
		return Item.HostEndpoint == ResolvedHost;
	});

	if (ExistingRecord == nullptr)
	{
		ExistingRecord = &DiscoveredSessions.AddDefaulted_GetRef();
		ExistingRecord->HostEndpoint = ResolvedHost;
	}

	ExistingRecord->SessionTitle = UTF8_TO_TCHAR(TitleBuf);
	ExistingRecord->RuleMode = static_cast<Battleship::EGameRuleMode>(FMath::Clamp<int32>(Data[8], 0, 2));
	ExistingRecord->CurrentPlayers = FMath::Clamp<uint8>(Data[9], 1, Battleship::MAX_PLAYERS);
	ExistingRecord->MaxPlayers = FMath::Clamp<uint8>(Data[10], 2, Battleship::MAX_PLAYERS);
	ExistingRecord->Phase = static_cast<Battleship::EMatchPhase>(FMath::Clamp<int32>(Data[11], 0, 3));
	ExistingRecord->LastBeaconTime = CurrentSeconds;
	ExistingRecord->EstimatedPingMs = MeasuredRttMs;
	return true;
}

bool UBattleshipP2PSubsystem::ParsePeerCapabilityOptions(const uint8* OptionBytes, int32 OptionLen, int32 CurrentDepth)
{
	constexpr int32 MaxBundleDepth = 4;
	if (OptionBytes == nullptr || OptionLen < 0 || CurrentDepth < 0 || CurrentDepth >= MaxBundleDepth)
	{
		return false;
	}

	int32 Cursor = 0;
	while (Cursor < OptionLen)
	{
		if (Cursor + 2 > OptionLen)
		{
			return false;
		}

		const uint8 OptionTag = OptionBytes[Cursor];
		const int32 ValueLen = static_cast<int32>(OptionBytes[Cursor + 1]);
		if (Cursor + 2 + ValueLen > OptionLen)
		{
			return false;
		}

		const uint8* ValuePtr = OptionBytes + Cursor + 2;
		if (OptionTag == 0x01 && ValueLen == static_cast<int32>(sizeof(uint32)))
		{
			uint32 CapabilityWord = 0;
			FMemory::Memcpy(&CapabilityWord, ValuePtr, sizeof(uint32));
			DiscoveredCapabilityMask |= CapabilityWord;
		}
		else if (OptionTag == 0x7E)
		{
			if (!ParsePeerCapabilityOptions(ValuePtr, ValueLen, CurrentDepth + 1))
			{
				return false;
			}
		}

		Cursor += 2 + ValueLen;
	}

	return true;
}

void UBattleshipP2PSubsystem::HandlePeerJoinFrame(const uint8* Data, int32 BytesRead, const FIPv4Endpoint& SenderEndpoint)
{
	if (!IsLobbyLeader() || !GameLogic.IsValid() || GameLogic->GetPhase() != Battleship::EMatchPhase::Lobby)
	{
		return;
	}

	if (BytesRead < MeshHeaderSizeBytes + 3)
	{
		return;
	}

	uint16 JoinListenPort = 0;
	FMemory::Memcpy(&JoinListenPort, Data + 6, sizeof(uint16));
	if (JoinListenPort == 0)
	{
		JoinListenPort = SenderEndpoint.Port;
	}

	uint32 JoiningPeerId = 0;
	FMemory::Memcpy(&JoiningPeerId, Data + 8, sizeof(uint32));
	if (JoiningPeerId == 0 || JoiningPeerId == LocalPeerId)
	{
		return;
	}

	uint16 OptionBlockBytes = 0;
	FMemory::Memcpy(&OptionBlockBytes, Data + MeshHeaderSizeBytes, sizeof(uint16));
	const int32 OptionOffset = MeshHeaderSizeBytes + 2;
	const int32 CallsignOffset = OptionOffset + static_cast<int32>(OptionBlockBytes);
	if (CallsignOffset >= BytesRead)
	{
		return;
	}

	if (OptionBlockBytes > 0)
	{
		ParsePeerCapabilityOptions(Data + OptionOffset, static_cast<int32>(OptionBlockBytes), 0);
	}

	FMeshPeerEntry PeerEntry{};
	PeerEntry.PeerId = JoiningPeerId;
	PeerEntry.Endpoint = FIPv4Endpoint(SenderEndpoint.Address, JoinListenPort);
	PeerEntry.LastHeardSeconds = FPlatformTime::Seconds();
	PeerEntry.CapabilityFlags = DiscoveredCapabilityMask;
	PeerEntry.bConnected = true;

	const ANSICHAR* IncomingCallsignPtr = reinterpret_cast<const ANSICHAR*>(Data + CallsignOffset);
	FCStringAnsi::Strcpy(PeerEntry.RawCallsign, IncomingCallsignPtr);

	const int32 AssignedSlot = GameLogic->AssignNextFreeSlot(JoiningPeerId, PeerEntry.RawCallsign, false);
	if (AssignedSlot < 0)
	{
		return;
	}

	PeerEntry.SlotIndex = static_cast<uint8>(AssignedSlot);
	MeshPeers.Add(JoiningPeerId, PeerEntry);

	FBufferArchive AcceptWriter;
	uint8 AssignedSlotByte = static_cast<uint8>(AssignedSlot);
	uint8 RuleModeByte = static_cast<uint8>(GameLogic->GetRuleMode());
	uint8 PhaseByte = static_cast<uint8>(GameLogic->GetPhase());
	AcceptWriter << AssignedSlotByte;
	AcceptWriter << RuleModeByte;
	AcceptWriter << PhaseByte;
	AcceptWriter << ActiveSessionTitle;

	SendPacketToEndpoint(EMeshPacketOp::JoinAccepted, AcceptWriter.GetData(), AcceptWriter.Num(), PeerEntry.Endpoint);
	BroadcastPeerRosterSync();
	OnMeshRosterChanged.Broadcast(GameLogic->GetOccupiedPlayerCount());
}

uint16 UBattleshipP2PSubsystem::BuildOccupiedSlotMask() const
{
	if (!GameLogic.IsValid())
	{
		return 0;
	}

	uint16 Mask = 0;
	for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
	{
		if (GameLogic->GetPlayer(static_cast<uint8>(Slot)).occupied)
		{
			Mask |= static_cast<uint16>(1u << Slot);
		}
	}
	return Mask;
}

void UBattleshipP2PSubsystem::SendMeshKeepalivePong(uint32 PingSequence, const TSharedRef<FInternetAddr>& SenderAddr)
{
	if (UdpSocket == nullptr)
	{
		return;
	}

	uint8 PongTelemetryBlock[96];
	const uint32 WireMagic = INTEL_ORDER32(MeshPacketMagic);
	FMemory::Memcpy(PongTelemetryBlock, &WireMagic, sizeof(uint32));
	PongTelemetryBlock[4] = static_cast<uint8>(EMeshPacketOp::KeepalivePong);
	PongTelemetryBlock[5] = LocalSlotIndex;
	const uint16 OccupiedMask = BuildOccupiedSlotMask();
	FMemory::Memcpy(PongTelemetryBlock + 6, &OccupiedMask, sizeof(uint16));
	FMemory::Memcpy(PongTelemetryBlock + 8, &LocalPeerId, sizeof(uint32));
	FMemory::Memcpy(PongTelemetryBlock + 12, &PingSequence, sizeof(uint32));

	int32 BytesSent = 0;
	UdpSocket->SendTo(PongTelemetryBlock, sizeof(PongTelemetryBlock), BytesSent, *SenderAddr);
}

void UBattleshipP2PSubsystem::BuildOutboundHeader(FBufferArchive& OutWriter, EMeshPacketOp PacketOp)
{
	uint32 WireMagic = INTEL_ORDER32(MeshPacketMagic);
	uint8 OpByte = static_cast<uint8>(PacketOp);
	uint8 SlotByte = LocalSlotIndex;
	uint16 Port16 = static_cast<uint16>(FMath::Clamp(BoundListenPort, 0, 65535));
	uint32 PeerIdCopy = LocalPeerId;
	uint32 SeqNum = OutboundSequence++;

	OutWriter.Serialize(&WireMagic, sizeof(uint32));
	OutWriter << OpByte;
	OutWriter << SlotByte;
	OutWriter << Port16;
	OutWriter << PeerIdCopy;
	OutWriter << SeqNum;
}

void UBattleshipP2PSubsystem::SendPacketToEndpoint(EMeshPacketOp PacketOp, const uint8* PayloadData, int32 PayloadLen, const FIPv4Endpoint& TargetEndpoint)
{
	if (UdpSocket == nullptr)
	{
		return;
	}

	FBufferArchive PacketArchive;
	BuildOutboundHeader(PacketArchive, PacketOp);
	if (PayloadData != nullptr && PayloadLen > 0)
	{
		PacketArchive.Serialize(const_cast<uint8*>(PayloadData), PayloadLen);
	}

	TSharedRef<FInternetAddr> DestAddr = TargetEndpoint.ToInternetAddr();
	int32 BytesSent = 0;
	UdpSocket->SendTo(PacketArchive.GetData(), PacketArchive.Num(), BytesSent, *DestAddr);
}

void UBattleshipP2PSubsystem::BroadcastPacketToMesh(EMeshPacketOp PacketOp, const uint8* PayloadData, int32 PayloadLen)
{
	if (UdpSocket == nullptr || MeshPeers.Num() == 0)
	{
		return;
	}

	FBufferArchive PacketArchive;
	BuildOutboundHeader(PacketArchive, PacketOp);
	if (PayloadData != nullptr && PayloadLen > 0)
	{
		PacketArchive.Serialize(const_cast<uint8*>(PayloadData), PayloadLen);
	}

	for (const TPair<uint32, FMeshPeerEntry>& Pair : MeshPeers)
	{
		if (Pair.Value.bConnected)
		{
			TSharedRef<FInternetAddr> DestAddr = Pair.Value.Endpoint.ToInternetAddr();
			int32 BytesSent = 0;
			UdpSocket->SendTo(PacketArchive.GetData(), PacketArchive.Num(), BytesSent, *DestAddr);
		}
	}
}

void UBattleshipP2PSubsystem::BroadcastPeerRosterSync()
{
	if (!GameLogic.IsValid())
	{
		return;
	}

	TArray<uint8> RosterBuffer;
	FMemoryWriter Writer(RosterBuffer, true);

	uint8 RuleModeByte = static_cast<uint8>(GameLogic->GetRuleMode());
	uint8 PhaseByte = static_cast<uint8>(GameLogic->GetPhase());
	uint8 ActiveSlotByte = GameLogic->GetActiveTurnSlot();
	int32 ShotsRemaining = GameLogic->GetShotsRemainingInTurn();
	uint8 EntryCount = static_cast<uint8>(GameLogic->GetOccupiedPlayerCount());

	Writer << RuleModeByte;
	Writer << PhaseByte;
	Writer << ActiveSlotByte;
	Writer << ShotsRemaining;
	Writer << EntryCount;

	for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
	{
		const Battleship::PlayerSlotInfo& PlayerInfo = GameLogic->GetPlayer(static_cast<uint8>(Slot));
		if (!PlayerInfo.occupied)
		{
			continue;
		}

		uint8 SlotByte = static_cast<uint8>(Slot);
		uint32 PeerIdWord = PlayerInfo.peerId;
		uint8 BotByte = PlayerInfo.isBot ? 1 : 0;
		uint8 ReadyByte = PlayerInfo.ready ? 1 : 0;
		uint8 FleetByte = PlayerInfo.placementDone ? 1 : 0;
		FString NameStr = UTF8_TO_TCHAR(PlayerInfo.playerName);

		uint32 AddrValue = FIPv4Address::InternalLoopback.Value;
		uint16 ListenPort16 = static_cast<uint16>(FMath::Clamp(BoundListenPort, 0, 65535));
		if (Slot != static_cast<int32>(LocalSlotIndex))
		{
			if (PlayerInfo.isBot)
			{
				AddrValue = 0;
				ListenPort16 = 0;
			}
			else if (const FMeshPeerEntry* FoundPeer = MeshPeers.Find(PlayerInfo.peerId))
			{
				AddrValue = FoundPeer->Endpoint.Address.Value;
				ListenPort16 = FoundPeer->Endpoint.Port;
			}
		}

		Writer << SlotByte;
		Writer << PeerIdWord;
		Writer << BotByte;
		Writer << ReadyByte;
		Writer << FleetByte;
		Writer << AddrValue;
		Writer << ListenPort16;
		Writer << NameStr;
	}

	BroadcastPacketToMesh(EMeshPacketOp::PeerRosterSync, RosterBuffer.GetData(), RosterBuffer.Num());
}

void UBattleshipP2PSubsystem::ApplyPeerRosterSync(const uint8* PayloadData, int32 PayloadLen, const FIPv4Endpoint& SenderEndpoint)
{
	if (!GameLogic.IsValid() || PayloadData == nullptr || PayloadLen < 8)
	{
		return;
	}

	TArray<uint8> RawBytes(PayloadData, PayloadLen);
	FMemoryReader Reader(RawBytes, true);

	uint8 RuleModeByte = 0;
	uint8 PhaseByte = 0;
	uint8 ActiveSlotByte = 0;
	int32 ShotsRemaining = 1;
	uint8 EntryCount = 0;

	Reader << RuleModeByte;
	Reader << PhaseByte;
	Reader << ActiveSlotByte;
	Reader << ShotsRemaining;
	Reader << EntryCount;

	if (Reader.IsError() || EntryCount > Battleship::MAX_PLAYERS)
	{
		return;
	}

	GameLogic->SetRuleMode(static_cast<Battleship::EGameRuleMode>(FMath::Clamp<int32>(RuleModeByte, 0, 2)));

	bool SeenSlots[Battleship::MAX_PLAYERS] = {};
	const double NowSeconds = FPlatformTime::Seconds();

	for (uint8 Index = 0; Index < EntryCount; ++Index)
	{
		uint8 SlotByte = 0;
		uint32 PeerIdWord = 0;
		uint8 BotByte = 0;
		uint8 ReadyByte = 0;
		uint8 FleetByte = 0;
		uint32 AddrValue = 0;
		uint16 ListenPort16 = 0;
		FString NameStr;

		Reader << SlotByte;
		Reader << PeerIdWord;
		Reader << BotByte;
		Reader << ReadyByte;
		Reader << FleetByte;
		Reader << AddrValue;
		Reader << ListenPort16;
		Reader << NameStr;

		if (Reader.IsError() || SlotByte >= Battleship::MAX_PLAYERS)
		{
			return;
		}

		SeenSlots[SlotByte] = true;
		if (PeerIdWord == LocalPeerId && BotByte == 0)
		{
			LocalSlotIndex = SlotByte;
		}

		const FTCHARToUTF8 NameUtf8(*NameStr);
		GameLogic->AddOrUpdatePlayer(SlotByte, PeerIdWord, NameUtf8.Get(), BotByte != 0);
		GameLogic->SetPlayerReady(SlotByte, ReadyByte != 0);
		GameLogic->GetPlayerMutable(SlotByte).placementDone = (FleetByte != 0);

		if (BotByte == 0 && PeerIdWord != 0 && PeerIdWord != LocalPeerId && ListenPort16 > 0)
		{
			FIPv4Address PeerIp(AddrValue);
			if (PeerIp == FIPv4Address::InternalLoopback && !(SenderEndpoint.Address == FIPv4Address::InternalLoopback))
			{
				PeerIp = SenderEndpoint.Address;
			}

			FMeshPeerEntry& MeshEntry = MeshPeers.FindOrAdd(PeerIdWord);
			const bool bNewPeerLink = !MeshEntry.bConnected;
			MeshEntry.PeerId = PeerIdWord;
			MeshEntry.SlotIndex = SlotByte;
			MeshEntry.Endpoint = FIPv4Endpoint(PeerIp, ListenPort16);
			MeshEntry.bConnected = true;
			if (MeshEntry.LastHeardSeconds <= 0.0)
			{
				MeshEntry.LastHeardSeconds = NowSeconds;
			}
			FCStringAnsi::Strncpy(MeshEntry.RawCallsign, NameUtf8.Get(), sizeof(MeshEntry.RawCallsign));
			MeshEntry.RawCallsign[sizeof(MeshEntry.RawCallsign) - 1] = '\0';

			if (bNewPeerLink)
			{
				SendPacketToEndpoint(EMeshPacketOp::KeepalivePing, nullptr, 0, MeshEntry.Endpoint);
			}
		}
	}

	if (GameLogic->GetPhase() == Battleship::EMatchPhase::Lobby)
	{
		for (int32 Slot = 0; Slot < Battleship::MAX_PLAYERS; ++Slot)
		{
			if (!SeenSlots[Slot] && GameLogic->GetPlayer(static_cast<uint8>(Slot)).occupied)
			{
				GameLogic->RemovePlayer(static_cast<uint8>(Slot));
			}
		}
	}

	OnMeshRosterChanged.Broadcast(GameLogic->GetOccupiedPlayerCount());
}

void UBattleshipP2PSubsystem::BroadcastCommittedFleetForSlot(uint8 SlotIndex)
{
	if (!GameLogic.IsValid() || SlotIndex >= Battleship::MAX_PLAYERS)
	{
		return;
	}

	const Battleship::BattleshipBoard& SourceBoard = (GameLogic->GetRuleMode() == Battleship::EGameRuleMode::SharedOceanArena)
		? GameLogic->GetSharedBoard()
		: GameLogic->GetIndividualBoard(SlotIndex);

	const std::vector<Battleship::ShipInstance> Ships = SourceBoard.GetPlayerShips(SlotIndex);

	FBufferArchive FleetWriter;
	uint8 OwnerSlot = SlotIndex;
	uint8 VesselCount = static_cast<uint8>(Ships.size());
	FleetWriter << OwnerSlot;
	FleetWriter << VesselCount;

	for (const Battleship::ShipInstance& Ship : Ships)
	{
		uint8 ShipTypeByte = static_cast<uint8>(Ship.type);
		int32 OriginX = Ship.origin.x;
		int32 OriginY = Ship.origin.y;
		uint8 OrientByte = static_cast<uint8>(Ship.orientation);
		FleetWriter << ShipTypeByte;
		FleetWriter << OriginX;
		FleetWriter << OriginY;
		FleetWriter << OrientByte;
	}

	BroadcastPacketToMesh(EMeshPacketOp::FleetCommitSync, FleetWriter.GetData(), FleetWriter.Num());
}

void UBattleshipP2PSubsystem::ApplyRemoteFleetCommit(const uint8* PayloadData, int32 PayloadLen)
{
	if (!GameLogic.IsValid() || PayloadData == nullptr || PayloadLen < 2)
	{
		return;
	}

	TArray<uint8> RawBytes(PayloadData, PayloadLen);
	FMemoryReader Reader(RawBytes, true);

	uint8 OwnerSlot = 0;
	uint8 VesselCount = 0;
	Reader << OwnerSlot;
	Reader << VesselCount;

	if (Reader.IsError() || OwnerSlot >= Battleship::MAX_PLAYERS || OwnerSlot == LocalSlotIndex || VesselCount > Battleship::FLEET_SHIP_COUNT)
	{
		return;
	}

	GameLogic->ClearPlayerShips(OwnerSlot);
	for (uint8 Index = 0; Index < VesselCount; ++Index)
	{
		uint8 ShipTypeByte = 0;
		int32 OriginX = 0;
		int32 OriginY = 0;
		uint8 OrientByte = 0;
		Reader << ShipTypeByte;
		Reader << OriginX;
		Reader << OriginY;
		Reader << OrientByte;

		if (Reader.IsError() || ShipTypeByte >= static_cast<uint8>(Battleship::EShipType::Count))
		{
			return;
		}

		GameLogic->PlacePlayerShip(
			OwnerSlot,
			static_cast<Battleship::EShipType>(ShipTypeByte),
			Battleship::GridCoord{ OriginX, OriginY },
			OrientByte != 0 ? Battleship::EOrientation::Vertical : Battleship::EOrientation::Horizontal);
	}

	GameLogic->MarkPlacementComplete(OwnerSlot);

	if (IsLobbyLeader() && GameLogic->AreAllPlacementsComplete())
	{
		if (GameLogic->TryBeginBattlePhase())
		{
			BotTurnTimer = 0.0f;
			FBufferArchive BattleWriter;
			uint8 FirstTurnSlot = GameLogic->GetActiveTurnSlot();
			int32 InitialShots = GameLogic->GetShotsRemainingInTurn();
			BattleWriter << FirstTurnSlot;
			BattleWriter << InitialShots;
			BroadcastPacketToMesh(EMeshPacketOp::BeginBattle, BattleWriter.GetData(), BattleWriter.Num());
		}
	}
}

void UBattleshipP2PSubsystem::EmitShotAudioCues(const Battleship::ShotRecord& ShotRec)
{
	if (ShotRec.outcome == Battleship::EShotOutcome::Miss)
	{
		OnSoundCueTriggered.Broadcast(static_cast<int32>(Battleship::ESoundCue::WaterSplash));
	}
	else if (ShotRec.outcome == Battleship::EShotOutcome::Hit)
	{
		OnSoundCueTriggered.Broadcast(static_cast<int32>(Battleship::ESoundCue::ExplosionHit));
	}
	else if (ShotRec.outcome == Battleship::EShotOutcome::Sunk || ShotRec.outcome == Battleship::EShotOutcome::PlayerEliminated)
	{
		OnSoundCueTriggered.Broadcast(static_cast<int32>(Battleship::ESoundCue::ShipSinking));
	}
}

bool UBattleshipP2PSubsystem::ExecuteAuthoritativeShotAndBroadcast(uint8 ShooterSlot, uint8 TargetSlot, Battleship::GridCoord Coord)
{
	if (!GameLogic.IsValid())
	{
		return false;
	}

	const Battleship::ShotRecord ShotRec = GameLogic->ExecuteShot(ShooterSlot, TargetSlot, Coord);
	if (ShotRec.outcome == Battleship::EShotOutcome::Invalid || ShotRec.outcome == Battleship::EShotOutcome::AlreadyShot)
	{
		return false;
	}

	BotTurnTimer = 0.0f;
	LastResolvedShot = ShotRec;

	OnShotResolved.Broadcast(
		static_cast<int32>(ShotRec.shooterSlot),
		static_cast<int32>(ShotRec.targetSlot),
		ShotRec.coord.x,
		ShotRec.coord.y,
		static_cast<int32>(ShotRec.outcome),
		static_cast<int32>(ShotRec.sunkShipType));
	EmitShotAudioCues(ShotRec);

	FBufferArchive OutcomeWriter;
	uint8 ShooterByte = ShotRec.shooterSlot;
	uint8 TargetByte = ShotRec.targetSlot;
	int32 ShotX = ShotRec.coord.x;
	int32 ShotY = ShotRec.coord.y;
	uint8 OutcomeByte = static_cast<uint8>(ShotRec.outcome);
	uint8 ImpactedOwner = ShotRec.impactedOwnerSlot;
	uint8 SunkTypeByte = static_cast<uint8>(ShotRec.sunkShipType);
	uint8 RevealedPlaced = ShotRec.revealedShip.placed ? 1 : 0;
	uint8 RevealedType = static_cast<uint8>(ShotRec.revealedShip.type);
	uint8 RevealedOwner = ShotRec.revealedShip.ownerSlot;
	int32 RevealedX = ShotRec.revealedShip.origin.x;
	int32 RevealedY = ShotRec.revealedShip.origin.y;
	uint8 RevealedOrient = static_cast<uint8>(ShotRec.revealedShip.orientation);
	uint8 RevealedLen = ShotRec.revealedShip.length;
	uint8 RevealedMask = ShotRec.revealedShip.hitMask;
	uint8 NextTurnSlot = GameLogic->GetActiveTurnSlot();
	int32 NextShotsRemaining = GameLogic->GetShotsRemainingInTurn();
	int32 WinnerSlot = GameLogic->GetWinnerSlot();

	OutcomeWriter << ShooterByte;
	OutcomeWriter << TargetByte;
	OutcomeWriter << ShotX;
	OutcomeWriter << ShotY;
	OutcomeWriter << OutcomeByte;
	OutcomeWriter << ImpactedOwner;
	OutcomeWriter << SunkTypeByte;
	OutcomeWriter << RevealedPlaced;
	OutcomeWriter << RevealedType;
	OutcomeWriter << RevealedOwner;
	OutcomeWriter << RevealedX;
	OutcomeWriter << RevealedY;
	OutcomeWriter << RevealedOrient;
	OutcomeWriter << RevealedLen;
	OutcomeWriter << RevealedMask;
	OutcomeWriter << NextTurnSlot;
	OutcomeWriter << NextShotsRemaining;
	OutcomeWriter << WinnerSlot;

	BroadcastPacketToMesh(EMeshPacketOp::SalvoOutcomeSync, OutcomeWriter.GetData(), OutcomeWriter.Num());
	return true;
}

void UBattleshipP2PSubsystem::ApplySalvoOutcomePacket(const uint8* PayloadData, int32 PayloadLen)
{
	if (!GameLogic.IsValid() || PayloadData == nullptr || PayloadLen < 24)
	{
		return;
	}

	TArray<uint8> RawBytes(PayloadData, PayloadLen);
	FMemoryReader Reader(RawBytes, true);

	uint8 ShooterByte = 0;
	uint8 TargetByte = 0;
	int32 ShotX = 0;
	int32 ShotY = 0;
	uint8 OutcomeByte = 0;
	uint8 ImpactedOwner = 0xFF;
	uint8 SunkTypeByte = static_cast<uint8>(Battleship::EShipType::Count);
	uint8 RevealedPlaced = 0;
	uint8 RevealedType = 0;
	uint8 RevealedOwner = 0;
	int32 RevealedX = 0;
	int32 RevealedY = 0;
	uint8 RevealedOrient = 0;
	uint8 RevealedLen = 2;
	uint8 RevealedMask = 0;
	uint8 NextTurnSlot = 0;
	int32 NextShotsRemaining = 1;
	int32 WinnerSlot = -1;

	Reader << ShooterByte;
	Reader << TargetByte;
	Reader << ShotX;
	Reader << ShotY;
	Reader << OutcomeByte;
	Reader << ImpactedOwner;
	Reader << SunkTypeByte;
	Reader << RevealedPlaced;
	Reader << RevealedType;
	Reader << RevealedOwner;
	Reader << RevealedX;
	Reader << RevealedY;
	Reader << RevealedOrient;
	Reader << RevealedLen;
	Reader << RevealedMask;
	Reader << NextTurnSlot;
	Reader << NextShotsRemaining;
	Reader << WinnerSlot;

	if (Reader.IsError())
	{
		return;
	}

	Battleship::ShotRecord ShotRec{};
	ShotRec.shooterSlot = ShooterByte;
	ShotRec.targetSlot = TargetByte;
	ShotRec.coord = Battleship::GridCoord{ ShotX, ShotY };
	ShotRec.outcome = static_cast<Battleship::EShotOutcome>(OutcomeByte);
	ShotRec.impactedOwnerSlot = ImpactedOwner;
	ShotRec.sunkShipType = static_cast<Battleship::EShipType>(SunkTypeByte);
	ShotRec.revealedShip.placed = (RevealedPlaced != 0);
	ShotRec.revealedShip.type = static_cast<Battleship::EShipType>(RevealedType);
	ShotRec.revealedShip.ownerSlot = RevealedOwner;
	ShotRec.revealedShip.origin = Battleship::GridCoord{ RevealedX, RevealedY };
	ShotRec.revealedShip.orientation = (RevealedOrient != 0)
		? Battleship::EOrientation::Vertical
		: Battleship::EOrientation::Horizontal;
	ShotRec.revealedShip.length = RevealedLen;
	ShotRec.revealedShip.hitMask = RevealedMask;

	GameLogic->ApplyAuthoritativeShot(ShotRec, NextTurnSlot, NextShotsRemaining, WinnerSlot);
	LastResolvedShot = ShotRec;

	OnShotResolved.Broadcast(
		static_cast<int32>(ShotRec.shooterSlot),
		static_cast<int32>(ShotRec.targetSlot),
		ShotRec.coord.x,
		ShotRec.coord.y,
		static_cast<int32>(ShotRec.outcome),
		static_cast<int32>(ShotRec.sunkShipType));
	EmitShotAudioCues(ShotRec);
	CheckAndBroadcastPhaseChange();
}

void UBattleshipP2PSubsystem::PollDiscoverySocket()
{
	if (DiscoverySocket == nullptr)
	{
		return;
	}

	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSub == nullptr)
	{
		return;
	}

	uint32 PendingSize = 0;
	uint8 RecvBuffer[1024];
	while (DiscoverySocket->HasPendingData(PendingSize))
	{
		TSharedRef<FInternetAddr> SenderAddr = SocketSub->CreateInternetAddr();
		int32 BytesRead = 0;
		if (!DiscoverySocket->RecvFrom(RecvBuffer, sizeof(RecvBuffer), BytesRead, *SenderAddr) || BytesRead <= 0)
		{
			break;
		}

		const FIPv4Endpoint SenderEndpoint(SenderAddr.ToSharedPtr());
		DispatchMeshDatagram(RecvBuffer, BytesRead, SenderEndpoint, SenderAddr);
	}
}

void UBattleshipP2PSubsystem::PollUdpMeshSocket()
{
	if (UdpSocket == nullptr)
	{
		return;
	}

	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSub == nullptr)
	{
		return;
	}

	uint32 PendingSize = 0;
	uint8 RecvBuffer[2048];
	while (UdpSocket->HasPendingData(PendingSize))
	{
		TSharedRef<FInternetAddr> SenderAddr = SocketSub->CreateInternetAddr();
		int32 BytesRead = 0;
		if (!UdpSocket->RecvFrom(RecvBuffer, sizeof(RecvBuffer), BytesRead, *SenderAddr) || BytesRead <= 0)
		{
			break;
		}

		const FIPv4Endpoint SenderEndpoint(SenderAddr.ToSharedPtr());
		DispatchMeshDatagram(RecvBuffer, BytesRead, SenderEndpoint, SenderAddr);
	}
}

void UBattleshipP2PSubsystem::DispatchMeshDatagram(
	const uint8* Data,
	int32 BytesRead,
	const FIPv4Endpoint& SenderEndpoint,
	const TSharedRef<FInternetAddr>& SenderAddr)
{
	if (!GameLogic.IsValid() || !MatchMeshPacketMagic(Data, BytesRead, MeshPacketMagic) || BytesRead < 6)
	{
		return;
	}

	const EMeshPacketOp PacketOp = static_cast<EMeshPacketOp>(Data[4]);
	if (PacketOp == EMeshPacketOp::DiscoveryBeacon)
	{
		ParseLanBeaconPacket(Data, BytesRead, SenderEndpoint);
		return;
	}

	if (BytesRead < MeshHeaderSizeBytes)
	{
		return;
	}

	uint16 SenderListenPort = 0;
	uint32 SenderPeerId = 0;
	uint32 PacketSequence = 0;
	FMemory::Memcpy(&SenderListenPort, Data + 6, sizeof(uint16));
	FMemory::Memcpy(&SenderPeerId, Data + 8, sizeof(uint32));
	FMemory::Memcpy(&PacketSequence, Data + 12, sizeof(uint32));

	if (SenderPeerId == LocalPeerId && PacketOp != EMeshPacketOp::DiscoveryQuery)
	{
		return;
	}

	if (FMeshPeerEntry* KnownPeer = MeshPeers.Find(SenderPeerId))
	{
		KnownPeer->LastHeardSeconds = FPlatformTime::Seconds();
		KnownPeer->bConnected = true;
	}

	const uint8* PayloadPtr = Data + MeshHeaderSizeBytes;
	const int32 PayloadBytes = BytesRead - MeshHeaderSizeBytes;

	switch (PacketOp)
	{
	case EMeshPacketOp::DiscoveryQuery:
	{
		if (IsLobbyLeader() && GameLogic->GetOccupiedPlayerCount() > 0 && PayloadBytes >= static_cast<int32>(sizeof(uint16)))
		{
			uint16 RequesterPort = 0;
			FMemory::Memcpy(&RequesterPort, PayloadPtr, sizeof(uint16));
			TSharedRef<FInternetAddr> ReplyAddr = SenderEndpoint.ToInternetAddr();
			if (RequesterPort > 0)
			{
				ReplyAddr->SetPort(static_cast<int32>(RequesterPort));
			}
			SendLanDiscoveryBeacon(*ReplyAddr);
		}
		break;
	}
	case EMeshPacketOp::JoinRequest:
	{
		HandlePeerJoinFrame(Data, BytesRead, SenderEndpoint);
		break;
	}
	case EMeshPacketOp::JoinAccepted:
	{
		if (PayloadBytes >= 3)
		{
			TArray<uint8> RawPayload(PayloadPtr, PayloadBytes);
			FMemoryReader Reader(RawPayload, true);
			uint8 AssignedSlot = 0;
			uint8 RuleModeByte = 0;
			uint8 PhaseByte = 0;
			FString HostTitle;
			Reader << AssignedSlot;
			Reader << RuleModeByte;
			Reader << PhaseByte;
			Reader << HostTitle;

			if (!Reader.IsError() && AssignedSlot < Battleship::MAX_PLAYERS)
			{
				LocalSlotIndex = AssignedSlot;
				ActiveSessionTitle = HostTitle;
				GameLogic->ResetMatch(static_cast<Battleship::EGameRuleMode>(FMath::Clamp<int32>(RuleModeByte, 0, 2)));
				GameLogic->SetPhase(static_cast<Battleship::EMatchPhase>(FMath::Clamp<int32>(PhaseByte, 0, 3)));

				FMeshPeerEntry& LeaderPeer = MeshPeers.FindOrAdd(SenderPeerId);
				LeaderPeer.PeerId = SenderPeerId;
				LeaderPeer.SlotIndex = Data[5];
				LeaderPeer.Endpoint = FIPv4Endpoint(SenderEndpoint.Address, SenderListenPort > 0 ? SenderListenPort : SenderEndpoint.Port);
				LeaderPeer.LastHeardSeconds = FPlatformTime::Seconds();
				LeaderPeer.bConnected = true;

				UpdateStatusMessage(FString::Printf(TEXT("Joined naval mesh in slot %d"), static_cast<int32>(LocalSlotIndex)));
				CheckAndBroadcastPhaseChange();
			}
		}
		break;
	}
	case EMeshPacketOp::PeerRosterSync:
	{
		ApplyPeerRosterSync(PayloadPtr, PayloadBytes, SenderEndpoint);
		break;
	}
	case EMeshPacketOp::LobbyReadyState:
	{
		if (PayloadBytes >= 3)
		{
			const uint8 SlotByte = PayloadPtr[0];
			const bool bPeerReady = (PayloadPtr[1] != 0);
			if (SlotByte < Battleship::MAX_PLAYERS)
			{
				GameLogic->SetPlayerReady(SlotByte, bPeerReady);
				if (IsLobbyLeader())
				{
					BroadcastPeerRosterSync();
				}
			}
		}
		break;
	}
	case EMeshPacketOp::BeginPlacement:
	{
		if (PayloadBytes >= 5)
		{
			TArray<uint8> RawPayload(PayloadPtr, PayloadBytes);
			FMemoryReader Reader(RawPayload, true);
			uint8 ModeByte = 0;
			int32 SharedSpan = Battleship::STANDARD_GRID_SIZE;
			Reader << ModeByte;
			Reader << SharedSpan;
			if (!Reader.IsError())
			{
				GameLogic->SetRuleMode(static_cast<Battleship::EGameRuleMode>(FMath::Clamp<int32>(ModeByte, 0, 2)));
				GameLogic->StartPlacementPhase();
				CheckAndBroadcastPhaseChange();
			}
		}
		break;
	}
	case EMeshPacketOp::FleetCommitSync:
	{
		ApplyRemoteFleetCommit(PayloadPtr, PayloadBytes);
		CheckAndBroadcastPhaseChange();
		break;
	}
	case EMeshPacketOp::BeginBattle:
	{
		if (PayloadBytes >= 5)
		{
			GameLogic->TryBeginBattlePhase();
			CheckAndBroadcastPhaseChange();
		}
		break;
	}
	case EMeshPacketOp::SalvoFireRequest:
	{
		if (IsLobbyLeader() && PayloadBytes >= 10)
		{
			TArray<uint8> RawPayload(PayloadPtr, PayloadBytes);
			FMemoryReader Reader(RawPayload, true);
			uint8 ShooterSlot = 0;
			uint8 TargetSlot = 0;
			int32 GridX = 0;
			int32 GridY = 0;
			Reader << ShooterSlot;
			Reader << TargetSlot;
			Reader << GridX;
			Reader << GridY;
			if (!Reader.IsError())
			{
				ExecuteAuthoritativeShotAndBroadcast(ShooterSlot, TargetSlot, Battleship::GridCoord{ GridX, GridY });
				CheckAndBroadcastPhaseChange();
			}
		}
		break;
	}
	case EMeshPacketOp::SalvoOutcomeSync:
	{
		ApplySalvoOutcomePacket(PayloadPtr, PayloadBytes);
		break;
	}
	case EMeshPacketOp::ChatLineSync:
	{
		if (PayloadBytes >= 4)
		{
			TArray<uint8> RawPayload(PayloadPtr, PayloadBytes);
			FMemoryReader Reader(RawPayload, true);
			uint8 SenderSlot = 0;
			FString SenderName;
			FString ChatText;
			Reader << SenderSlot;
			Reader << SenderName;
			Reader << ChatText;
			if (!Reader.IsError() && SenderSlot < Battleship::MAX_PLAYERS)
			{
				const FTCHARToUTF8 NameUtf8(*SenderName);
				const FTCHARToUTF8 TextUtf8(*ChatText);
				GameLogic->AddChatMessage(SenderSlot, NameUtf8.Get(), TextUtf8.Get());
			}
		}
		break;
	}
	case EMeshPacketOp::KeepalivePing:
	{
		SendMeshKeepalivePong(PacketSequence, SenderAddr);
		break;
	}
	case EMeshPacketOp::KeepalivePong:
	{
		break;
	}
	case EMeshPacketOp::PeerLeaveNotice:
	{
		if (FMeshPeerEntry* LeavingPeer = MeshPeers.Find(SenderPeerId))
		{
			const uint8 LeavingSlot = LeavingPeer->SlotIndex;
			MeshPeers.Remove(SenderPeerId);
			if (LeavingSlot < Battleship::MAX_PLAYERS)
			{
				GameLogic->RemovePlayer(LeavingSlot);
			}
			OnMeshRosterChanged.Broadcast(GameLogic->GetOccupiedPlayerCount());
			CheckAndBroadcastPhaseChange();
		}
		break;
	}
	default:
		break;
	}
}

void UBattleshipP2PSubsystem::ProcessBotTurnStep(float DeltaTime)
{
	if (!GameLogic.IsValid() || !IsLobbyLeader() || GameLogic->GetPhase() != Battleship::EMatchPhase::Battle)
	{
		return;
	}

	const uint8 ActiveSlot = GameLogic->GetActiveTurnSlot();
	const Battleship::PlayerSlotInfo& ActivePlayer = GameLogic->GetPlayer(ActiveSlot);
	if (!ActivePlayer.occupied || !ActivePlayer.isBot || ActivePlayer.eliminated)
	{
		return;
	}

	BotTurnTimer += DeltaTime;
	if (BotTurnTimer < 0.55f)
	{
		return;
	}
	BotTurnTimer = 0.0f;

	uint8 ChosenTargetSlot = 0;
	Battleship::GridCoord ChosenCoord{ 0, 0 };
	const uint32 RngSeed = static_cast<uint32>(FPlatformTime::Cycles() ^ (OutboundSequence * 2654435761u));
	if (GameLogic->ComputeBotMove(ActiveSlot, ChosenTargetSlot, ChosenCoord, RngSeed))
	{
		ExecuteAuthoritativeShotAndBroadcast(ActiveSlot, ChosenTargetSlot, ChosenCoord);
	}
}

void UBattleshipP2PSubsystem::PruneTimedOutPeers(double CurrentTimeSeconds)
{
	if (!GameLogic.IsValid() || MeshPeers.Num() == 0)
	{
		return;
	}

	TArray<uint32> ExpiredPeerIds;
	for (const TPair<uint32, FMeshPeerEntry>& Pair : MeshPeers)
	{
		if ((CurrentTimeSeconds - Pair.Value.LastHeardSeconds) > PeerSilenceTimeoutSeconds)
		{
			ExpiredPeerIds.Add(Pair.Key);
		}
	}

	if (ExpiredPeerIds.Num() == 0)
	{
		return;
	}

	for (uint32 ExpiredId : ExpiredPeerIds)
	{
		if (const FMeshPeerEntry* Entry = MeshPeers.Find(ExpiredId))
		{
			if (Entry->SlotIndex < Battleship::MAX_PLAYERS)
			{
				GameLogic->RemovePlayer(Entry->SlotIndex);
			}
		}
		MeshPeers.Remove(ExpiredId);
	}

	if (IsLobbyLeader() && GameLogic->GetPhase() == Battleship::EMatchPhase::Lobby)
	{
		BroadcastPeerRosterSync();
	}

	OnMeshRosterChanged.Broadcast(GameLogic->GetOccupiedPlayerCount());
}
