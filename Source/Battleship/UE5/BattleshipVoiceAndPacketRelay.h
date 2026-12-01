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
#include "Serialization/ArrayReader.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/BufferArchive.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "BattleshipUE5Types.h"
#include "BattleshipVoiceAndPacketRelay.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(
	FOnTacticalVoiceFrame,
	int32, SpeakerSlot,
	float, NormalizedAmplitude,
	const TArray<uint8>&, PcmFrame);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(
	FOnTacticalMapPingReceived,
	int32, SenderSlot,
	int32, GridX,
	int32, GridY,
	const FString&, PingCallout);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnTacticalOverlayUpdated,
	int32, GridDimension,
	const TArray<uint8>&, DecodedOverlayCells);

UCLASS()
class BATTLESHIP_API UBattleshipVoiceAndPacketRelay : public UGameInstanceSubsystem, public FTickableGameObject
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

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	bool StartRelayServices(int32 VoiceUdpPort = 27791, int32 TacticalPingPort = 27792, int32 ControlTcpPort = 27790);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	void StopRelayServices();

	UFUNCTION(BlueprintPure, Category = "Battleship|Relay")
	bool IsRelayActive() const { return bRelayActive; }

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	bool RegisterRelayPeerEndpoint(int32 PeerSlot, const FString& PeerAddress, int32 VoicePort = 27791, int32 TacticalPort = 27792);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	void UnregisterRelayPeer(int32 PeerSlot);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	void SyncRelayTargetsFromMesh();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	bool BroadcastVoicePcmFrame(int32 SpeakerSlot, const TArray<uint8>& PcmSamples);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	bool SendTacticalPingMarker(int32 SenderSlot, int32 GridX, int32 GridY, const FString& CalloutText);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	bool SendDiagnosticEchoProbe(const FString& TargetAddress, int32 TargetPort, const TArray<uint8>& EchoPayload);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Relay")
	bool TransmitOverlayBundleToPeer(const FString& TargetAddress, int32 TargetTcpPort, int32 GridSpan, const TArray<uint8>& RawOverlayCells);

	UFUNCTION(BlueprintPure, Category = "Battleship|Relay")
	int32 GetActiveControlStreamCount() const { return TcpControlPeers.Num(); }

	UFUNCTION(BlueprintPure, Category = "Battleship|Relay")
	float GetPeerLastVoiceAgeSeconds(int32 PeerSlot) const;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Relay")
	FOnTacticalVoiceFrame OnTacticalVoiceFrame;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Relay")
	FOnTacticalMapPingReceived OnTacticalMapPingReceived;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Relay")
	FOnTacticalOverlayUpdated OnTacticalOverlayUpdated;

private:
	struct FRelayPeerTarget
	{
		int32 SlotIndex = 0;
		FIPv4Endpoint VoiceEndpoint;
		FIPv4Endpoint TacticalEndpoint;
		bool bForwardEnabled = true;
	};

	struct FControlQueueNotice
	{
		int32 SourceSlot = -1;
		uint8 NoticeCode = 0;
		FIPv4Endpoint RemoteEndpoint;
		TArray<uint8> PayloadBytes;
	};

	struct FTcpPeerStream
	{
		FSocket* Socket = nullptr;
		FIPv4Endpoint RemoteEndpoint;
		int32 PeerSlot = -1;
		bool bHandshakeComplete = false;
		double ConnectedAtSeconds = 0.0;
	};

	void OnAsyncVoiceDatagram(const FArrayReaderPtr& DatagramReader, const FIPv4Endpoint& SenderEndpoint);
	bool HandleTcpPeerAccepted(FSocket* ClientSocket, const FIPv4Endpoint& ClientEndpoint);

	void DrainControlNoticeQueue();
	void ProcessVoiceAudioPacket(const uint8* PacketData, int32 BytesRead);
	bool DecodeAudioCodecHeader(const uint8* CodecData, int32 CodecLen, int32& OutSampleRate, int32& OutChannels);

	void PollTacticalPingSocket();
	bool UnpackTacticalPingFrame(const uint8* FrameData, int32 BytesRead, const FIPv4Endpoint& SenderEndpoint);
	void SendPeerDiagnosticEcho(const uint8* RecvData, int32 BytesRead, const TSharedRef<FInternetAddr>& SenderAddr);

	void PollTcpControlConnections();
	bool ReadFramedPeerHandshake(FSocket* ClientSocket, int32 FrameLen, int32& OutPeerSlot);
	void UnpackNestedMeshBundle(const uint8* Data, int32 Len);
	bool DecodeTacticalOverlayChunk(const uint8* ChunkData, int32 ChunkLen);

	void RelayRawDatagramToPeers(FSocket* SourceSocket, const uint8* PacketBytes, int32 NumBytes, int32 ExcludedSlot, bool bUseVoiceEndpoint);

	FSocket* VoiceUdpSocket = nullptr;
	FSocket* TacticalPingSocket = nullptr;
	TUniquePtr<FUdpSocketReceiver> VoiceUdpReceiver;
	TUniquePtr<FTcpListener> ControlTcpListener;

	bool bRelayActive = false;
	int32 BoundVoicePort = 0;
	int32 BoundTacticalPort = 0;
	int32 BoundControlTcpPort = 27790;
	uint32 VoiceSequenceCounter = 1;

	TArray<TArray<uint8>> UnbufferedVoiceQueue;
	TMap<int32, double> PeerLastVoiceTimestamp;

	FCriticalSection ControlQueueMutex;
	TArray<FControlQueueNotice> ControlNoticeQueue;
	TArray<FTcpPeerStream> PendingAcceptedStreams;

	TArray<FTcpPeerStream> TcpControlPeers;
	TMap<int32, FRelayPeerTarget> RelayTargets;
	TArray<uint8> LatestDecodedOverlay;
	int32 LatestOverlayDimension = 0;
};