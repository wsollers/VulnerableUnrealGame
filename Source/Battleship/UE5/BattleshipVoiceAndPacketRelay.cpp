#include "BattleshipVoiceAndPacketRelay.h"
#include "BattleshipP2PSubsystem.h"
#include "BattleshipModule.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/ByteSwap.h"
#include "Misc/Crc.h"
#include "Misc/Timespan.h"

namespace
{
	constexpr uint32 RelayHandshakeMagic = 0x524C5931u;
	constexpr uint8 VoiceFrameOpcode = 0xA1;
	constexpr uint8 ControlNoticeOpcode = 0xC1;
	constexpr uint8 TacticalPingOpcode = 0xB1;
	constexpr uint8 DiagnosticEchoRequestOpcode = 0xD1;
	constexpr uint8 DiagnosticEchoReplyOpcode = 0xD2;
	constexpr uint8 TcpHandshakeTag = 0x10;
	constexpr uint8 TcpBundleStreamTag = 0x20;
	constexpr uint8 TcpOverlayStreamTag = 0x30;
	constexpr int32 MaxRelayPeerSlots = 8;
}

void UBattleshipVoiceAndPacketRelay::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UBattleshipVoiceAndPacketRelay::Deinitialize()
{
	StopRelayServices();

	Super::Deinitialize();
}

TStatId UBattleshipVoiceAndPacketRelay::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBattleshipVoiceAndPacketRelay, STATGROUP_Tickables);
}

bool UBattleshipVoiceAndPacketRelay::IsTickable() const
{
	return !IsTemplate() && bRelayActive;
}

ETickableTickType UBattleshipVoiceAndPacketRelay::GetTickableTickType() const
{
	return IsTemplate() ? ETickableTickType::Never : ETickableTickType::Conditional;
}

UWorld* UBattleshipVoiceAndPacketRelay::GetTickableGameObjectWorld() const
{
	const UGameInstance* GameInst = GetGameInstance();
	return GameInst ? GameInst->GetWorld() : nullptr;
}

bool UBattleshipVoiceAndPacketRelay::StartRelayServices(int32 VoiceUdpPort, int32 TacticalPingPort, int32 ControlTcpPort)
{
	StopRelayServices();

	const int32 BaseVoicePort = FMath::Clamp(VoiceUdpPort, 1024, 65520);
	const int32 BaseTacticalPort = FMath::Clamp(TacticalPingPort, 1024, 65520);
	const int32 ClampedTcpPort = FMath::Clamp(ControlTcpPort, 1024, 65535);

	for (int32 Offset = 0; Offset < MaxRelayPeerSlots; ++Offset)
	{
		const FIPv4Endpoint VoiceBind(FIPv4Address::Any, static_cast<uint16>(BaseVoicePort + Offset));
		VoiceUdpSocket = FUdpSocketBuilder(TEXT("BattleshipVoiceRelayUdp"))
			.AsNonBlocking()
			.AsReusable()
			.BoundToEndpoint(VoiceBind)
			.WithReceiveBufferSize(131072)
			.WithSendBufferSize(131072)
			.Build();

		if (VoiceUdpSocket != nullptr)
		{
			BoundVoicePort = VoiceUdpSocket->GetPortNo();
			if (BoundVoicePort <= 0)
			{
				BoundVoicePort = BaseVoicePort + Offset;
			}
			break;
		}
	}

	if (VoiceUdpSocket == nullptr)
	{
		return false;
	}

	for (int32 Offset = 0; Offset < MaxRelayPeerSlots; ++Offset)
	{
		const FIPv4Endpoint TacticalBind(FIPv4Address::Any, static_cast<uint16>(BaseTacticalPort + Offset));
		TacticalPingSocket = FUdpSocketBuilder(TEXT("BattleshipTacticalPingUdp"))
			.AsNonBlocking()
			.AsReusable()
			.BoundToEndpoint(TacticalBind)
			.WithReceiveBufferSize(65536)
			.WithSendBufferSize(65536)
			.Build();

		if (TacticalPingSocket != nullptr)
		{
			BoundTacticalPort = TacticalPingSocket->GetPortNo();
			if (BoundTacticalPort <= 0)
			{
				BoundTacticalPort = BaseTacticalPort + Offset;
			}
			break;
		}
	}

	if (TacticalPingSocket == nullptr)
	{
		StopRelayServices();
		return false;
	}

	VoiceUdpReceiver = MakeUnique<FUdpSocketReceiver>(
		VoiceUdpSocket,
		FTimespan::FromMilliseconds(15),
		TEXT("BattleshipVoiceReceiver"));
	VoiceUdpReceiver->OnDataReceived().BindRaw(this, &UBattleshipVoiceAndPacketRelay::OnAsyncVoiceDatagram);
	VoiceUdpReceiver->Start();

	const FIPv4Endpoint TcpListenEndpoint(FIPv4Address::Any, static_cast<uint16>(ClampedTcpPort));
	ControlTcpListener = MakeUnique<FTcpListener>(TcpListenEndpoint, FTimespan::FromMilliseconds(25), true);
	ControlTcpListener->OnConnectionAccepted().BindRaw(this, &UBattleshipVoiceAndPacketRelay::HandleTcpPeerAccepted);
	BoundControlTcpPort = ClampedTcpPort;

	bRelayActive = true;
	UE_LOG(LogBattleship, Log, TEXT("[Relay] Started voice UDP %d, tactical UDP %d, control TCP %d"),
		BoundVoicePort, BoundTacticalPort, BoundControlTcpPort);
	return true;
}

