#pragma once

#include "BattleshipTypes.h"
#include <cstdint>
#include <string>
#include <vector>

namespace Battleship
{

constexpr uint32_t P2P_PROTOCOL_MAGIC = 0x42535032; // 'BSP2'
constexpr uint16_t P2P_PROTOCOL_VERSION = 1;
constexpr size_t MAX_PACKET_BYTES = 2048;

enum class EPacketType : uint8_t
{
    DiscoveryQuery = 1,
    DiscoveryBeacon = 2,
    JoinRequest = 3,
    JoinAccept = 4,
    PeerListSync = 5,
    LobbyStateSync = 6,
    StartPlacement = 7,
    FleetSync = 8,
    StartBattle = 9,
    FireShotRequest = 10,
    ShotResultBroadcast = 11,
    ChatBroadcast = 12,
    PresetTransfer = 13,
    RemoteConsoleCmd = 14,
    Heartbeat = 15,
    PeerLeave = 16
};

#pragma pack(push, 1)
struct PacketHeader
{
    uint32_t magic = P2P_PROTOCOL_MAGIC;
    uint16_t version = P2P_PROTOCOL_VERSION;
    uint8_t type = 0;
    uint8_t senderSlot = 0xFF;
    uint32_t senderPeerId = 0;
    uint32_t sequence = 0;
    uint32_t signature = 0;
    uint16_t payloadLength = 0;
};

struct HeartbeatFrame
{
    uint32_t uptimeMs = 0;
    uint16_t activePeers = 0;
    uint8_t matchPhase = 0;
    char statusTag[16]{};
};
#pragma pack(pop)

struct PeerEndpointRecord
{
    uint8_t slot = 0;
    uint32_t peerId = 0;
    char ipAddress[48]{};
    uint16_t port = DEFAULT_P2P_PORT;
    uint8_t isBot = 0;
    uint8_t ready = 0;
    uint8_t placementDone = 0;
    char playerName[64]{};
};

class P2PProtocol
{
public:
    static uint32_t GeneratePeerId();
    static uint32_t ComputePacketSignature(const uint8_t* data, size_t len);
    static std::string GenerateSessionToken(const char* playerName);

    static std::vector<uint8_t> BuildPacket(
        EPacketType type,
        uint8_t senderSlot,
        uint32_t senderPeerId,
        uint32_t sequence,
        const void* payload,
        size_t payloadLen);

    static bool ParsePacketHeader(const uint8_t* rawData, size_t rawLen, PacketHeader& outHeader);

    static std::vector<uint8_t> SerializePeerList(EGameRuleMode ruleMode, EMatchPhase phase, const std::vector<PeerEndpointRecord>& peers);
    static bool DeserializePeerList(const uint8_t* payload, size_t payloadLen, EGameRuleMode& outMode, EMatchPhase& outPhase, std::vector<PeerEndpointRecord>& outPeers);

    static std::vector<uint8_t> SerializeFleet(uint8_t slot, const std::vector<ShipInstance>& ships);
    static bool DeserializeFleet(const uint8_t* payload, size_t payloadLen, uint8_t& outSlot, std::vector<ShipInstance>& outShips);

    static std::vector<uint8_t> SerializeShotResult(const ShotRecord& rec, uint8_t nextTurnSlot, int shotsRemaining, int winnerSlot);
    static bool DeserializeShotResult(const uint8_t* payload, size_t payloadLen, ShotRecord& outRec, uint8_t& outNextTurnSlot, int& outShotsRemaining, int& outWinnerSlot);

    static std::vector<uint8_t> SerializeChat(uint8_t senderSlot, const char* senderName, const char* message);
    static bool DeserializeChat(const uint8_t* payload, size_t payloadLen, uint8_t& outSlot, std::string& outName, std::string& outMessage);

    static std::vector<uint8_t> PackHeartbeatFrame(uint32_t uptimeMs, uint16_t activePeers, EMatchPhase phase, const char* statusTag);
    static bool UnpackHeartbeatFrame(const uint8_t* payload, size_t payloadLen, HeartbeatFrame& outFrame);

    static bool ConstantTimeVerifyMac(const uint8_t* macA, const uint8_t* macB, size_t macLen);
    static uint32_t ComputeBoardStateChecksum(const uint8_t* cells, size_t cellCount);
};

} // namespace Battleship
