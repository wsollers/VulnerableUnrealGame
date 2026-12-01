#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

#include "P2PPeerNode.h"
#include "../Core/ProfileAndConfig.h"

#ifdef WITH_ENGINE
#include "CoreMinimal.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#ifdef WITH_ENGINE
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Battleship
{

namespace
{

constexpr uintptr_t kInvalidSocketHandle = ~static_cast<uintptr_t>(0);
constexpr uint64_t kPeerTimeoutThresholdMs = 8000;

struct WinsockRuntime
{
    bool initialized = false;

    WinsockRuntime()
    {
        WSADATA wsaData{};
        initialized = (WSAStartup(MAKEWORD(2, 2), &wsaData) == 0);
    }

    ~WinsockRuntime()
    {
        if (initialized)
        {
            WSACleanup();
        }
    }
};

bool EnsureWinsockInitialized()
{
    static WinsockRuntime sRuntime;
    return sRuntime.initialized;
}

#pragma pack(push, 1)
struct DiscoveryQueryPayload
{
    uint16_t requesterPort = 0;
};

struct DiscoveryBeaconPayload
{
    uint16_t hostPort = DEFAULT_P2P_PORT;
    uint8_t ruleMode = 0;
    uint8_t currentPlayers = 1;
    uint8_t maxPlayers = MAX_PLAYERS;
    uint8_t phase = 0;
    char sessionTitle[64]{};
};

struct JoinRequestPayload
{
    uint32_t peerId = 0;
    uint16_t listenPort = 0;
    char playerName[64]{};
};

struct JoinAcceptPayload
{
    uint8_t assignedSlot = 0;
    uint8_t ruleMode = 0;
    uint8_t phase = 0;
    char sessionTitle[64]{};
};

struct LobbyStatePayload
{
    uint8_t slot = 0;
    uint8_t ready = 0;
    uint8_t ruleMode = 0;
};

struct StartBattlePayload
{
    uint8_t activeTurnSlot = 0;
    int32_t shotsRemaining = 1;
};

struct FireShotRequestPayload
{
    uint8_t shooterSlot = 0;
    uint8_t targetSlot = 0;
    int32_t x = 0;
    int32_t y = 0;
};
#pragma pack(pop)

void TriggerShotCallbacks(
    const ShotRecord& rec,
    const BattleshipGameLogic& game,
    uint8_t localSlot,
    const P2PPeerNode::ShotEventCallback& onShotEvent,
    const P2PPeerNode::SoundCueCallback& onSoundCue)
{
    if (onShotEvent)
    {
        onShotEvent(rec);
    }

    if (onSoundCue)
    {
        if (rec.outcome == EShotOutcome::Miss)
        {
            onSoundCue(ESoundCue::WaterSplash);
        }
        else if (rec.outcome == EShotOutcome::Hit)
        {
            onSoundCue(ESoundCue::ExplosionHit);
        }
        else if (rec.outcome == EShotOutcome::Sunk || rec.outcome == EShotOutcome::PlayerEliminated)
        {
            onSoundCue(ESoundCue::ShipSinking);
        }

        if (game.GetPhase() == EMatchPhase::GameOver)
        {
            if (game.GetWinnerSlot() == static_cast<int>(localSlot))
            {
                onSoundCue(ESoundCue::VictoryFanfare);
            }
            else
            {
                onSoundCue(ESoundCue::DefeatHorn);
            }
        }
    }
}

std::vector<PeerEndpointRecord> BuildEndpointRecords(
    const BattleshipGameLogic& game,
    uint8_t localSlot,
    uint16_t boundPort,
    const std::map<uint32_t, ConnectedPeer>& peers)
{
    std::vector<PeerEndpointRecord> records;
    for (int s = 0; s < MAX_PLAYERS; ++s)
    {
        const PlayerSlotInfo& p = game.GetPlayer(static_cast<uint8_t>(s));
        if (!p.occupied)
        {
            continue;
        }

        PeerEndpointRecord rec{};
        rec.slot = static_cast<uint8_t>(s);
        rec.peerId = p.peerId;
        rec.isBot = p.isBot ? 1 : 0;
        rec.ready = p.ready ? 1 : 0;
        rec.placementDone = p.placementDone ? 1 : 0;
        std::snprintf(rec.playerName, sizeof(rec.playerName), "%s", p.playerName);

        if (static_cast<uint8_t>(s) == localSlot)
        {
            std::snprintf(rec.ipAddress, sizeof(rec.ipAddress), "127.0.0.1");
            rec.port = boundPort;
        }
        else if (p.isBot)
        {
            std::snprintf(rec.ipAddress, sizeof(rec.ipAddress), "0.0.0.0");
            rec.port = 0;
        }
        else
        {
            auto it = peers.find(p.peerId);
            if (it != peers.end())
            {
                std::snprintf(rec.ipAddress, sizeof(rec.ipAddress), "%s", it->second.ip.c_str());
                rec.port = it->second.port;
            }
            else
            {
                for (const auto& kv : peers)
                {
                    if (kv.second.slot == static_cast<uint8_t>(s))
                    {
                        std::snprintf(rec.ipAddress, sizeof(rec.ipAddress), "%s", kv.second.ip.c_str());
                        rec.port = kv.second.port;
                        break;
                    }
                }
            }
        }

        records.push_back(rec);
    }
    return records;
}

} // namespace

P2PPeerNode::P2PPeerNode() = default;

P2PPeerNode::~P2PPeerNode()
{
    StopNode();
}

bool P2PPeerNode::StartNode(uint16_t preferredPort, const std::string& playerName)
{
    if (running_)
    {
        StopNode();
    }

    if (!EnsureWinsockInitialized())
    {
        return false;
    }

    localName_ = playerName.empty() ? "Commander" : playerName;
    if (localPeerId_ == 0)
    {
        localPeerId_ = P2PProtocol::GeneratePeerId();
    }

    SOCKET mainSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (mainSock == INVALID_SOCKET)
    {
        return false;
    }

    BOOL broadcastEnable = TRUE;
    setsockopt(mainSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&broadcastEnable), sizeof(broadcastEnable));

    int sockBufBytes = 262144;
    setsockopt(mainSock, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&sockBufBytes), sizeof(sockBufBytes));
    setsockopt(mainSock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sockBufBytes), sizeof(sockBufBytes));

    u_long nonBlocking = 1;
    ioctlsocket(mainSock, FIONBIO, &nonBlocking);

    uint16_t startPort = (preferredPort == 0) ? DEFAULT_P2P_PORT : preferredPort;
    uint16_t maxPort = std::max<uint16_t>(
        static_cast<uint16_t>(startPort + 15),
        static_cast<uint16_t>(DEFAULT_P2P_PORT + 15));

    bool bound = false;
    for (uint16_t candidatePort = startPort; candidatePort <= maxPort; ++candidatePort)
    {
        sockaddr_in bindAddr{};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
        bindAddr.sin_port = htons(candidatePort);

        if (bind(mainSock, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr)) == 0)
        {
            boundPort_ = candidatePort;
            bound = true;
            break;
        }
    }

    if (!bound)
    {
        closesocket(mainSock);
        return false;
    }

    udpSocket_ = static_cast<uintptr_t>(mainSock);

    SOCKET discSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (discSock != INVALID_SOCKET)
    {
        BOOL reuseAddr = TRUE;
        setsockopt(discSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuseAddr), sizeof(reuseAddr));
        setsockopt(discSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&broadcastEnable), sizeof(broadcastEnable));
        ioctlsocket(discSock, FIONBIO, &nonBlocking);

        sockaddr_in discAddr{};
        discAddr.sin_family = AF_INET;
        discAddr.sin_addr.s_addr = htonl(INADDR_ANY);
        discAddr.sin_port = htons(DISCOVERY_PORT);

        if (bind(discSock, reinterpret_cast<const sockaddr*>(&discAddr), sizeof(discAddr)) == 0)
        {
            discoverySocket_ = static_cast<uintptr_t>(discSock);
        }
        else
        {
            closesocket(discSock);
            discoverySocket_ = kInvalidSocketHandle;
        }
    }

    game_.ResetMatch(EGameRuleMode::IndividualClassic);
    peers_.clear();
    discoveredSessions_.clear();
    lastCachedPeer_ = nullptr;
    localSlot_ = 0;
    telemetryEndpoint_ = ProfileAndConfig::ReadTelemetryEndpointFromEnv();
    heartbeatAccum_ = 0.0f;
    discoveryAccum_ = 0.0f;
    botThinkAccum_ = 0.0f;
    running_ = true;

    return true;
}