void UBattleshipVoiceAndPacketRelay::StopRelayServices()
{
	bRelayActive = false;

	if (VoiceUdpReceiver.IsValid())
	{
		VoiceUdpReceiver->Stop();
		VoiceUdpReceiver.Reset();
	}

	if (ControlTcpListener.IsValid())
	{
		ControlTcpListener->Stop();
		ControlTcpListener.Reset();
	}

	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	if (VoiceUdpSocket != nullptr)
	{
		VoiceUdpSocket->Close();
		if (SocketSub != nullptr)
		{
			SocketSub->DestroySocket(VoiceUdpSocket);
		}
		VoiceUdpSocket = nullptr;
	}

	if (TacticalPingSocket != nullptr)
	{
		TacticalPingSocket->Close();
		if (SocketSub != nullptr)
		{
			SocketSub->DestroySocket(TacticalPingSocket);
		}
		TacticalPingSocket = nullptr;
	}

	{
		FScopeLock ScopeLock(&ControlQueueMutex);
		for (FTcpPeerStream& Pending : PendingAcceptedStreams)
		{
			if (Pending.Socket != nullptr)
			{
				Pending.Socket->Close();
				if (SocketSub != nullptr)
				{
					SocketSub->DestroySocket(Pending.Socket);
				}
				Pending.Socket = nullptr;
			}
		}
		PendingAcceptedStreams.Empty();
		ControlNoticeQueue.Empty();
	}

	for (FTcpPeerStream& Stream : TcpControlPeers)
	{
		if (Stream.Socket != nullptr)
		{
			Stream.Socket->Close();
			if (SocketSub != nullptr)
			{
				SocketSub->DestroySocket(Stream.Socket);
			}
			Stream.Socket = nullptr;
		}
	}
	TcpControlPeers.Empty();
	UnbufferedVoiceQueue.Empty();
	PeerLastVoiceTimestamp.Empty();
}

void UBattleshipVoiceAndPacketRelay::Tick(float DeltaTime)
{
	(void)DeltaTime;

	if (!bRelayActive)
	{
		return;
	}

	DrainControlNoticeQueue();

	while (UnbufferedVoiceQueue.Num() > 0)
	{
		const TArray<uint8>& QueuedDatagram = UnbufferedVoiceQueue[0];
		ProcessVoiceAudioPacket(QueuedDatagram.GetData(), QueuedDatagram.Num());
		UnbufferedVoiceQueue.RemoveAt(0);
	}

	const double CurrentSeconds = FPlatformTime::Seconds();
	for (auto It = PeerLastVoiceTimestamp.CreateIterator(); It; ++It)
	{
		if ((CurrentSeconds - It.Value()) > 30.0)
		{
			It.RemoveCurrent();
		}
	}

	PollTacticalPingSocket();
	PollTcpControlConnections();
}

void UBattleshipVoiceAndPacketRelay::OnAsyncVoiceDatagram(const FArrayReaderPtr& DatagramReader, const FIPv4Endpoint& SenderEndpoint)
{
	if (!DatagramReader.IsValid() || DatagramReader->Num() < 8)
	{
		return;
	}

	const uint8* RawBytes = DatagramReader->GetData();
	const int32 TotalBytes = DatagramReader->Num();
	const uint8 Opcode = RawBytes[0];
	const int32 SpeakerSlot = static_cast<int32>(RawBytes[1]);

	if (Opcode == ControlNoticeOpcode)
	{
		FControlQueueNotice Notice;
		Notice.SourceSlot = SpeakerSlot;
		Notice.NoticeCode = RawBytes[2];
		Notice.RemoteEndpoint = SenderEndpoint;
		Notice.PayloadBytes.Append(RawBytes + 4, TotalBytes - 4);

		FScopeLock ScopeLock(&ControlQueueMutex);
		ControlNoticeQueue.Add(MoveTemp(Notice));
		return;
	}

	if (Opcode == VoiceFrameOpcode)
	{
		TArray<uint8> VoicePacketCopy;
		VoicePacketCopy.Append(RawBytes, TotalBytes);
		UnbufferedVoiceQueue.Add(MoveTemp(VoicePacketCopy));
		PeerLastVoiceTimestamp.Add(SpeakerSlot, FPlatformTime::Seconds());
	}
}

bool UBattleshipVoiceAndPacketRelay::HandleTcpPeerAccepted(FSocket* ClientSocket, const FIPv4Endpoint& ClientEndpoint)
{
	if (ClientSocket == nullptr)
	{
		return false;
	}

	if (!bRelayActive)
	{
		return false;
	}

	ClientSocket->SetNonBlocking(true);

	FTcpPeerStream AcceptedStream;
	AcceptedStream.Socket = ClientSocket;
	AcceptedStream.RemoteEndpoint = ClientEndpoint;
	AcceptedStream.PeerSlot = -1;
	AcceptedStream.bHandshakeComplete = false;
	AcceptedStream.ConnectedAtSeconds = FPlatformTime::Seconds();

	FScopeLock ScopeLock(&ControlQueueMutex);
	if (PendingAcceptedStreams.Num() + TcpControlPeers.Num() >= MaxRelayPeerSlots)
	{
		return false;
	}
	PendingAcceptedStreams.Add(AcceptedStream);
	return true;
}

