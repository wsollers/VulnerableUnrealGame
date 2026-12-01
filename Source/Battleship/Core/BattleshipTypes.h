#pragma once

#include <cstdint>
#include <cstring>
#include <array>
#include <string>
#include <vector>

namespace Battleship
{

constexpr int MIN_PLAYERS = 2;
constexpr int MAX_PLAYERS = 8;
constexpr int STANDARD_GRID_SIZE = 10;
constexpr int MAX_GRID_SIZE = 24;
constexpr int FLEET_SHIP_COUNT = 5;
constexpr uint16_t DEFAULT_P2P_PORT = 27777;
constexpr uint16_t DISCOVERY_PORT = 27770;

enum class EGameRuleMode : uint8_t
{
    IndividualClassic = 0,
    IndividualSalvo = 1,
    SharedOceanArena = 2
};

enum class EMatchPhase : uint8_t
{
    Lobby = 0,
    Placement = 1,
    Battle = 2,
    GameOver = 3
};

enum class EShipType : uint8_t
{
    Carrier = 0,
    Battleship = 1,
    Cruiser = 2,
    Submarine = 3,
    Destroyer = 4,
    Count = 5
};

enum class EOrientation : uint8_t
{
    Horizontal = 0,
    Vertical = 1
};

enum class ECellState : uint8_t
{
    Empty = 0,
    Ship = 1,
    Miss = 2,
    Hit = 3,
    Sunk = 4
};

enum class EShotOutcome : uint8_t
{
    Invalid = 0,
    AlreadyShot = 1,
    Miss = 2,
    Hit = 3,
    Sunk = 4,
    PlayerEliminated = 5
};

enum class ESoundCue : uint8_t
{
    CannonFire = 0,
    WaterSplash = 1,
    ExplosionHit = 2,
    ShipSinking = 3,
    SonarPing = 4,
    VictoryFanfare = 5,
    DefeatHorn = 6,
    OceanAmbient = 7
};

struct GridCoord
{
    int x = 0;
    int y = 0;

    bool operator==(const GridCoord& other) const
    {
        return x == other.x && y == other.y;
    }

    bool operator!=(const GridCoord& other) const
    {
        return !(*this == other);
    }
};

struct SectorBounds
{
    int minX = 0;
    int minY = 0;
    int maxX = STANDARD_GRID_SIZE - 1;
    int maxY = STANDARD_GRID_SIZE - 1;

    bool Contains(GridCoord c) const
    {
        return c.x >= minX && c.x <= maxX && c.y >= minY && c.y <= maxY;
    }
};

inline int GetShipLength(EShipType type)
{
    switch (type)
    {
    case EShipType::Carrier:    return 5;
    case EShipType::Battleship: return 4;
    case EShipType::Cruiser:    return 3;
    case EShipType::Submarine:  return 3;
    case EShipType::Destroyer:  return 2;
    default:                    return 2;
    }
}

inline const char* GetShipName(EShipType type)
{
    switch (type)
    {
    case EShipType::Carrier:    return "Carrier";
    case EShipType::Battleship: return "Battleship";
    case EShipType::Cruiser:    return "Cruiser";
    case EShipType::Submarine:  return "Submarine";
    case EShipType::Destroyer:  return "Destroyer";
    default:                    return "Vessel";
    }
}

inline const char* GetRuleModeName(EGameRuleMode mode)
{
    switch (mode)
    {
    case EGameRuleMode::IndividualClassic: return "Individual Grids (Classic)";
    case EGameRuleMode::IndividualSalvo:   return "Individual Grids (Salvo)";
    case EGameRuleMode::SharedOceanArena:  return "Shared Ocean Arena";
    default:                               return "Standard";
    }
}

inline int ComputeSharedArenaSize(int playerCount)
{
    if (playerCount <= 3) return 14;
    if (playerCount <= 5) return 18;
    return 22;
}

struct ShipInstance
{
    EShipType type = EShipType::Destroyer;
    uint8_t ownerSlot = 0;
    GridCoord origin{0, 0};
    EOrientation orientation = EOrientation::Horizontal;
    uint8_t length = 2;
    uint8_t hitMask = 0;
    bool placed = false;

    bool IsSunk() const
    {
        return placed && length > 0 && hitMask == static_cast<uint8_t>((1u << length) - 1u);
    }

    GridCoord GetSegmentCoord(int index) const
    {
        if (orientation == EOrientation::Horizontal)
        {
            return GridCoord{origin.x + index, origin.y};
        }
        return GridCoord{origin.x, origin.y + index};
    }

    int FindSegmentIndex(GridCoord c) const
    {
        if (!placed) return -1;
        for (int i = 0; i < static_cast<int>(length); ++i)
        {
            if (GetSegmentCoord(i) == c) return i;
        }
        return -1;
    }
};

struct ShotRecord
{
    uint8_t shooterSlot = 0;
    uint8_t targetSlot = 0;
    GridCoord coord{0, 0};
    EShotOutcome outcome = EShotOutcome::Invalid;
    uint8_t impactedOwnerSlot = 0xFF;
    EShipType sunkShipType = EShipType::Count;
    ShipInstance revealedShip{};
};

struct PlayerSlotInfo
{
    uint8_t slotIndex = 0;
    uint32_t peerId = 0;
    bool occupied = false;
    bool isBot = false;
    bool ready = false;
    bool placementDone = false;
    bool eliminated = false;
    bool connected = false;
    char playerName[64]{};
    uint8_t shipsRemaining = FLEET_SHIP_COUNT;
    uint16_t hitsScored = 0;
    uint16_t shotsFired = 0;
};

struct ChatEntry
{
    uint8_t senderSlot = 0;
    std::string senderName;
    std::string text;
};

struct DiscoveredSession
{
    std::string hostIp;
    uint16_t hostPort = DEFAULT_P2P_PORT;
    std::string sessionTitle;
    EGameRuleMode ruleMode = EGameRuleMode::IndividualClassic;
    uint8_t currentPlayers = 1;
    uint8_t maxPlayers = MAX_PLAYERS;
    EMatchPhase phase = EMatchPhase::Lobby;
    uint64_t lastSeenMs = 0;
};

} // namespace Battleship