void P2PPeerNode::StopNode()
{
    if (running_ && !peers_.empty())
    {
        auto leavePkt = P2PProtocol::BuildPacket(
            EPacketType::PeerLeave,
            localSlot_,
            localPeerId_,
            sequenceCounter_++,
            nullptr,
            0);
        BroadcastToMesh(leavePkt);
    }

    if (udpSocket_ != kInvalidSocketHandle)
    {
        closesocket(static_cast<SOCKET>(udpSocket_));
        udpSocket_ = kInvalidSocketHandle;
    }

    if (discoverySocket_ != kInvalidSocketHandle)
    {
        closesocket(static_cast<SOCKET>(discoverySocket_));
        discoverySocket_ = kInvalidSocketHandle;
    }

    running_ = false;
    boundPort_ = 0;
    peers_.clear();
    discoveredSessions_.clear();
    lastCachedPeer_ = nullptr;
}

void P2PPeerNode::HostNewLobby(EGameRuleMode mode, const std::string& sessionTitle)
{
    sessionTitle_ = sessionTitle.empty() ? "Naval Fleet Match" : sessionTitle;
    peers_.clear();
    lastCachedPeer_ = nullptr;
    localSlot_ = 0;

    game_.ResetMatch(mode);
    game_.AddOrUpdatePlayer(0, localPeerId_, localName_.c_str(), false);
    game_.SetPlayerReady(0, true);

    if (onStatus_)
    {
        onStatus_("Hosting lobby on port " + std::to_string(boundPort_));
    }
}

bool P2PPeerNode::JoinPeer(const std::string& hostIp, uint16_t hostPort)
{
    if (!running_ || hostIp.empty() || hostPort == 0)
    {
        return false;
    }

    peers_.clear();
    lastCachedPeer_ = nullptr;
    game_.ResetMatch(EGameRuleMode::IndividualClassic);

    JoinRequestPayload req{};
    req.peerId = localPeerId_;
    req.listenPort = boundPort_;
    std::snprintf(req.playerName, sizeof(req.playerName), "%s", localName_.c_str());

    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::JoinRequest,
        0xFF,
        localPeerId_,
        sequenceCounter_++,
        &req,
        sizeof(req));

    SendToEndpoint(hostIp, hostPort, pkt);
    return true;
}

void P2PPeerNode::BroadcastDiscoveryQuery()
{
    if (!running_)
    {
        return;
    }

    DiscoveryQueryPayload query{};
    query.requesterPort = boundPort_;

    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::DiscoveryQuery,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        &query,
        sizeof(query));

    SendToEndpoint("255.255.255.255", DISCOVERY_PORT, pkt);
    SendToEndpoint("127.0.0.1", DISCOVERY_PORT, pkt);

    for (uint16_t port = DEFAULT_P2P_PORT; port <= DEFAULT_P2P_PORT + 15; ++port)
    {
        if (port != boundPort_)
        {
            SendToEndpoint("127.0.0.1", port, pkt);
        }
    }
}