void UBattleshipVoiceAndPacketRelay::DrainControlNoticeQueue()
{
	TArray<FControlQueueNotice> LocalNotices;
	TArray<FTcpPeerStream> NewlyAccepted;
	{
		FScopeLock ScopeLock(&ControlQueueMutex);
		LocalNotices = MoveTemp(ControlNoticeQueue);
		ControlNoticeQueue.Reset();
		NewlyAccepted = MoveTemp(PendingAcceptedStreams);
		PendingAcceptedStreams.Reset();
	}

	for (const FTcpPeerStream& StreamEntry : NewlyAccepted)
	{
		TcpControlPeers.Add(StreamEntry);
	}

	for (const FControlQueueNotice& Notice : LocalNotices)
	{
		if (Notice.SourceSlot >= 0 && Notice.SourceSlot < MaxRelayPeerSlots)
		{
			if (FRelayPeerTarget* Target = RelayTargets.Find(Notice.SourceSlot))
			{
				Target->bForwardEnabled = (Notice.NoticeCode != 0);
			}
		}
	}
}

bool UBattleshipVoiceAndPacketRelay::DecodeAudioCodecHeader(
	const uint8* CodecData,
	int32 CodecLen,
	int32& OutSampleRate,
	int32& OutChannels)
{
	OutSampleRate = 0;
	OutChannels = 0;

	if (CodecData == nullptr || CodecLen < 8)
	{
		return false;
	}

	constexpr SIZE_T CodecScratchCapacity = 64;
	uint8* HeaderScratch = static_cast<uint8*>(FMemory::Malloc(CodecScratchCapacity));
	if (HeaderScratch == nullptr)
	{
		return false;
	}

	FMemory::Memzero(HeaderScratch, CodecScratchCapacity);
	const int32 CopyBytes = FMath::Min<int32>(CodecLen, static_cast<int32>(CodecScratchCapacity));
	FMemory::Memcpy(HeaderScratch, CodecData, CopyBytes);

	const uint8 CodecVersion = HeaderScratch[0];
	const uint8 ChannelCount = HeaderScratch[1];
	uint16 DeclaredRateHz = 0;
	FMemory::Memcpy(&DeclaredRateHz, HeaderScratch + 2, sizeof(uint16));

	bool bHeaderAccepted = true;
	if (CodecVersion != 1 || ChannelCount < 1 || ChannelCount > 2 || DeclaredRateHz < 8000 || DeclaredRateHz > 48000)
	{
		FMemory::Free(HeaderScratch);
		HeaderScratch = nullptr;
		bHeaderAccepted = false;
	}
	else
	{
		OutSampleRate = static_cast<int32>(DeclaredRateHz);
		OutChannels = static_cast<int32>(ChannelCount);
	}

	if (HeaderScratch != nullptr)
	{
		FMemory::Free(HeaderScratch);
		HeaderScratch = nullptr;
	}

	return bHeaderAccepted;
}

void UBattleshipVoiceAndPacketRelay::ProcessVoiceAudioPacket(const uint8* PacketData, int32 BytesRead)
{
	if (PacketData == nullptr || BytesRead < 8)
	{
		return;
	}

	const int32 SpeakerSlot = static_cast<int32>(PacketData[1]);
	const uint8 RelayHopCount = PacketData[2];

	uint16 AudioFrameBytes = 0;
	FMemory::Memcpy(&AudioFrameBytes, PacketData + 6, sizeof(uint16));

	const uint8* PayloadPtr = PacketData + 8;
	uint8 PcmScratchBuffer[320];
	FMemory::Memcpy(PcmScratchBuffer, PayloadPtr, AudioFrameBytes);

	const int32 SampleBytesToMeasure = FMath::Min<int32>(static_cast<int32>(AudioFrameBytes), sizeof(PcmScratchBuffer));
	const int32 SampleCount = SampleBytesToMeasure / 2;
	double EnergyAccum = 0.0;
	for (int32 SampleIdx = 0; SampleIdx < SampleCount; ++SampleIdx)
	{
		int16 SampleVal = 0;
		FMemory::Memcpy(&SampleVal, PcmScratchBuffer + SampleIdx * 2, sizeof(int16));
		const double Norm = static_cast<double>(SampleVal) / 32768.0;
		EnergyAccum += Norm * Norm;
	}

	const float RmsAmplitude = (SampleCount > 0)
		? static_cast<float>(FMath::Sqrt(EnergyAccum / static_cast<double>(SampleCount)))
		: 0.0f;

	TArray<uint8> DecodedPcm;
	if (SampleBytesToMeasure > 0)
	{
		DecodedPcm.Append(PcmScratchBuffer, SampleBytesToMeasure);
	}
	OnTacticalVoiceFrame.Broadcast(SpeakerSlot, RmsAmplitude, DecodedPcm);

	if (RelayHopCount == 0 && VoiceUdpSocket != nullptr)
	{
		TArray<uint8> ForwardedFrame(PacketData, BytesRead);
		ForwardedFrame[2] = 1;
		RelayRawDatagramToPeers(VoiceUdpSocket, ForwardedFrame.GetData(), ForwardedFrame.Num(), SpeakerSlot, true);
	}
}

