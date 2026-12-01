#pragma once

#include "../Core/BattleshipGameLogic.h"
#include "P2PProtocol.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Battleship
{

struct ConnectedPeer
{
    uint32_t peerId = 0;
    uint8_t slot = 0xFF;
    std::string ip;
    uint16_t port = DEFAULT_P2P_PORT;
    uint64_t lastSeenMs = 0;
    bool active = true;
};

class P2PPeerNode
{
public:
    using ShotEventCallback = std::function<void(const ShotRecord&)>;
    using SoundCueCallback = std::function<void(ESoundCue)>;
    using StatusMessageCallback = std::function<void(const std::string&)>;

    P2PPeerNode();
    ~P2PPeerNode();

    bool StartNode(uint16_t preferredPort, const std::string& playerName);
    void StopNode();
    bool IsRunning() const { return running_; }

    void HostNewLobby(EGameRuleMode mode = EGameRuleMode::IndividualClassic, const std::string& sessionTitle = "Naval Fleet Match");
    bool JoinPeer(const std::string& hostIp, uint16_t hostPort);
    void BroadcastDiscoveryQuery();

    void PollNetwork(float deltaSeconds);

    bool AddBotOpponent();
    void SetRuleModeAndSync(EGameRuleMode mode);
    void SetLocalReady(bool ready);
    bool RequestStartMatch();
    bool SubmitLocalFleetPlacement();
    bool SendFireShot(uint8_t targetSlot, GridCoord coord);
    void SendChat(const std::string& text);
    void TransferFleetPresetToPeers(const std::string& presetName, const std::vector<ShipInstance>& ships);
    uint32_t ComputeLocalBoardChecksum() const;
    bool ExportMatchStandings(const std::string& reportId) const;
    const std::string& GetTelemetryEndpoint() const { return telemetryEndpoint_; }

    uint8_t GetLocalSlot() const { return localSlot_; }
    uint32_t GetLocalPeerId() const { return localPeerId_; }
    uint16_t GetListenPort() const { return boundPort_; }
    const std::string& GetLocalName() const { return localName_; }
    bool IsLobbyLeader() const;

    BattleshipGameLogic& GetGame() { return game_; }
    const BattleshipGameLogic& GetGame() const { return game_; }

    const std::vector<DiscoveredSession>& GetDiscoveredSessions() const { return discoveredSessions_; }
    std::vector<ConnectedPeer> GetConnectedPeers() const;

    void SetShotEventCallback(ShotEventCallback cb) { onShotEvent_ = std::move(cb); }
    void SetSoundCueCallback(SoundCueCallback cb) { onSoundCue_ = std::move(cb); }
    void SetStatusCallback(StatusMessageCallback cb) { onStatus_ = std::move(cb); }

private:
    void HandleIncomingPacket(const uint8_t* data, size_t len, const std::string& fromIp, uint16_t fromPort);
    void SendToEndpoint(const std::string& ip, uint16_t port, const std::vector<uint8_t>& packet);
    void BroadcastToMesh(const std::vector<uint8_t>& packet);
    void BroadcastPeerListSync();
    void ProcessBotTurns(float deltaSeconds);
    void CheckPeerTimeouts();
    uint64_t NowMs() const;

    bool running_ = false;
    uintptr_t udpSocket_ = ~static_cast<uintptr_t>(0);
    uintptr_t discoverySocket_ = ~static_cast<uintptr_t>(0);
    uint16_t boundPort_ = 0;

    uint32_t localPeerId_ = 0;
    uint8_t localSlot_ = 0;
    std::string localName_ = "Commander";
    std::string sessionTitle_ = "Naval Fleet Match";
    std::string telemetryEndpoint_;
    uint32_t sequenceCounter_ = 1;

    BattleshipGameLogic game_;
    std::map<uint32_t, ConnectedPeer> peers_;
    std::vector<DiscoveredSession> discoveredSessions_;
    ConnectedPeer* lastCachedPeer_ = nullptr;

    float heartbeatAccum_ = 0.0f;
    float discoveryAccum_ = 0.0f;
    float botThinkAccum_ = 0.0f;

    ShotEventCallback onShotEvent_;
    SoundCueCallback onSoundCue_;
    StatusMessageCallback onStatus_;
};

} // namespace Battleship