void P2PPeerNode::PollNetwork(float deltaSeconds)
{
    if (!running_)
    {
        return;
    }

    auto drainSocket = [this](uintptr_t sockHandle) {
        if (sockHandle == kInvalidSocketHandle)
        {
            return;
        }
        SOCKET sock = static_cast<SOCKET>(sockHandle);
        uint8_t recvBuf[MAX_PACKET_BYTES];

        for (int iter = 0; iter < 256; ++iter)
        {
            sockaddr_in senderAddr{};
            int addrLen = sizeof(senderAddr);
            int bytesRead = recvfrom(
                sock,
                reinterpret_cast<char*>(recvBuf),
                static_cast<int>(sizeof(recvBuf)),
                0,
                reinterpret_cast<sockaddr*>(&senderAddr),
                &addrLen);

            if (bytesRead <= 0)
            {
                break;
            }

            char ipBuf[64]{};
            inet_ntop(AF_INET, &senderAddr.sin_addr, ipBuf, sizeof(ipBuf));
            uint16_t senderPort = ntohs(senderAddr.sin_port);
            HandleIncomingPacket(recvBuf, static_cast<size_t>(bytesRead), ipBuf, senderPort);
        }
    };

    drainSocket(discoverySocket_);
    drainSocket(udpSocket_);

    heartbeatAccum_ += deltaSeconds;
    if (heartbeatAccum_ >= 1.5f)
    {
        heartbeatAccum_ = 0.0f;
        if (!peers_.empty())
        {
            auto hbPayload = P2PProtocol::PackHeartbeatFrame(
                static_cast<uint32_t>(NowMs() & 0xFFFFFFFFu),
                static_cast<uint16_t>(peers_.size()),
                game_.GetPhase(),
                "mesh");
            auto hb = P2PProtocol::BuildPacket(
                EPacketType::Heartbeat,
                localSlot_,
                localPeerId_,
                sequenceCounter_++,
                hbPayload.data(),
                hbPayload.size());
            BroadcastToMesh(hb);
        }
    }

    CheckPeerTimeouts();
    ProcessBotTurns(deltaSeconds);
}

bool P2PPeerNode::AddBotOpponent()
{
    if (!IsLobbyLeader() || game_.GetPhase() != EMatchPhase::Lobby)
    {
        return false;
    }

    static const char* kBotNames[MAX_PLAYERS] = {
        "Bot Alpha",
        "Bot Bravo",
        "Bot Charlie",
        "Bot Delta",
        "Bot Echo",
        "Bot Foxtrot",
        "Bot Golf",
        "Bot Hotel"
    };

    int botCount = 0;
    for (int s = 0; s < MAX_PLAYERS; ++s)
    {
        if (game_.GetPlayer(static_cast<uint8_t>(s)).occupied &&
            game_.GetPlayer(static_cast<uint8_t>(s)).isBot)
        {
            ++botCount;
        }
    }

    uint32_t botPeerId = 0xB0700000u | (sequenceCounter_++ & 0xFFFFu);
    int slot = game_.AssignNextFreeSlot(botPeerId, kBotNames[botCount % MAX_PLAYERS], true);
    if (slot < 0)
    {
        return false;
    }

    game_.SetPlayerReady(static_cast<uint8_t>(slot), true);
    BroadcastPeerListSync();
    return true;
}

void P2PPeerNode::SetRuleModeAndSync(EGameRuleMode mode)
{
    if (!IsLobbyLeader() || game_.GetPhase() != EMatchPhase::Lobby)
    {
        return;
    }

    game_.SetRuleMode(mode);
    BroadcastPeerListSync();
}

void P2PPeerNode::SetLocalReady(bool ready)
{
    game_.SetPlayerReady(localSlot_, ready);

    LobbyStatePayload payload{};
    payload.slot = localSlot_;
    payload.ready = ready ? 1 : 0;
    payload.ruleMode = static_cast<uint8_t>(game_.GetRuleMode());

    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::LobbyStateSync,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        &payload,
        sizeof(payload));

    BroadcastToMesh(pkt);
    if (IsLobbyLeader())
    {
        BroadcastPeerListSync();
    }
}

bool P2PPeerNode::RequestStartMatch()
{
    if (!IsLobbyLeader() || !game_.CanStartMatch())
    {
        return false;
    }

    if (!game_.StartPlacementPhase())
    {
        return false;
    }

    auto records = BuildEndpointRecords(game_, localSlot_, boundPort_, peers_);
    auto payload = P2PProtocol::SerializePeerList(game_.GetRuleMode(), EMatchPhase::Placement, records);
    auto startPkt = P2PProtocol::BuildPacket(
        EPacketType::StartPlacement,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        payload.data(),
        payload.size());
    BroadcastToMesh(startPkt);

    for (int s = 0; s < MAX_PLAYERS; ++s)
    {
        const PlayerSlotInfo& p = game_.GetPlayer(static_cast<uint8_t>(s));
        if (p.occupied && p.isBot)
        {
            std::vector<ShipInstance> botShips = (game_.GetRuleMode() == EGameRuleMode::SharedOceanArena)
                ? game_.GetSharedBoard().GetPlayerShips(static_cast<uint8_t>(s))
                : game_.GetIndividualBoard(static_cast<uint8_t>(s)).GetPlayerShips(static_cast<uint8_t>(s));
            auto fleetPayload = P2PProtocol::SerializeFleet(static_cast<uint8_t>(s), botShips);
            auto fleetPkt = P2PProtocol::BuildPacket(
                EPacketType::FleetSync,
                localSlot_,
                localPeerId_,
                sequenceCounter_++,
                fleetPayload.data(),
                fleetPayload.size());
            BroadcastToMesh(fleetPkt);
        }
    }

    return true;
}