void UBattleshipVoiceAndPacketRelay::PollTacticalPingSocket()
{
	if (TacticalPingSocket == nullptr)
	{
		return;
	}

	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSub == nullptr)
	{
		return;
	}

	uint32 PendingBytes = 0;
	uint8 RecvData[1500];
	while (TacticalPingSocket->HasPendingData(PendingBytes))
	{
		TSharedRef<FInternetAddr> SenderAddr = SocketSub->CreateInternetAddr();
		int32 BytesRead = 0;
		if (!TacticalPingSocket->RecvFrom(RecvData, sizeof(RecvData), BytesRead, *SenderAddr) || BytesRead < 6)
		{
			continue;
		}

		const uint8 FrameOpcode = RecvData[0];
		if (FrameOpcode == DiagnosticEchoRequestOpcode)
		{
			SendPeerDiagnosticEcho(RecvData, BytesRead, SenderAddr);
		}
		else if (FrameOpcode == TacticalPingOpcode)
		{
			const FIPv4Endpoint SenderEndpoint(SenderAddr.ToSharedPtr());
			UnpackTacticalPingFrame(RecvData, BytesRead, SenderEndpoint);
		}
	}
}

bool UBattleshipVoiceAndPacketRelay::UnpackTacticalPingFrame(
	const uint8* FrameData,
	int32 BytesRead,
	const FIPv4Endpoint& SenderEndpoint)
{
	(void)SenderEndpoint;

	constexpr int32 HeaderOffset = 10;
	if (FrameData == nullptr || BytesRead < HeaderOffset)
	{
		return false;
	}

	const int32 SenderSlot = static_cast<int32>(FrameData[1]);
	const uint8 HopTag = FrameData[2];
	const int32 GridX = static_cast<int32>(static_cast<int16>((static_cast<uint16>(FrameData[4])) | (static_cast<uint16>(FrameData[5]) << 8)));
	const int32 GridY = static_cast<int32>(static_cast<int16>((static_cast<uint16>(FrameData[6])) | (static_cast<uint16>(FrameData[7]) << 8)));

	uint16 HeaderLen = 0;
	FMemory::Memcpy(&HeaderLen, FrameData + 8, sizeof(uint16));

	uint8 PingPayloadBuf[128];
	FMemory::Memzero(PingPayloadBuf, sizeof(PingPayloadBuf));

	const int32 ClampedLen = FMath::Clamp<int32>(HeaderLen, 0, sizeof(PingPayloadBuf));
	if (BytesRead < HeaderOffset + ClampedLen)
	{
		return false;
	}

	if (ClampedLen > 0)
	{
		FMemory::Memcpy(PingPayloadBuf, FrameData + HeaderOffset, ClampedLen);
	}

	ANSICHAR CalloutAnsi[129];
	FMemory::Memzero(CalloutAnsi, sizeof(CalloutAnsi));
	if (ClampedLen > 0)
	{
		FMemory::Memcpy(CalloutAnsi, PingPayloadBuf, ClampedLen);
	}

	const FString CalloutText = UTF8_TO_TCHAR(CalloutAnsi);
	OnTacticalMapPingReceived.Broadcast(SenderSlot, GridX, GridY, CalloutText);

	if (HopTag == 0 && TacticalPingSocket != nullptr)
	{
		TArray<uint8> ForwardCopy(FrameData, HeaderOffset + ClampedLen);
		ForwardCopy[2] = 1;
		RelayRawDatagramToPeers(TacticalPingSocket, ForwardCopy.GetData(), ForwardCopy.Num(), SenderSlot, false);
	}

	return true;
}

void UBattleshipVoiceAndPacketRelay::SendPeerDiagnosticEcho(
	const uint8* RecvData,
	int32 BytesRead,
	const TSharedRef<FInternetAddr>& SenderAddr)
{
	if (TacticalPingSocket == nullptr || RecvData == nullptr || BytesRead < 6)
	{
		return;
	}

	uint16 EchoLen = 0;
	FMemory::Memcpy(&EchoLen, RecvData + 4, sizeof(uint16));

	TArray<uint8> EchoResponse;
	EchoResponse.SetNumUninitialized(6 + static_cast<int32>(EchoLen));
	FMemory::Memcpy(EchoResponse.GetData(), RecvData, 6);
	EchoResponse[0] = DiagnosticEchoReplyOpcode;

	uint8* ReplyBuf = EchoResponse.GetData() + 6;
	FMemory::Memcpy(ReplyBuf, RecvData + 6, EchoLen);

	int32 BytesSent = 0;
	TacticalPingSocket->SendTo(EchoResponse.GetData(), EchoResponse.Num(), BytesSent, *SenderAddr);
}

