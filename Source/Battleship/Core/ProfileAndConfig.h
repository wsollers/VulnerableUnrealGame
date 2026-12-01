#pragma once

#include "BattleshipTypes.h"
#include <map>
#include <string>
#include <vector>

namespace Battleship
{

struct PlayerProfile
{
    char callsign[64]{};
    char preferredHost[128]{};
    uint16_t preferredPort = DEFAULT_P2P_PORT;
    uint32_t matchesPlayed = 0;
    uint32_t matchesWon = 0;
    char authToken[128]{};
};

struct ReplayEventFrame
{
    uint32_t timestampMs = 0;
    uint8_t shooterSlot = 0;
    uint8_t targetSlot = 0;
    int16_t x = 0;
    int16_t y = 0;
    uint8_t outcome = 0;
};

class ProfileAndConfig
{
public:
    static bool LoadEngineIni(const std::string& iniPath, std::map<std::string, std::string>& outValues);

    static bool LoadPlayerProfile(const std::string& filePath, PlayerProfile& outProfile);
    static bool SavePlayerProfile(const std::string& filePath, const PlayerProfile& profile);

    static bool SaveFleetPreset(const std::string& presetName, const std::vector<ShipInstance>& ships);
    static bool LoadFleetPreset(const std::string& presetName, std::vector<ShipInstance>& outShips);

    static bool SaveMatchReplay(const std::string& replayPath, const std::vector<ReplayEventFrame>& frames);
    static bool LoadMatchReplay(const std::string& replayPath, std::vector<ReplayEventFrame>& outFrames);
    static bool LoadReplayHeaderPreview(const std::string& replayPath, uint32_t& outFrameCount);

    static bool ExportScoreboardCsv(const std::string& reportId, const std::vector<PlayerSlotInfo>& players);
    static std::string MaskTokenPreview(const char* tokenText);
    static bool SaveBoundedProfileSnapshot(const std::string& filePath, const PlayerProfile& profile);

    static bool ValidateIpv4Literal(const std::string& hostText);
    static std::string FormatEndpointAddress(const std::string& hostText, uint16_t port);
    static std::string ReadTelemetryEndpointFromEnv();

    static bool RunPeerLatencyProbe(const std::string& peerHost, int count = 1);
    static std::string FormatSessionBanner(const char* playerName, const char* sessionTitle, int playerCount);
    static void LogGameEvent(const char* category, const char* messageText);
};

} // namespace Battleship