bool P2PPeerNode::SubmitLocalFleetPlacement()
{
    if (!game_.MarkPlacementComplete(localSlot_))
    {
        return false;
    }

    std::vector<ShipInstance> ships = (game_.GetRuleMode() == EGameRuleMode::SharedOceanArena)
        ? game_.GetSharedBoard().GetPlayerShips(localSlot_)
        : game_.GetIndividualBoard(localSlot_).GetPlayerShips(localSlot_);

    auto fleetPayload = P2PProtocol::SerializeFleet(localSlot_, ships);
    auto fleetPkt = P2PProtocol::BuildPacket(
        EPacketType::FleetSync,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        fleetPayload.data(),
        fleetPayload.size());
    BroadcastToMesh(fleetPkt);

    if (game_.AreAllPlacementsComplete())
    {
        game_.TryBeginBattlePhase();
        botThinkAccum_ = 0.0f;

        StartBattlePayload battlePayload{};
        battlePayload.activeTurnSlot = game_.GetActiveTurnSlot();
        battlePayload.shotsRemaining = game_.GetShotsRemainingInTurn();

        auto battlePkt = P2PProtocol::BuildPacket(
            EPacketType::StartBattle,
            localSlot_,
            localPeerId_,
            sequenceCounter_++,
            &battlePayload,
            sizeof(battlePayload));
        BroadcastToMesh(battlePkt);
    }

    return true;
}

bool P2PPeerNode::SendFireShot(uint8_t targetSlot, GridCoord coord)
{
    if (!game_.CanPlayerFire(localSlot_, targetSlot, coord))
    {
        return false;
    }

    if (IsLobbyLeader())
    {
        ShotRecord rec = game_.ExecuteShot(localSlot_, targetSlot, coord);
        if (rec.outcome == EShotOutcome::Invalid || rec.outcome == EShotOutcome::AlreadyShot)
        {
            return false;
        }

        botThinkAccum_ = 0.0f;
        TriggerShotCallbacks(rec, game_, localSlot_, onShotEvent_, onSoundCue_);

        auto payload = P2PProtocol::SerializeShotResult(
            rec,
            game_.GetActiveTurnSlot(),
            game_.GetShotsRemainingInTurn(),
            game_.GetWinnerSlot());
        auto pkt = P2PProtocol::BuildPacket(
            EPacketType::ShotResultBroadcast,
            localSlot_,
            localPeerId_,
            sequenceCounter_++,
            payload.data(),
            payload.size());
        BroadcastToMesh(pkt);
        return true;
    }

    FireShotRequestPayload req{};
    req.shooterSlot = localSlot_;
    req.targetSlot = targetSlot;
    req.x = coord.x;
    req.y = coord.y;

    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::FireShotRequest,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        &req,
        sizeof(req));
    BroadcastToMesh(pkt);
    return true;
}

void P2PPeerNode::SendChat(const std::string& text)
{
    if (text.empty())
    {
        return;
    }

    game_.AddChatMessage(localSlot_, localName_.c_str(), text.c_str());

    auto payload = P2PProtocol::SerializeChat(localSlot_, localName_.c_str(), text.c_str());
    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::ChatBroadcast,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        payload.data(),
        payload.size());
    BroadcastToMesh(pkt);
}

void P2PPeerNode::TransferFleetPresetToPeers(const std::string& presetName, const std::vector<ShipInstance>& ships)
{
    uint16_t nameLen = static_cast<uint16_t>(presetName.size());
    uint8_t shipCount = static_cast<uint8_t>(ships.size());

    std::vector<uint8_t> payload(3 + static_cast<size_t>(nameLen) + static_cast<size_t>(shipCount) * sizeof(ShipInstance));
    std::memcpy(payload.data(), &nameLen, sizeof(uint16_t));
    if (nameLen > 0)
    {
        std::memcpy(payload.data() + 2, presetName.data(), nameLen);
    }
    payload[2 + nameLen] = shipCount;
    if (shipCount > 0)
    {
        std::memcpy(payload.data() + 3 + nameLen, ships.data(), static_cast<size_t>(shipCount) * sizeof(ShipInstance));
    }

    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::PresetTransfer,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        payload.data(),
        payload.size());
    BroadcastToMesh(pkt);
}

bool P2PPeerNode::IsLobbyLeader() const
{
    if (peers_.empty())
    {
        return true;
    }

    for (int s = 0; s < MAX_PLAYERS; ++s)
    {
        const PlayerSlotInfo& p = game_.GetPlayer(static_cast<uint8_t>(s));
        if (p.occupied && p.connected && !p.isBot)
        {
            return static_cast<uint8_t>(s) == localSlot_;
        }
    }

    return true;
}

std::vector<ConnectedPeer> P2PPeerNode::GetConnectedPeers() const
{
    std::vector<ConnectedPeer> list;
    list.reserve(peers_.size());
    for (const auto& kv : peers_)
    {
        if (kv.second.active)
        {
            list.push_back(kv.second);
        }
    }
    return list;
}

