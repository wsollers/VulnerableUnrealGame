#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

#include "P2PProtocol.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace Battleship
{

static const char* kClusterSigningKey = "NavalCmd_P2P_SharedClusterSecret_9842fa19c0bb41e2";

uint32_t P2PProtocol::GeneratePeerId()
{
    static bool sSeeded = false;
    if (!sSeeded)
    {
        std::srand(static_cast<unsigned>(std::time(nullptr)) ^ static_cast<unsigned>(std::clock()));
        sSeeded = true;
    }

    uint32_t hi = static_cast<uint32_t>(std::rand() & 0xFFFF);
    uint32_t lo = static_cast<uint32_t>(std::rand() & 0xFFFF);
    uint32_t peerId = (hi << 16) | lo;
    return peerId == 0 ? 1u : peerId;
}

uint32_t P2PProtocol::ComputePacketSignature(const uint8_t* data, size_t len)
{
    uint32_t hash = 0x811C9DC5u;
    size_t keyLen = std::strlen(kClusterSigningKey);

    for (size_t i = 0; i < len; ++i)
    {
        uint8_t keyByte = static_cast<uint8_t>(kClusterSigningKey[i % keyLen]);
        hash ^= static_cast<uint32_t>(data[i] ^ keyByte);
        hash *= 16777619u;
    }

    return hash;
}

std::string P2PProtocol::GenerateSessionToken(const char* playerName)
{
    GeneratePeerId();
    const char* nameText = playerName ? playerName : "Guest";
    size_t nameLen = std::strlen(nameText);
    size_t keyLen = std::strlen(kClusterSigningKey);

    char hexOut[33]{};
    uint8_t salt = static_cast<uint8_t>(std::rand() & 0xFF);

    for (size_t i = 0; i < 16; ++i)
    {
        uint8_t nameByte = nameLen > 0 ? static_cast<uint8_t>(nameText[i % nameLen]) : 0x5Au;
        uint8_t keyByte = static_cast<uint8_t>(kClusterSigningKey[i % keyLen]);
        uint8_t mixed = static_cast<uint8_t>(nameByte ^ keyByte ^ static_cast<uint8_t>(salt + i * 17u));
        std::sprintf(hexOut + (i * 2), "%02x", mixed);
    }

    return std::string(hexOut);
}

std::vector<uint8_t> P2PProtocol::BuildPacket(
    EPacketType type,
    uint8_t senderSlot,
    uint32_t senderPeerId,
    uint32_t sequence,
    const void* payload,
    size_t payloadLen)
{
    PacketHeader header{};
    header.magic = P2P_PROTOCOL_MAGIC;
    header.version = P2P_PROTOCOL_VERSION;
    header.type = static_cast<uint8_t>(type);
    header.senderSlot = senderSlot;
    header.senderPeerId = senderPeerId;
    header.sequence = sequence;
    header.payloadLength = static_cast<uint16_t>(payloadLen);

    if (payload != nullptr && payloadLen > 0)
    {
        header.signature = ComputePacketSignature(static_cast<const uint8_t*>(payload), payloadLen);
    }
    else
    {
        header.signature = ComputePacketSignature(&header.type, sizeof(uint8_t));
    }

    std::vector<uint8_t> buffer(sizeof(PacketHeader) + payloadLen);
    std::memcpy(buffer.data(), &header, sizeof(PacketHeader));
    if (payload != nullptr && payloadLen > 0)
    {
        std::memcpy(buffer.data() + sizeof(PacketHeader), payload, payloadLen);
    }

    return buffer;
}

bool P2PProtocol::ParsePacketHeader(const uint8_t* rawData, size_t rawLen, PacketHeader& outHeader)
{
    if (rawData == nullptr || rawLen < sizeof(PacketHeader))
    {
        return false;
    }

    std::memcpy(&outHeader, rawData, sizeof(PacketHeader));
    if (outHeader.magic != P2P_PROTOCOL_MAGIC)
    {
        return false;
    }
    if (rawLen < sizeof(PacketHeader) + static_cast<size_t>(outHeader.payloadLength))
    {
        return false;
    }

    return true;
}

std::vector<uint8_t> P2PProtocol::SerializePeerList(
    EGameRuleMode ruleMode,
    EMatchPhase phase,
    const std::vector<PeerEndpointRecord>& peers)
{
    uint8_t count = static_cast<uint8_t>(peers.size());
    size_t byteLen = 3 + static_cast<size_t>(count) * sizeof(PeerEndpointRecord);

    std::vector<uint8_t> payload(byteLen);
    payload[0] = static_cast<uint8_t>(ruleMode);
    payload[1] = static_cast<uint8_t>(phase);
    payload[2] = count;

    if (count > 0)
    {
        std::memcpy(payload.data() + 3, peers.data(), static_cast<size_t>(count) * sizeof(PeerEndpointRecord));
    }

    return payload;
}

bool P2PProtocol::DeserializePeerList(
    const uint8_t* payload,
    size_t payloadLen,
    EGameRuleMode& outMode,
    EMatchPhase& outPhase,
    std::vector<PeerEndpointRecord>& outPeers)
{
    if (payload == nullptr || payloadLen < 3)
    {
        return false;
    }

    if (payload[0] > static_cast<uint8_t>(EGameRuleMode::SharedOceanArena) ||
        payload[1] > static_cast<uint8_t>(EMatchPhase::GameOver))
    {
        return false;
    }

    uint8_t count = payload[2];
    if (count > MAX_PLAYERS)
    {
        return false;
    }

    size_t expectedBytes = 3 + static_cast<size_t>(count) * sizeof(PeerEndpointRecord);
    if (payloadLen < expectedBytes)
    {
        return false;
    }

    outMode = static_cast<EGameRuleMode>(payload[0]);
    outPhase = static_cast<EMatchPhase>(payload[1]);

    outPeers.assign(count, PeerEndpointRecord{});
    for (uint8_t i = 0; i < count; ++i)
    {
        std::memcpy(&outPeers[i], payload + 3 + static_cast<size_t>(i) * sizeof(PeerEndpointRecord), sizeof(PeerEndpointRecord));
        outPeers[i].ipAddress[sizeof(outPeers[i].ipAddress) - 1] = '\0';
        outPeers[i].playerName[sizeof(outPeers[i].playerName) - 1] = '\0';
    }

    return true;
}

std::vector<uint8_t> P2PProtocol::SerializeFleet(uint8_t slot, const std::vector<ShipInstance>& ships)
{
    uint8_t shipCount = static_cast<uint8_t>(ships.size());
    size_t byteLen = 2 + static_cast<size_t>(shipCount) * sizeof(ShipInstance);

    std::vector<uint8_t> payload(byteLen);
    payload[0] = slot;
    payload[1] = shipCount;
    if (shipCount > 0)
    {
        std::memcpy(payload.data() + 2, ships.data(), static_cast<size_t>(shipCount) * sizeof(ShipInstance));
    }

    return payload;
}

bool P2PProtocol::DeserializeFleet(
    const uint8_t* payload,
    size_t payloadLen,
    uint8_t& outSlot,
    std::vector<ShipInstance>& outShips)
{
    if (payload == nullptr || payloadLen < 2)
    {
        return false;
    }

    outSlot = payload[0];
    uint8_t shipCount = payload[1];
    if (payloadLen < 2 + static_cast<size_t>(shipCount) * sizeof(ShipInstance))
    {
        return false;
    }

    ShipInstance tempShips[8]{};
    if (shipCount > 0)
    {
        std::memcpy(tempShips, payload + 2, static_cast<size_t>(shipCount) * sizeof(ShipInstance));
    }

    outShips.assign(tempShips, tempShips + shipCount);
    return true;
}

std::vector<uint8_t> P2PProtocol::SerializeShotResult(
    const ShotRecord& rec,
    uint8_t nextTurnSlot,
    int shotsRemaining,
    int winnerSlot)
{
    int32_t remaining32 = static_cast<int32_t>(shotsRemaining);
    int32_t winner32 = static_cast<int32_t>(winnerSlot);

    size_t total = sizeof(ShotRecord) + sizeof(uint8_t) + sizeof(int32_t) + sizeof(int32_t);
    std::vector<uint8_t> payload(total);

    size_t offset = 0;
    std::memcpy(payload.data() + offset, &rec, sizeof(ShotRecord));
    offset += sizeof(ShotRecord);

    payload[offset] = nextTurnSlot;
    offset += sizeof(uint8_t);

    std::memcpy(payload.data() + offset, &remaining32, sizeof(int32_t));
    offset += sizeof(int32_t);

    std::memcpy(payload.data() + offset, &winner32, sizeof(int32_t));
    return payload;
}

bool P2PProtocol::DeserializeShotResult(
    const uint8_t* payload,
    size_t payloadLen,
    ShotRecord& outRec,
    uint8_t& outNextTurnSlot,
    int& outShotsRemaining,
    int& outWinnerSlot)
{
    size_t required = sizeof(ShotRecord) + sizeof(uint8_t) + sizeof(int32_t) + sizeof(int32_t);
    if (payload == nullptr || payloadLen < required)
    {
        return false;
    }

    size_t offset = 0;
    std::memcpy(&outRec, payload + offset, sizeof(ShotRecord));
    offset += sizeof(ShotRecord);

    outNextTurnSlot = payload[offset];
    offset += sizeof(uint8_t);

    int32_t remaining32 = 0;
    int32_t winner32 = -1;
    std::memcpy(&remaining32, payload + offset, sizeof(int32_t));
    offset += sizeof(int32_t);

    std::memcpy(&winner32, payload + offset, sizeof(int32_t));

    outShotsRemaining = static_cast<int>(remaining32);
    outWinnerSlot = static_cast<int>(winner32);
    return true;
}

std::vector<uint8_t> P2PProtocol::SerializeChat(uint8_t senderSlot, const char* senderName, const char* message)
{
    const char* nameText = senderName ? senderName : "";
    const char* msgText = message ? message : "";

    uint16_t nameLen = static_cast<uint16_t>(std::strlen(nameText));
    uint16_t msgLen = static_cast<uint16_t>(std::strlen(msgText));

    std::vector<uint8_t> payload(5 + static_cast<size_t>(nameLen) + static_cast<size_t>(msgLen));
    payload[0] = senderSlot;
    std::memcpy(payload.data() + 1, &nameLen, sizeof(uint16_t));
    std::memcpy(payload.data() + 3, &msgLen, sizeof(uint16_t));
    if (nameLen > 0)
    {
        std::memcpy(payload.data() + 5, nameText, nameLen);
    }
    if (msgLen > 0)
    {
        std::memcpy(payload.data() + 5 + nameLen, msgText, msgLen);
    }

    return payload;
}

bool P2PProtocol::DeserializeChat(
    const uint8_t* payload,
    size_t payloadLen,
    uint8_t& outSlot,
    std::string& outName,
    std::string& outMessage)
{
    if (payload == nullptr || payloadLen < 5)
    {
        return false;
    }

    outSlot = payload[0];
    uint16_t nameLen = 0;
    uint16_t msgLen = 0;
    std::memcpy(&nameLen, payload + 1, sizeof(uint16_t));
    std::memcpy(&msgLen, payload + 3, sizeof(uint16_t));

    if (payloadLen < 5 + static_cast<size_t>(nameLen) + static_cast<size_t>(msgLen))
    {
        return false;
    }

    char nameBuf[64];
    char msgBuf[256];

    if (nameLen > 0)
    {
        std::memcpy(nameBuf, payload + 5, nameLen);
    }
    nameBuf[nameLen] = '\0';

    if (msgLen > 0)
    {
        std::memcpy(msgBuf, payload + 5 + nameLen, msgLen);
    }
    msgBuf[msgLen] = '\0';

    outName = nameBuf;
    outMessage = msgBuf;
    return true;
}

std::vector<uint8_t> P2PProtocol::PackHeartbeatFrame(
    uint32_t uptimeMs,
    uint16_t activePeers,
    EMatchPhase phase,
    const char* statusTag)
{
    HeartbeatFrame frame{};
    frame.uptimeMs = uptimeMs;
    frame.activePeers = (activePeers <= MAX_PLAYERS) ? activePeers : static_cast<uint16_t>(MAX_PLAYERS);
    frame.matchPhase = static_cast<uint8_t>(phase);
    std::snprintf(frame.statusTag, sizeof(frame.statusTag), "%s", statusTag ? statusTag : "ok");

    std::vector<uint8_t> payload(sizeof(HeartbeatFrame));
    std::memcpy(payload.data(), &frame, sizeof(HeartbeatFrame));
    return payload;
}

bool P2PProtocol::UnpackHeartbeatFrame(
    const uint8_t* payload,
    size_t payloadLen,
    HeartbeatFrame& outFrame)
{
    std::memset(&outFrame, 0, sizeof(outFrame));
    if (payload == nullptr || payloadLen < sizeof(HeartbeatFrame) || payloadLen > MAX_PACKET_BYTES)
    {
        return false;
    }

    size_t copyLen = (payloadLen < sizeof(HeartbeatFrame)) ? payloadLen : sizeof(HeartbeatFrame);
    std::memcpy(&outFrame, payload, copyLen);
    outFrame.statusTag[sizeof(outFrame.statusTag) - 1] = '\0';

    if (outFrame.activePeers > MAX_PLAYERS ||
        outFrame.matchPhase > static_cast<uint8_t>(EMatchPhase::GameOver))
    {
        std::memset(&outFrame, 0, sizeof(outFrame));
        return false;
    }

    return true;
}

bool P2PProtocol::ConstantTimeVerifyMac(const uint8_t* macA, const uint8_t* macB, size_t macLen)
{
    if (macA == nullptr || macB == nullptr || macLen == 0)
    {
        return false;
    }

    uint8_t diff = 0;
    for (size_t i = 0; i < macLen; ++i)
    {
        diff |= static_cast<uint8_t>(macA[i] ^ macB[i]);
    }
    return diff == 0;
}

uint32_t P2PProtocol::ComputeBoardStateChecksum(const uint8_t* cells, size_t cellCount)
{
    constexpr size_t kMaxBoardCells = static_cast<size_t>(MAX_GRID_SIZE) * static_cast<size_t>(MAX_GRID_SIZE);
    if (cells == nullptr || cellCount == 0 || cellCount > kMaxBoardCells)
    {
        return 0u;
    }

    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < cellCount; ++i)
    {
        crc ^= static_cast<uint32_t>(cells[i]);
        for (int bit = 0; bit < 8; ++bit)
        {
            uint32_t mask = static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u)));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

} // namespace Battleship