bool UBattleshipVoiceAndPacketRelay::ReadFramedPeerHandshake(FSocket* ClientSocket, int32 FrameLen, int32& OutPeerSlot)
{
	OutPeerSlot = -1;

	if (ClientSocket == nullptr || !(FrameLen > 0 && FrameLen <= 4096))
	{
		return false;
	}

	uint32 PendingBytes = 0;
	if (!ClientSocket->HasPendingData(PendingBytes) || PendingBytes < static_cast<uint32>(FrameLen))
	{
		return false;
	}

	TArray<uint8> HandshakeBytes;
	HandshakeBytes.SetNumZeroed(FrameLen);

	int32 BytesRead = 0;
	if (!ClientSocket->Recv(HandshakeBytes.GetData(), FrameLen, BytesRead) || BytesRead != FrameLen)
	{
		return false;
	}

	FMemoryReader Reader(HandshakeBytes, true);
	uint32 WireMagic = 0;
	int32 DeclaredSlot = -1;
	int32 PeerVoicePort = 0;
	Reader << WireMagic;
	Reader << DeclaredSlot;
	Reader << PeerVoicePort;

	if (Reader.IsError() || WireMagic != RelayHandshakeMagic || DeclaredSlot < 0 || DeclaredSlot >= MaxRelayPeerSlots)
	{
		return false;
	}

	OutPeerSlot = DeclaredSlot;
	return true;
}

void UBattleshipVoiceAndPacketRelay::PollTcpControlConnections()
{
	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	for (int32 Index = TcpControlPeers.Num() - 1; Index >= 0; --Index)
	{
		FTcpPeerStream& PeerConn = TcpControlPeers[Index];
		if (PeerConn.Socket == nullptr || PeerConn.Socket->GetConnectionState() == SCS_ConnectionError)
		{
			if (PeerConn.Socket != nullptr)
			{
				PeerConn.Socket->Close();
				if (SocketSub != nullptr)
				{
					SocketSub->DestroySocket(PeerConn.Socket);
				}
			}
			TcpControlPeers.RemoveAt(Index);
			continue;
		}

		uint32 PendingDataSize = 0;
		while (PeerConn.Socket->HasPendingData(PendingDataSize) && PendingDataSize >= 5)
		{
			uint8 StreamHeader[5] = {};
			int32 HeaderBytesRead = 0;
			if (!PeerConn.Socket->Recv(StreamHeader, sizeof(StreamHeader), HeaderBytesRead) || HeaderBytesRead != sizeof(StreamHeader))
			{
				break;
			}

			const uint8 StreamTag = StreamHeader[0];
			int32 DeclaredStreamBytes = 0;
			FMemory::Memcpy(&DeclaredStreamBytes, StreamHeader + 1, sizeof(int32));

			if (StreamTag == TcpHandshakeTag)
			{
				int32 HandshakeSlot = -1;
				if (ReadFramedPeerHandshake(PeerConn.Socket, DeclaredStreamBytes, HandshakeSlot))
				{
					PeerConn.PeerSlot = HandshakeSlot;
					PeerConn.bHandshakeComplete = true;
				}
				continue;
			}

			TArray<uint8> FrameBuffer;
			FrameBuffer.SetNumUninitialized(DeclaredStreamBytes);

			int32 BodyBytesRead = 0;
			if (DeclaredStreamBytes > 0
				&& PeerConn.Socket->Recv(FrameBuffer.GetData(), DeclaredStreamBytes, BodyBytesRead)
				&& BodyBytesRead == DeclaredStreamBytes)
			{
				if (StreamTag == TcpBundleStreamTag)
				{
					UnpackNestedMeshBundle(FrameBuffer.GetData(), BodyBytesRead);
				}
				else if (StreamTag == TcpOverlayStreamTag)
				{
					DecodeTacticalOverlayChunk(FrameBuffer.GetData(), BodyBytesRead);
				}
			}
			else
			{
				break;
			}
		}
	}
}

void UBattleshipVoiceAndPacketRelay::UnpackNestedMeshBundle(const uint8* Data, int32 Len)
{
	if (Data == nullptr || Len <= 0)
	{
		return;
	}

	int32 Cursor = 0;
	while (Cursor + 3 <= Len)
	{
		const uint8 SubFrameTag = Data[Cursor];
		uint16 SubFrameLen = 0;
		FMemory::Memcpy(&SubFrameLen, Data + Cursor + 1, sizeof(uint16));

		const int32 PayloadOffset = Cursor + 3;
		const int32 SubLenInt = static_cast<int32>(SubFrameLen);
		if (PayloadOffset + SubLenInt > Len)
		{
			break;
		}

		const uint8* SubPayload = Data + PayloadOffset;
		if (SubFrameTag == 0x7F)
		{
			UnpackNestedMeshBundle(SubPayload, SubLenInt);
		}
		else if (SubFrameTag == 0x21)
		{
			int32 DecodedRate = 0;
			int32 DecodedChannels = 0;
			DecodeAudioCodecHeader(SubPayload, SubLenInt, DecodedRate, DecodedChannels);
		}
		else if (SubFrameTag == 0x22)
		{
			ProcessVoiceAudioPacket(SubPayload, SubLenInt);
		}
		else if (SubFrameTag == 0x31)
		{
			DecodeTacticalOverlayChunk(SubPayload, SubLenInt);
		}

		Cursor = PayloadOffset + SubLenInt;
	}
}