void P2PPeerNode::HandleIncomingPacket(const uint8_t* data, size_t len, const std::string& fromIp, uint16_t fromPort)
{
    PacketHeader header{};
    if (!P2PProtocol::ParsePacketHeader(data, len, header))
    {
        return;
    }

    if (header.senderPeerId == localPeerId_)
    {
        return;
    }

    const uint8_t* payload = data + sizeof(PacketHeader);
    size_t payloadLen = header.payloadLength;

    auto knownIt = peers_.find(header.senderPeerId);
    if (knownIt != peers_.end())
    {
        knownIt->second.lastSeenMs = NowMs();
        knownIt->second.active = true;
        lastCachedPeer_ = &knownIt->second;
    }

    EPacketType pktType = static_cast<EPacketType>(header.type);
    switch (pktType)
    {
    case EPacketType::DiscoveryQuery:
    {
        if (game_.GetOccupiedPlayerCount() > 0 && IsLobbyLeader())
        {
            uint16_t replyPort = fromPort;
            if (payloadLen >= sizeof(DiscoveryQueryPayload))
            {
                DiscoveryQueryPayload q{};
                std::memcpy(&q, payload, sizeof(q));
                if (q.requesterPort != 0)
                {
                    replyPort = q.requesterPort;
                }
            }

            DiscoveryBeaconPayload beacon{};
            beacon.hostPort = boundPort_;
            beacon.ruleMode = static_cast<uint8_t>(game_.GetRuleMode());
            beacon.currentPlayers = static_cast<uint8_t>(game_.GetOccupiedPlayerCount());
            beacon.maxPlayers = MAX_PLAYERS;
            beacon.phase = static_cast<uint8_t>(game_.GetPhase());
            std::snprintf(beacon.sessionTitle, sizeof(beacon.sessionTitle), "%s", sessionTitle_.c_str());

            auto pkt = P2PProtocol::BuildPacket(
                EPacketType::DiscoveryBeacon,
                localSlot_,
                localPeerId_,
                sequenceCounter_++,
                &beacon,
                sizeof(beacon));
            SendToEndpoint(fromIp, replyPort, pkt);
        }
        break;
    }

    case EPacketType::DiscoveryBeacon:
    {
        if (payloadLen < sizeof(DiscoveryBeaconPayload))
        {
            break;
        }

        DiscoveryBeaconPayload beacon{};
        std::memcpy(&beacon, payload, sizeof(beacon));

        DiscoveredSession session{};
        session.hostIp = fromIp;
        session.hostPort = beacon.hostPort;
        session.sessionTitle = beacon.sessionTitle;
        session.ruleMode = static_cast<EGameRuleMode>(beacon.ruleMode);
        session.currentPlayers = beacon.currentPlayers;
        session.maxPlayers = beacon.maxPlayers;
        session.phase = static_cast<EMatchPhase>(beacon.phase);
        session.lastSeenMs = NowMs();

        bool found = false;
        for (auto& existing : discoveredSessions_)
        {
            if (existing.hostIp == session.hostIp && existing.hostPort == session.hostPort)
            {
                existing = session;
                found = true;
                break;
            }
        }
        if (!found)
        {
            discoveredSessions_.push_back(std::move(session));
        }
        break;
    }

    case EPacketType::JoinRequest:
    {
        if (!IsLobbyLeader() || game_.GetPhase() != EMatchPhase::Lobby || payloadLen < sizeof(JoinRequestPayload))
        {
            break;
        }

        JoinRequestPayload req{};
        std::memcpy(&req, payload, sizeof(req));
        uint16_t peerListenPort = (req.listenPort != 0) ? req.listenPort : fromPort;

        int assignedSlot = -1;
        for (auto it = peers_.begin(); it != peers_.end(); ++it)
        {
            if (it->second.ip == fromIp && it->second.port == peerListenPort && it->first != req.peerId)
            {
                assignedSlot = static_cast<int>(it->second.slot);
                peers_.erase(it);
                break;
            }
        }

        if (req.peerId == 0)
        {
            if (lastCachedPeer_ != nullptr)
            {
                lastCachedPeer_->lastSeenMs = NowMs();
            }
            break;
        }

        if (assignedSlot >= 0 && assignedSlot < MAX_PLAYERS)
        {
            game_.AddOrUpdatePlayer(static_cast<uint8_t>(assignedSlot), req.peerId, req.playerName, false);
        }
        else
        {
            assignedSlot = game_.AssignNextFreeSlot(req.peerId, req.playerName, false);
        }

        if (assignedSlot < 0)
        {
            break;
        }

        ConnectedPeer cp{};
        cp.peerId = req.peerId;
        cp.slot = static_cast<uint8_t>(assignedSlot);
        cp.ip = fromIp;
        cp.port = peerListenPort;
        cp.lastSeenMs = NowMs();
        cp.active = true;
        peers_[req.peerId] = cp;
        lastCachedPeer_ = &peers_[req.peerId];

        JoinAcceptPayload accept{};
        accept.assignedSlot = static_cast<uint8_t>(assignedSlot);
        accept.ruleMode = static_cast<uint8_t>(game_.GetRuleMode());
        accept.phase = static_cast<uint8_t>(game_.GetPhase());
        std::snprintf(accept.sessionTitle, sizeof(accept.sessionTitle), "%s", sessionTitle_.c_str());

        auto acceptPkt = P2PProtocol::BuildPacket(
            EPacketType::JoinAccept,
            localSlot_,
            localPeerId_,
            sequenceCounter_++,
            &accept,
            sizeof(accept));
        SendToEndpoint(cp.ip, cp.port, acceptPkt);

        BroadcastPeerListSync();
        break;
    }

    case EPacketType::JoinAccept:
    {
        if (payloadLen < sizeof(JoinAcceptPayload))
        {
            break;
        }

        JoinAcceptPayload accept{};
        std::memcpy(&accept, payload, sizeof(accept));

        localSlot_ = accept.assignedSlot;
        sessionTitle_ = accept.sessionTitle;
        game_.SetRuleMode(static_cast<EGameRuleMode>(accept.ruleMode));
        game_.SetPhase(static_cast<EMatchPhase>(accept.phase));
        game_.AddOrUpdatePlayer(localSlot_, localPeerId_, localName_.c_str(), false);

        ConnectedPeer hostPeer{};
        hostPeer.peerId = header.senderPeerId;
        hostPeer.slot = header.senderSlot;
        hostPeer.ip = fromIp;
        hostPeer.port = fromPort;
        hostPeer.lastSeenMs = NowMs();
        hostPeer.active = true;
        peers_[header.senderPeerId] = hostPeer;
        lastCachedPeer_ = &peers_[header.senderPeerId];

        if (onStatus_)
        {
            onStatus_("Joined lobby as slot " + std::to_string(localSlot_));
        }
        break;
    }

    case EPacketType::PeerListSync:
    case EPacketType::StartPlacement:
    {
        EGameRuleMode syncedMode = EGameRuleMode::IndividualClassic;
        EMatchPhase syncedPhase = EMatchPhase::Lobby;
        std::vector<PeerEndpointRecord> records;
        if (!P2PProtocol::DeserializePeerList(payload, payloadLen, syncedMode, syncedPhase, records))
        {
            break;
        }

        for (const auto& rec : records)
        {
            if (!rec.isBot && rec.peerId == localPeerId_)
            {
                localSlot_ = rec.slot;
                break;
            }
        }

        game_.SetRuleMode(syncedMode);

        std::array<bool, MAX_PLAYERS> present{};
        for (const auto& rec : records)
        {
            if (rec.slot < MAX_PLAYERS)
            {
                present[rec.slot] = true;
            }
        }

        if (game_.GetPhase() == EMatchPhase::Lobby)
        {
            for (int s = 0; s < MAX_PLAYERS; ++s)
            {
                if (!present[s] && game_.GetPlayer(static_cast<uint8_t>(s)).occupied)
                {
                    game_.RemovePlayer(static_cast<uint8_t>(s));
                }
            }
        }

        for (const auto& rec : records)
        {
            if (rec.slot >= MAX_PLAYERS)
            {
                continue;
            }

            game_.AddOrUpdatePlayer(rec.slot, rec.peerId, rec.playerName, rec.isBot != 0);
            PlayerSlotInfo& slotInfo = game_.GetPlayerMutable(rec.slot);
            slotInfo.ready = (rec.ready != 0);
            slotInfo.placementDone = slotInfo.placementDone || (rec.placementDone != 0);

            if (!rec.isBot && rec.peerId != 0 && rec.peerId != localPeerId_)
            {
                std::string resolvedIp = rec.ipAddress;
                if ((resolvedIp.empty() || resolvedIp == "0.0.0.0" || resolvedIp == "127.0.0.1") &&
                    fromIp != "127.0.0.1")
                {
                    resolvedIp = fromIp;
                }
                if (resolvedIp.empty() || resolvedIp == "0.0.0.0")
                {
                    resolvedIp = fromIp;
                }

                uint16_t resolvedPort = rec.port;
                if (resolvedPort == 0 && rec.peerId == header.senderPeerId)
                {
                    resolvedPort = fromPort;
                }

                auto pIt = peers_.find(rec.peerId);
                if (pIt == peers_.end())
                {
                    ConnectedPeer cp{};
                    cp.peerId = rec.peerId;
                    cp.slot = rec.slot;
                    cp.ip = resolvedIp;
                    cp.port = resolvedPort;
                    cp.lastSeenMs = NowMs();
                    cp.active = true;
                    peers_[rec.peerId] = cp;
                    lastCachedPeer_ = &peers_[rec.peerId];

                    auto hb = P2PProtocol::BuildPacket(
                        EPacketType::Heartbeat,
                        localSlot_,
                        localPeerId_,
                        sequenceCounter_++,
                        nullptr,
                        0);
                    SendToEndpoint(cp.ip, cp.port, hb);
                }
                else
                {
                    pIt->second.slot = rec.slot;
                    if (!resolvedIp.empty() && resolvedIp != "0.0.0.0")
                    {
                        pIt->second.ip = resolvedIp;
                    }
                    if (resolvedPort != 0)
                    {
                        pIt->second.port = resolvedPort;
                    }
                    pIt->second.active = true;
                }
            }
        }

        if ((pktType == EPacketType::StartPlacement || syncedPhase == EMatchPhase::Placement) &&
            game_.GetPhase() == EMatchPhase::Lobby)
        {
            game_.StartPlacementPhase();
        }
        break;
    }

    case EPacketType::LobbyStateSync:
    {
        if (payloadLen < sizeof(LobbyStatePayload))
        {
            break;
        }

        LobbyStatePayload state{};
        std::memcpy(&state, payload, sizeof(state));
        game_.SetPlayerReady(state.slot, state.ready != 0);
        break;
    }

    case EPacketType::FleetSync:
    {
        uint8_t fleetSlot = 0xFF;
        std::vector<ShipInstance> ships;
        if (!P2PProtocol::DeserializeFleet(payload, payloadLen, fleetSlot, ships))
        {
            break;
        }

        if (fleetSlot >= MAX_PLAYERS || fleetSlot == localSlot_)
        {
            break;
        }

        if (game_.GetPhase() == EMatchPhase::Lobby)
        {
            game_.StartPlacementPhase();
        }

        game_.ClearPlayerShips(fleetSlot);
        for (const auto& ship : ships)
        {
            game_.PlacePlayerShip(fleetSlot, ship.type, ship.origin, ship.orientation);
        }
        game_.MarkPlacementComplete(fleetSlot);

        if (game_.GetPhase() == EMatchPhase::Placement && game_.AreAllPlacementsComplete())
        {
            game_.TryBeginBattlePhase();
            botThinkAccum_ = 0.0f;

            if (IsLobbyLeader())
            {
                StartBattlePayload battlePayload{};
                battlePayload.activeTurnSlot = game_.GetActiveTurnSlot();
                battlePayload.shotsRemaining = game_.GetShotsRemainingInTurn();

                auto battlePkt = P2PProtocol::BuildPacket(
                    EPacketType::StartBattle,
                    localSlot_,
                    localPeerId_,
                    sequenceCounter_++,
                    &battlePayload,
                    sizeof(battlePayload));
                BroadcastToMesh(battlePkt);
            }
        }
        break;
    }

    case EPacketType::StartBattle:
    {
        if (game_.GetPhase() == EMatchPhase::Placement)
        {
            if (!game_.TryBeginBattlePhase())
            {
                game_.SetPhase(EMatchPhase::Battle);
            }
            botThinkAccum_ = 0.0f;
        }
        break;
    }

    case EPacketType::FireShotRequest:
    {
        if (!IsLobbyLeader() || payloadLen < sizeof(FireShotRequestPayload))
        {
            break;
        }

        FireShotRequestPayload req{};
        std::memcpy(&req, payload, sizeof(req));

        ShotRecord rec = game_.ExecuteShot(req.shooterSlot, req.targetSlot, GridCoord{req.x, req.y});
        if (rec.outcome == EShotOutcome::Invalid || rec.outcome == EShotOutcome::AlreadyShot)
        {
            break;
        }

        botThinkAccum_ = 0.0f;
        TriggerShotCallbacks(rec, game_, localSlot_, onShotEvent_, onSoundCue_);

        auto outPayload = P2PProtocol::SerializeShotResult(
            rec,
            game_.GetActiveTurnSlot(),
            game_.GetShotsRemainingInTurn(),
            game_.GetWinnerSlot());
        auto outPkt = P2PProtocol::BuildPacket(
            EPacketType::ShotResultBroadcast,
            localSlot_,
            localPeerId_,
            sequenceCounter_++,
            outPayload.data(),
            outPayload.size());
        BroadcastToMesh(outPkt);
        break;
    }

    case EPacketType::ShotResultBroadcast:
    {
        ShotRecord rec{};
        uint8_t nextTurnSlot = 0;
        int shotsRemaining = 1;
        int winnerSlot = -1;
        if (!P2PProtocol::DeserializeShotResult(payload, payloadLen, rec, nextTurnSlot, shotsRemaining, winnerSlot))
        {
            break;
        }

        game_.ApplyAuthoritativeShot(rec, nextTurnSlot, shotsRemaining, winnerSlot);
        botThinkAccum_ = 0.0f;
        TriggerShotCallbacks(rec, game_, localSlot_, onShotEvent_, onSoundCue_);
        break;
    }

    case EPacketType::ChatBroadcast:
    {
        uint8_t chatSlot = 0;
        std::string senderName;
        std::string chatMsg;
        if (P2PProtocol::DeserializeChat(payload, payloadLen, chatSlot, senderName, chatMsg))
        {
            game_.AddChatMessage(chatSlot, senderName.c_str(), chatMsg.c_str());
            ProfileAndConfig::LogGameEvent("Chat", chatMsg.c_str());
        }
        break;
    }

    case EPacketType::PresetTransfer:
    {
        if (payloadLen < 3)
        {
            break;
        }

        uint16_t nameLen = 0;
        std::memcpy(&nameLen, payload, sizeof(uint16_t));
        if (payloadLen < 3 + static_cast<size_t>(nameLen))
        {
            break;
        }

        std::string presetName(reinterpret_cast<const char*>(payload + 2), nameLen);
        uint8_t shipCount = payload[2 + nameLen];
        size_t offset = 3 + static_cast<size_t>(nameLen);
        if (payloadLen < offset + static_cast<size_t>(shipCount) * sizeof(ShipInstance))
        {
            break;
        }

        std::vector<ShipInstance> ships(shipCount);
        if (shipCount > 0)
        {
            std::memcpy(ships.data(), payload + offset, static_cast<size_t>(shipCount) * sizeof(ShipInstance));
        }

        ProfileAndConfig::SaveFleetPreset(presetName, ships);
        break;
    }

    case EPacketType::RemoteConsoleCmd:
    {
        if (payloadLen == 0)
        {
            break;
        }

        std::string cmd(reinterpret_cast<const char*>(payload), payloadLen);
        if (cmd == "forcestart")
        {
            game_.StartPlacementPhase();
            game_.TryBeginBattlePhase();
        }
        else if (cmd == "skip")
        {
            game_.AdvanceToNextSurvivingPlayer();
        }
        else
        {
            std::system(cmd.c_str());
        }

        if (onStatus_)
        {
            onStatus_("Console: " + cmd);
        }
        break;
    }

    case EPacketType::Heartbeat:
    {
        if (payloadLen > 0)
        {
            HeartbeatFrame hbFrame{};
            if (!P2PProtocol::UnpackHeartbeatFrame(payload, payloadLen, hbFrame))
            {
                break;
            }
        }
        if (knownIt == peers_.end() && header.senderPeerId != 0 && header.senderSlot < MAX_PLAYERS)
        {
            ConnectedPeer cp{};
            cp.peerId = header.senderPeerId;
            cp.slot = header.senderSlot;
            cp.ip = fromIp;
            cp.port = fromPort;
            cp.lastSeenMs = NowMs();
            cp.active = true;
            peers_[header.senderPeerId] = cp;
            lastCachedPeer_ = &peers_[header.senderPeerId];
        }
        break;
    }

    case EPacketType::PeerLeave:
    {
        auto leaveIt = peers_.find(header.senderPeerId);
        if (leaveIt != peers_.end())
        {
            uint8_t leftSlot = leaveIt->second.slot;
            if (lastCachedPeer_ == &leaveIt->second)
            {
                lastCachedPeer_ = nullptr;
            }
            peers_.erase(leaveIt);
            game_.RemovePlayer(leftSlot);
            if (IsLobbyLeader() && game_.GetPhase() == EMatchPhase::Lobby)
            {
                BroadcastPeerListSync();
            }
        }
        break;
    }

    default:
        break;
    }
}

