#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "Common/UdpSocketBuilder.h"
#include "Common/UdpSocketReceiver.h"
#include "Common/TcpListener.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "IPAddress.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/BufferArchive.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Core/BattleshipTypes.h"
#include "Core/BattleshipGameLogic.h"
#include "BattleshipUE5Types.h"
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

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnMeshRosterChanged,
	int32, OccupiedPeers);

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
	TArray<FBattleshipLanSessionEntry> GetLanSessionEntries() const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	TArray<FBattleshipPeerDescriptor> GetPeerDescriptors() const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool JoinDiscoveredSession(int32 SessionIndex, const FString& PlayerName = TEXT("Commander"));

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	bool AddBot();

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void SetRuleVariantAndBroadcast(EBattleshipRuleVariant NewVariant);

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

	UFUNCTION(BlueprintCallable, Category = "Battleship|P2P")
	void ShutdownMeshSockets();

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	bool IsLobbyLeader() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|P2P")
	int32 GetBoundPort() const { return BoundListenPort; }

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

	const UBattleshipP2PSubsystem* GetPeerNode() const { return bMeshRunning ? this : nullptr; }
	Battleship::BattleshipGameLogic* GetGameLogic() const { return GameLogic.Get(); }
	const Battleship::ShotRecord& GetLastResolvedShot() const { return LastResolvedShot; }

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnShotResolved OnShotResolved;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnSoundCueTriggered OnSoundCueTriggered;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnMatchPhaseChanged OnMatchPhaseChanged;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|P2P")
	FOnMeshRosterChanged OnMeshRosterChanged;

private:
	enum class EMeshPacketOp : uint8
	{
		DiscoveryQuery = 1,
		DiscoveryBeacon = 2,
		JoinRequest = 3,
		JoinAccepted = 4,
		PeerRosterSync = 5,
		LobbyReadyState = 6,
		BeginPlacement = 7,
		FleetCommitSync = 8,
		BeginBattle = 9,
		SalvoFireRequest = 10,
		SalvoOutcomeSync = 11,
		ChatLineSync = 12,
		KeepalivePing = 13,
		KeepalivePong = 14,
		PeerLeaveNotice = 15
	};

	struct FMeshPeerEntry
	{
		uint32 PeerId = 0;
		uint8 SlotIndex = 0xFF;
		FIPv4Endpoint Endpoint;
		double LastHeardSeconds = 0.0;
		uint32 CapabilityFlags = 0;
		bool bConnected = false;
		ANSICHAR RawCallsign[48];
	};

	struct FLanBeaconSessionRecord
	{
		FIPv4Endpoint HostEndpoint;
		FString SessionTitle;
		Battleship::EGameRuleMode RuleMode = Battleship::EGameRuleMode::IndividualClassic;
		uint8 CurrentPlayers = 1;
		uint8 MaxPlayers = Battleship::MAX_PLAYERS;
		Battleship::EMatchPhase Phase = Battleship::EMatchPhase::Lobby;
		double LastBeaconTime = 0.0;
		int32 EstimatedPingMs = 0;
	};

	bool StartMeshSockets(int32 PreferredPort, const FString& PlayerCallsign);
	void PollUdpMeshSocket();
	void PollDiscoverySocket();
	void DispatchMeshDatagram(const uint8* Data, int32 BytesRead, const FIPv4Endpoint& SenderEndpoint, const TSharedRef<FInternetAddr>& SenderAddr);

	bool MatchMeshPacketMagic(const uint8* Data, int32 BytesRead, uint32 ExpectedMagic) const;
	bool ParseLanBeaconPacket(const uint8* Data, int32 BytesRead, const FIPv4Endpoint& SenderEndpoint);
	void SendLanDiscoveryBeacon(const FInternetAddr& TargetAddr);
	void HandlePeerJoinFrame(const uint8* Data, int32 BytesRead, const FIPv4Endpoint& SenderEndpoint);
	bool ParsePeerCapabilityOptions(const uint8* OptionBytes, int32 OptionLen, int32 CurrentDepth);
	void SendMeshKeepalivePong(uint32 PingSequence, const TSharedRef<FInternetAddr>& SenderAddr);

	void BuildOutboundHeader(FBufferArchive& OutWriter, EMeshPacketOp PacketOp);
	void BroadcastPacketToMesh(EMeshPacketOp PacketOp, const uint8* PayloadData, int32 PayloadLen);
	void SendPacketToEndpoint(EMeshPacketOp PacketOp, const uint8* PayloadData, int32 PayloadLen, const FIPv4Endpoint& TargetEndpoint);
	void BroadcastPeerRosterSync();
	void ApplyPeerRosterSync(const uint8* PayloadData, int32 PayloadLen, const FIPv4Endpoint& SenderEndpoint);
	void BroadcastCommittedFleetForSlot(uint8 SlotIndex);
	void ApplyRemoteFleetCommit(const uint8* PayloadData, int32 PayloadLen);
	bool ExecuteAuthoritativeShotAndBroadcast(uint8 ShooterSlot, uint8 TargetSlot, Battleship::GridCoord Coord);
	void ApplySalvoOutcomePacket(const uint8* PayloadData, int32 PayloadLen);

	void ProcessBotTurnStep(float DeltaTime);
	void PruneTimedOutPeers(double CurrentTimeSeconds);
	void EmitShotAudioCues(const Battleship::ShotRecord& ShotRec);
	void CheckAndBroadcastPhaseChange();
	void UpdateStatusMessage(const FString& InMessage);
	uint16 BuildOccupiedSlotMask() const;
	uint32 GenerateLocalPeerIdentifier() const;

	TUniquePtr<Battleship::BattleshipGameLogic> GameLogic;
	FSocket* UdpSocket = nullptr;
	FSocket* DiscoverySocket = nullptr;

	bool bMeshRunning = false;
	int32 BoundListenPort = 0;
	uint32 LocalPeerId = 0;
	uint8 LocalSlotIndex = 0;
	uint32 OutboundSequence = 1;
	uint32 DiscoveredCapabilityMask = 0;
	FString LocalCallsign = TEXT("Commander");
	FString ActiveSessionTitle = TEXT("Naval Fleet Match");

	TMap<uint32, FMeshPeerEntry> MeshPeers;
	TArray<FLanBeaconSessionRecord> DiscoveredSessions;
	mutable FCriticalSection SessionListMutex;

	float KeepaliveTimer = 0.0f;
	float BeaconBroadcastTimer = 0.0f;
	float BotTurnTimer = 0.0f;
	double LastDiscoveryQuerySentSeconds = 0.0;

	Battleship::EMatchPhase LastObservedPhase = Battleship::EMatchPhase::Lobby;
	Battleship::ShotRecord LastResolvedShot{};
	FString LastStatusMessage;
};