bool UBattleshipVoiceAndPacketRelay::DecodeTacticalOverlayChunk(const uint8* ChunkData, int32 ChunkLen)
{
	if (ChunkData == nullptr || ChunkLen < 8)
	{
		return false;
	}

	uint16 OverlaySpan = 0;
	uint16 UncompressedBytes = 0;
	uint32 ExpectedChecksum = 0;
	FMemory::Memcpy(&OverlaySpan, ChunkData, sizeof(uint16));
	FMemory::Memcpy(&UncompressedBytes, ChunkData + 2, sizeof(uint16));
	FMemory::Memcpy(&ExpectedChecksum, ChunkData + 4, sizeof(uint32));

	if (OverlaySpan == 0 || OverlaySpan > 64 || UncompressedBytes == 0)
	{
		return false;
	}

	const SIZE_T ChunkCapacity = static_cast<SIZE_T>(FMath::Clamp<int32>(UncompressedBytes, 16, 16384));
	uint8* WorkBuf = static_cast<uint8*>(FMemory::Malloc(ChunkCapacity));
	if (WorkBuf == nullptr)
	{
		return false;
	}
	FMemory::Memzero(WorkBuf, ChunkCapacity);

	SIZE_T WritePos = 0;
	int32 ReadPos = 8;
	while (ReadPos + 1 < ChunkLen && WritePos < ChunkCapacity)
	{
		const uint8 RunCount = ChunkData[ReadPos];
		const uint8 CellValue = ChunkData[ReadPos + 1];
		ReadPos += 2;

		for (uint8 Step = 0; Step < RunCount && WritePos < ChunkCapacity; ++Step)
		{
			WorkBuf[WritePos++] = CellValue;
		}
	}

	bool bDecodedOk = false;
	const uint32 ComputedChecksum = FCrc::MemCrc32(WorkBuf, static_cast<int32>(WritePos));
	if (ComputedChecksum != ExpectedChecksum)
	{
		FMemory::Free(WorkBuf);
		bDecodedOk = false;
	}
	else
	{
		LatestOverlayDimension = static_cast<int32>(OverlaySpan);
		LatestDecodedOverlay.Reset(static_cast<int32>(WritePos));
		LatestDecodedOverlay.Append(WorkBuf, static_cast<int32>(WritePos));
		OnTacticalOverlayUpdated.Broadcast(LatestOverlayDimension, LatestDecodedOverlay);
		bDecodedOk = true;
	}

	if (WorkBuf != nullptr)
	{
		FMemory::Free(WorkBuf);
	}

	return bDecodedOk;
}