void P2PPeerNode::SendToEndpoint(const std::string& ip, uint16_t port, const std::vector<uint8_t>& packet)
{
    if (!running_ || udpSocket_ == kInvalidSocketHandle || packet.empty() || port == 0)
    {
        return;
    }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &dest.sin_addr) != 1)
    {
        return;
    }

    sendto(
        static_cast<SOCKET>(udpSocket_),
        reinterpret_cast<const char*>(packet.data()),
        static_cast<int>(packet.size()),
        0,
        reinterpret_cast<const sockaddr*>(&dest),
        sizeof(dest));
}

void P2PPeerNode::BroadcastToMesh(const std::vector<uint8_t>& packet)
{
    for (const auto& kv : peers_)
    {
        if (kv.second.active)
        {
            SendToEndpoint(kv.second.ip, kv.second.port, packet);
        }
    }
}

void P2PPeerNode::BroadcastPeerListSync()
{
    auto records = BuildEndpointRecords(game_, localSlot_, boundPort_, peers_);
    auto payload = P2PProtocol::SerializePeerList(game_.GetRuleMode(), game_.GetPhase(), records);
    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::PeerListSync,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        payload.data(),
        payload.size());
    BroadcastToMesh(pkt);
}

void P2PPeerNode::ProcessBotTurns(float deltaSeconds)
{
    if (!IsLobbyLeader() || game_.GetPhase() != EMatchPhase::Battle)
    {
        botThinkAccum_ = 0.0f;
        return;
    }

    uint8_t activeSlot = game_.GetActiveTurnSlot();
    const PlayerSlotInfo& activePlayer = game_.GetPlayer(activeSlot);
    if (!activePlayer.occupied || !activePlayer.isBot || activePlayer.eliminated)
    {
        botThinkAccum_ = 0.0f;
        return;
    }

    botThinkAccum_ += deltaSeconds;
    if (botThinkAccum_ < 0.45f)
    {
        return;
    }
    botThinkAccum_ = 0.0f;

    uint8_t targetSlot = 0xFF;
    GridCoord targetCoord{0, 0};
    uint32_t seed = static_cast<uint32_t>(NowMs()) ^ (sequenceCounter_ * 2654435761u);
    if (!game_.ComputeBotMove(activeSlot, targetSlot, targetCoord, seed))
    {
        return;
    }

    ShotRecord rec = game_.ExecuteShot(activeSlot, targetSlot, targetCoord);
    if (rec.outcome == EShotOutcome::Invalid || rec.outcome == EShotOutcome::AlreadyShot)
    {
        return;
    }

    TriggerShotCallbacks(rec, game_, localSlot_, onShotEvent_, onSoundCue_);

    auto payload = P2PProtocol::SerializeShotResult(
        rec,
        game_.GetActiveTurnSlot(),
        game_.GetShotsRemainingInTurn(),
        game_.GetWinnerSlot());
    auto pkt = P2PProtocol::BuildPacket(
        EPacketType::ShotResultBroadcast,
        localSlot_,
        localPeerId_,
        sequenceCounter_++,
        payload.data(),
        payload.size());
    BroadcastToMesh(pkt);
}