bool UBattleshipVoiceAndPacketRelay::RegisterRelayPeerEndpoint(
	int32 PeerSlot,
	const FString& PeerAddress,
	int32 VoicePort,
	int32 TacticalPort)
{
	if (PeerSlot < 0 || PeerSlot >= MaxRelayPeerSlots || PeerAddress.IsEmpty())
	{
		return false;
	}

	FIPv4Address ParsedIp = FIPv4Address::InternalLoopback;
	if (!PeerAddress.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
	{
		if (!FIPv4Address::Parse(PeerAddress, ParsedIp))
		{
			return false;
		}
	}

	FRelayPeerTarget Target;
	Target.SlotIndex = PeerSlot;
	Target.VoiceEndpoint = FIPv4Endpoint(ParsedIp, static_cast<uint16>(FMath::Clamp(VoicePort, 1024, 65535)));
	Target.TacticalEndpoint = FIPv4Endpoint(ParsedIp, static_cast<uint16>(FMath::Clamp(TacticalPort, 1024, 65535)));
	Target.bForwardEnabled = true;

	RelayTargets.Add(PeerSlot, Target);
	return true;
}

void UBattleshipVoiceAndPacketRelay::UnregisterRelayPeer(int32 PeerSlot)
{
	RelayTargets.Remove(PeerSlot);
}

void UBattleshipVoiceAndPacketRelay::SyncRelayTargetsFromMesh()
{
	const UGameInstance* GameInst = GetGameInstance();
	const UBattleshipP2PSubsystem* MeshSubsystem = GameInst ? GameInst->GetSubsystem<UBattleshipP2PSubsystem>() : nullptr;
	if (MeshSubsystem == nullptr)
	{
		return;
	}

	const int32 LocalSlot = MeshSubsystem->GetLocalSlot();
	const TArray<FBattleshipPeerDescriptor> Descriptors = MeshSubsystem->GetPeerDescriptors();
	for (const FBattleshipPeerDescriptor& Peer : Descriptors)
	{
		if (Peer.PeerSlot == LocalSlot || Peer.bIsBot || Peer.EndpointAddress.IsEmpty())
		{
			continue;
		}

		const int32 SlotOffset = FMath::Clamp(Peer.PeerSlot, 0, MaxRelayPeerSlots - 1);
		RegisterRelayPeerEndpoint(Peer.PeerSlot, Peer.EndpointAddress, 27791 + SlotOffset, 27792 + SlotOffset);
	}
}

void UBattleshipVoiceAndPacketRelay::RelayRawDatagramToPeers(
	FSocket* SourceSocket,
	const uint8* PacketBytes,
	int32 NumBytes,
	int32 ExcludedSlot,
	bool bUseVoiceEndpoint)
{
	if (SourceSocket == nullptr || PacketBytes == nullptr || NumBytes <= 0)
	{
		return;
	}

	for (const TPair<int32, FRelayPeerTarget>& Pair : RelayTargets)
	{
		if (Pair.Key == ExcludedSlot || !Pair.Value.bForwardEnabled)
		{
			continue;
		}

		const FIPv4Endpoint& DestEndpoint = bUseVoiceEndpoint ? Pair.Value.VoiceEndpoint : Pair.Value.TacticalEndpoint;
		TSharedRef<FInternetAddr> DestAddr = DestEndpoint.ToInternetAddr();
		int32 BytesSent = 0;
		SourceSocket->SendTo(PacketBytes, NumBytes, BytesSent, *DestAddr);
	}
}

bool UBattleshipVoiceAndPacketRelay::BroadcastVoicePcmFrame(int32 SpeakerSlot, const TArray<uint8>& PcmSamples)
{
	if (VoiceUdpSocket == nullptr || SpeakerSlot < 0 || SpeakerSlot >= MaxRelayPeerSlots || PcmSamples.Num() <= 0)
	{
		return false;
	}

	const uint16 ClampedBytes = static_cast<uint16>(FMath::Clamp(PcmSamples.Num(), 1, 320));
	const uint16 SeqLow = static_cast<uint16>(VoiceSequenceCounter++ & 0xFFFFu);

	FBufferArchive Packet;
	uint8 Opcode = VoiceFrameOpcode;
	uint8 SlotByte = static_cast<uint8>(SpeakerSlot);
	uint8 HopCount = 0;
	uint8 CodecId = 1;
	uint16 SeqCopy = SeqLow;
	uint16 ByteCount = ClampedBytes;

	Packet << Opcode;
	Packet << SlotByte;
	Packet << HopCount;
	Packet << CodecId;
	Packet << SeqCopy;
	Packet << ByteCount;
	Packet.Serialize(const_cast<uint8*>(PcmSamples.GetData()), static_cast<int32>(ClampedBytes));

	RelayRawDatagramToPeers(VoiceUdpSocket, Packet.GetData(), Packet.Num(), SpeakerSlot, true);
	return true;
}

bool UBattleshipVoiceAndPacketRelay::SendTacticalPingMarker(
	int32 SenderSlot,
	int32 GridX,
	int32 GridY,
	const FString& CalloutText)
{
	if (TacticalPingSocket == nullptr || SenderSlot < 0 || SenderSlot >= MaxRelayPeerSlots)
	{
		return false;
	}

	const FTCHARToUTF8 CalloutUtf8(*CalloutText.Left(96));
	const uint16 TextBytes = static_cast<uint16>(FMath::Clamp(CalloutUtf8.Length(), 0, 120));

	uint8 Header[10];
	FMemory::Memzero(Header, sizeof(Header));
	Header[0] = TacticalPingOpcode;
	Header[1] = static_cast<uint8>(SenderSlot);
	Header[2] = 0;
	const int16 ClampedX = static_cast<int16>(FMath::Clamp(GridX, -1024, 1024));
	const int16 ClampedY = static_cast<int16>(FMath::Clamp(GridY, -1024, 1024));
	FMemory::Memcpy(Header + 4, &ClampedX, sizeof(int16));
	FMemory::Memcpy(Header + 6, &ClampedY, sizeof(int16));
	FMemory::Memcpy(Header + 8, &TextBytes, sizeof(uint16));

	TArray<uint8> Datagram;
	Datagram.Append(Header, sizeof(Header));
	if (TextBytes > 0)
	{
		Datagram.Append(reinterpret_cast<const uint8*>(CalloutUtf8.Get()), static_cast<int32>(TextBytes));
	}

	RelayRawDatagramToPeers(TacticalPingSocket, Datagram.GetData(), Datagram.Num(), SenderSlot, false);
	return true;
}

bool UBattleshipVoiceAndPacketRelay::SendDiagnosticEchoProbe(
	const FString& TargetAddress,
	int32 TargetPort,
	const TArray<uint8>& EchoPayload)
{
	if (TacticalPingSocket == nullptr || TargetAddress.IsEmpty())
	{
		return false;
	}

	FIPv4Address RemoteIp = FIPv4Address::InternalLoopback;
	if (!TargetAddress.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
	{
		if (!FIPv4Address::Parse(TargetAddress, RemoteIp))
		{
			return false;
		}
	}

	const uint16 ClampedLen = static_cast<uint16>(FMath::Clamp(EchoPayload.Num(), 0, 1024));
	TArray<uint8> ProbeFrame;
	ProbeFrame.SetNumZeroed(6 + static_cast<int32>(ClampedLen));
	ProbeFrame[0] = DiagnosticEchoRequestOpcode;
	ProbeFrame[1] = 1;
	FMemory::Memcpy(ProbeFrame.GetData() + 4, &ClampedLen, sizeof(uint16));
	if (ClampedLen > 0)
	{
		FMemory::Memcpy(ProbeFrame.GetData() + 6, EchoPayload.GetData(), static_cast<int32>(ClampedLen));
	}

	const FIPv4Endpoint RemoteEndpoint(RemoteIp, static_cast<uint16>(FMath::Clamp(TargetPort, 1, 65535)));
	TSharedRef<FInternetAddr> RemoteAddr = RemoteEndpoint.ToInternetAddr();
	int32 BytesSent = 0;
	return TacticalPingSocket->SendTo(ProbeFrame.GetData(), ProbeFrame.Num(), BytesSent, *RemoteAddr);
}

bool UBattleshipVoiceAndPacketRelay::TransmitOverlayBundleToPeer(
	const FString& TargetAddress,
	int32 TargetTcpPort,
	int32 GridSpan,
	const TArray<uint8>& RawOverlayCells)
{
	if (TargetAddress.IsEmpty() || GridSpan <= 0 || GridSpan > 64 || RawOverlayCells.Num() <= 0)
	{
		return false;
	}

	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSub == nullptr)
	{
		return false;
	}

	FIPv4Address RemoteIp = FIPv4Address::InternalLoopback;
	if (!TargetAddress.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
	{
		if (!FIPv4Address::Parse(TargetAddress, RemoteIp))
		{
			return false;
		}
	}

	FSocket* OutgoingTcp = SocketSub->CreateSocket(NAME_Stream, TEXT("BattleshipOverlayBundleClient"), FNetworkProtocolTypes::IPv4);
	if (OutgoingTcp == nullptr)
	{
		return false;
	}

	const FIPv4Endpoint RemoteEndpoint(RemoteIp, static_cast<uint16>(FMath::Clamp(TargetTcpPort, 1, 65535)));
	TSharedRef<FInternetAddr> RemoteAddr = RemoteEndpoint.ToInternetAddr();
	if (!OutgoingTcp->Connect(*RemoteAddr))
	{
		OutgoingTcp->Close();
		SocketSub->DestroySocket(OutgoingTcp);
		return false;
	}

	TArray<uint8> RleCompressed;
	int32 Cursor = 0;
	while (Cursor < RawOverlayCells.Num())
	{
		const uint8 Value = RawOverlayCells[Cursor];
		uint8 RunLen = 1;
		while (Cursor + RunLen < RawOverlayCells.Num() && RawOverlayCells[Cursor + RunLen] == Value && RunLen < 255)
		{
			++RunLen;
		}
		RleCompressed.Add(RunLen);
		RleCompressed.Add(Value);
		Cursor += RunLen;
	}

	const uint16 SpanWord = static_cast<uint16>(GridSpan);
	const uint16 RawSizeWord = static_cast<uint16>(FMath::Clamp(RawOverlayCells.Num(), 1, 16384));
	const uint32 ChecksumWord = FCrc::MemCrc32(RawOverlayCells.GetData(), static_cast<int32>(RawSizeWord));

	TArray<uint8> OverlayChunk;
	OverlayChunk.SetNumZeroed(8);
	FMemory::Memcpy(OverlayChunk.GetData(), &SpanWord, sizeof(uint16));
	FMemory::Memcpy(OverlayChunk.GetData() + 2, &RawSizeWord, sizeof(uint16));
	FMemory::Memcpy(OverlayChunk.GetData() + 4, &ChecksumWord, sizeof(uint32));
	OverlayChunk.Append(RleCompressed);

	const uint16 SubLen = static_cast<uint16>(OverlayChunk.Num());
	TArray<uint8> SubBundle;
	SubBundle.Add(0x31);
	SubBundle.AddZeroed(2);
	FMemory::Memcpy(SubBundle.GetData() + 1, &SubLen, sizeof(uint16));
	SubBundle.Append(OverlayChunk);

	uint8 TcpStreamHeader[5] = {};
	TcpStreamHeader[0] = TcpBundleStreamTag;
	const int32 TotalStreamLen = SubBundle.Num();
	FMemory::Memcpy(TcpStreamHeader + 1, &TotalStreamLen, sizeof(int32));

	TArray<uint8> WireStream;
	WireStream.Append(TcpStreamHeader, sizeof(TcpStreamHeader));
	WireStream.Append(SubBundle);

	int32 SentBytes = 0;
	const bool bSentOk = OutgoingTcp->Send(WireStream.GetData(), WireStream.Num(), SentBytes);
	OutgoingTcp->Close();
	SocketSub->DestroySocket(OutgoingTcp);
	return bSentOk && SentBytes == WireStream.Num();
}

float UBattleshipVoiceAndPacketRelay::GetPeerLastVoiceAgeSeconds(int32 PeerSlot) const
{
	if (const double* FoundTimestamp = PeerLastVoiceTimestamp.Find(PeerSlot))
	{
		return static_cast<float>(FMath::Max(0.0, FPlatformTime::Seconds() - *FoundTimestamp));
	}
	return -1.0f;
}