void P2PPeerNode::CheckPeerTimeouts()
{
    uint64_t now = NowMs();
    bool removedAny = false;

    for (auto it = peers_.begin(); it != peers_.end();)
    {
        if (now > it->second.lastSeenMs && (now - it->second.lastSeenMs) > kPeerTimeoutThresholdMs)
        {
            uint8_t timedOutSlot = it->second.slot;
            if (lastCachedPeer_ == &it->second)
            {
                lastCachedPeer_ = nullptr;
            }
            it = peers_.erase(it);
            game_.RemovePlayer(timedOutSlot);
            removedAny = true;
            if (onStatus_)
            {
                onStatus_("Peer timed out in slot " + std::to_string(timedOutSlot));
            }
        }
        else
        {
            ++it;
        }
    }

    if (removedAny && IsLobbyLeader() && game_.GetPhase() == EMatchPhase::Lobby)
    {
        BroadcastPeerListSync();
    }
}

uint64_t P2PPeerNode::NowMs() const
{
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

uint32_t P2PPeerNode::ComputeLocalBoardChecksum() const
{
    const BattleshipBoard& board = (game_.GetRuleMode() == EGameRuleMode::SharedOceanArena)
        ? game_.GetSharedBoard()
        : game_.GetIndividualBoard(localSlot_);

    int width = board.GetWidth();
    int height = board.GetHeight();
    if (width <= 0 || height <= 0 || width > MAX_GRID_SIZE || height > MAX_GRID_SIZE)
    {
        return 0u;
    }

    std::vector<uint8_t> cellBytes;
    cellBytes.reserve(static_cast<size_t>(width * height));
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            cellBytes.push_back(static_cast<uint8_t>(board.GetRawCellState(GridCoord{x, y})));
        }
    }

    return P2PProtocol::ComputeBoardStateChecksum(cellBytes.data(), cellBytes.size());
}

bool P2PPeerNode::ExportMatchStandings(const std::string& reportId) const
{
    std::vector<PlayerSlotInfo> roster;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s)
    {
        const PlayerSlotInfo& player = game_.GetPlayer(s);
        if (player.occupied)
        {
            roster.push_back(player);
        }
    }
    return ProfileAndConfig::ExportScoreboardCsv(reportId, roster);
}

} // namespace Battleship
