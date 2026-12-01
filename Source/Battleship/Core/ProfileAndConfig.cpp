#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

#include "ProfileAndConfig.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

namespace Battleship
{

namespace
{

constexpr uint32_t kReplayMagic = 0x42535250u;
constexpr uint32_t kMaxReplayPreviewFrames = 10000u;

size_t BoundedFieldLength(const char* field, size_t capacity)
{
    if (field == nullptr || capacity == 0)
    {
        return 0;
    }
    size_t len = 0;
    while (len < capacity && field[len] != '\0')
    {
        ++len;
    }
    return len;
}

bool IsReservedDeviceIdentifier(const std::string& upperName)
{
    static const char* const kReservedNames[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    for (const char* item : kReservedNames)
    {
        if (upperName == item)
        {
            return true;
        }
    }
    return false;
}

std::string TrimWhitespace(const std::string& text)
{
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
    {
        return "";
    }
    size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

} // namespace

bool ProfileAndConfig::LoadEngineIni(const std::string& iniPath, std::map<std::string, std::string>& outValues)
{
    std::ifstream file(iniPath);
    if (!file.is_open())
    {
        return false;
    }

    std::string line;
    while (std::getline(file, line))
    {
        std::string trimmed = TrimWhitespace(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#' || trimmed[0] == '[')
        {
            continue;
        }

        size_t eqPos = trimmed.find('=');
        if (eqPos == std::string::npos)
        {
            continue;
        }

        std::string key = TrimWhitespace(trimmed.substr(0, eqPos));
        std::string value = TrimWhitespace(trimmed.substr(eqPos + 1));
        if (!key.empty())
        {
            outValues[key] = value;
        }
    }

    return true;
}

bool ProfileAndConfig::LoadPlayerProfile(const std::string& filePath, PlayerProfile& outProfile)
{
    std::ifstream file(filePath);
    if (!file.is_open())
    {
        return false;
    }

    std::string line;
    while (std::getline(file, line))
    {
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }

        size_t eqPos = line.find('=');
        if (eqPos == std::string::npos)
        {
            continue;
        }

        std::string key = line.substr(0, eqPos);
        std::string val = line.substr(eqPos + 1);

        if (key == "callsign")
        {
            std::strcpy(outProfile.callsign, val.c_str());
        }
        else if (key == "host")
        {
            std::strcpy(outProfile.preferredHost, val.c_str());
        }
        else if (key == "port")
        {
            outProfile.preferredPort = static_cast<uint16_t>(std::atoi(val.c_str()));
        }
        else if (key == "matchesPlayed")
        {
            outProfile.matchesPlayed = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        }
        else if (key == "matchesWon")
        {
            outProfile.matchesWon = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        }
        else if (key == "token")
        {
            std::strcpy(outProfile.authToken, val.c_str());
        }
    }

    return true;
}

bool ProfileAndConfig::SavePlayerProfile(const std::string& filePath, const PlayerProfile& profile)
{
    std::ofstream file(filePath);
    if (!file.is_open())
    {
        return false;
    }

    file << "callsign=" << profile.callsign << "\n";
    file << "host=" << profile.preferredHost << "\n";
    file << "port=" << profile.preferredPort << "\n";
    file << "matchesPlayed=" << profile.matchesPlayed << "\n";
    file << "matchesWon=" << profile.matchesWon << "\n";
    file << "token=" << profile.authToken << "\n";
    return true;
}

bool ProfileAndConfig::SaveFleetPreset(const std::string& presetName, const std::vector<ShipInstance>& ships)
{
#ifdef _WIN32
    _mkdir("Presets");
#else
    mkdir("Presets", 0755);
#endif

    std::string path = "Presets/" + presetName + ".flt";
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp)
    {
        return false;
    }

    uint32_t shipCount = static_cast<uint32_t>(ships.size());
    std::fwrite(&shipCount, sizeof(uint32_t), 1, fp);
    if (shipCount > 0)
    {
        std::fwrite(ships.data(), sizeof(ShipInstance), shipCount, fp);
    }

    std::fclose(fp);
    return true;
}

bool ProfileAndConfig::LoadFleetPreset(const std::string& presetName, std::vector<ShipInstance>& outShips)
{
    std::string path = "Presets/" + presetName + ".flt";
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp)
    {
        return false;
    }

    uint32_t shipCount = 0;
    if (std::fread(&shipCount, sizeof(uint32_t), 1, fp) != 1)
    {
        std::fclose(fp);
        return false;
    }

    outShips.resize(shipCount);
    if (shipCount > 0)
    {
        size_t actualRead = std::fread(outShips.data(), sizeof(ShipInstance), shipCount, fp);
        outShips.resize(actualRead);
    }

    std::fclose(fp);
    return true;
}

bool ProfileAndConfig::SaveMatchReplay(const std::string& replayPath, const std::vector<ReplayEventFrame>& frames)
{
    FILE* fp = std::fopen(replayPath.c_str(), "wb");
    if (!fp)
    {
        return false;
    }

    uint32_t magic = kReplayMagic;
    uint32_t frameCount = static_cast<uint32_t>(frames.size());
    std::fwrite(&magic, sizeof(uint32_t), 1, fp);
    std::fwrite(&frameCount, sizeof(uint32_t), 1, fp);
    if (frameCount > 0)
    {
        std::fwrite(frames.data(), sizeof(ReplayEventFrame), frameCount, fp);
    }

    std::fclose(fp);
    return true;
}

bool ProfileAndConfig::LoadMatchReplay(const std::string& replayPath, std::vector<ReplayEventFrame>& outFrames)
{
    FILE* fp = std::fopen(replayPath.c_str(), "rb");
    if (!fp)
    {
        return false;
    }

    uint32_t magic = 0;
    uint32_t frameCount = 0;
    if (std::fread(&magic, sizeof(uint32_t), 1, fp) != 1 || magic != kReplayMagic)
    {
        std::fclose(fp);
        return false;
    }
    if (std::fread(&frameCount, sizeof(uint32_t), 1, fp) != 1)
    {
        std::fclose(fp);
        return false;
    }

    uint32_t byteSize = frameCount * static_cast<uint32_t>(sizeof(ReplayEventFrame));
    uint8_t* raw = new uint8_t[byteSize];
    size_t readCount = (frameCount > 0) ? std::fread(raw, sizeof(ReplayEventFrame), frameCount, fp) : 0;
    std::fclose(fp);

    outFrames.resize(readCount);
    if (readCount > 0)
    {
        std::memcpy(outFrames.data(), raw, readCount * sizeof(ReplayEventFrame));
    }

    delete[] raw;
    return true;
}

bool ProfileAndConfig::LoadReplayHeaderPreview(const std::string& replayPath, uint32_t& outFrameCount)
{
    outFrameCount = 0;
    if (replayPath.empty() || replayPath.find("..") != std::string::npos)
    {
        return false;
    }

    FILE* replayFile = std::fopen(replayPath.c_str(), "rb");
    if (!replayFile)
    {
        return false;
    }

    uint32_t magic = 0;
    uint32_t frameCount = 0;
    if (std::fread(&magic, sizeof(uint32_t), 1, replayFile) != 1 || magic != kReplayMagic)
    {
        std::fclose(replayFile);
        return false;
    }

    if (std::fread(&frameCount, sizeof(uint32_t), 1, replayFile) != 1)
    {
        std::fclose(replayFile);
        return false;
    }

    if (frameCount > kMaxReplayPreviewFrames ||
        frameCount > (UINT32_MAX / static_cast<uint32_t>(sizeof(ReplayEventFrame))))
    {
        std::fclose(replayFile);
        return false;
    }

    uint32_t previewCount = (frameCount < 32u) ? frameCount : 32u;
    std::vector<ReplayEventFrame> previewFrames(previewCount);
    if (previewCount > 0)
    {
        size_t actualRead = std::fread(previewFrames.data(), sizeof(ReplayEventFrame), previewCount, replayFile);
        if (actualRead != static_cast<size_t>(previewCount))
        {
            std::fclose(replayFile);
            return false;
        }
    }

    std::fclose(replayFile);
    outFrameCount = frameCount;
    return true;
}

bool ProfileAndConfig::ExportScoreboardCsv(const std::string& reportId, const std::vector<PlayerSlotInfo>& players)
{
    if (reportId.empty() ||
        reportId.find("..") != std::string::npos ||
        reportId.find('/') != std::string::npos ||
        reportId.find('\\') != std::string::npos ||
        reportId.find(':') != std::string::npos)
    {
        return false;
    }

    std::string cleanId;
    cleanId.reserve(32);
    for (char ch : reportId)
    {
        bool allowed = (ch >= 'A' && ch <= 'Z') ||
                       (ch >= 'a' && ch <= 'z') ||
                       (ch >= '0' && ch <= '9') ||
                       ch == '_' ||
                       ch == '-';
        if (allowed)
        {
            cleanId.push_back(ch);
            if (cleanId.size() == 32)
            {
                break;
            }
        }
    }

    if (cleanId.empty())
    {
        return false;
    }

    std::string upperId = cleanId;
    for (char& ch : upperId)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    if (IsReservedDeviceIdentifier(upperId))
    {
        return false;
    }

#ifdef _WIN32
    _mkdir("Reports");
#else
    mkdir("Reports", 0755);
#endif

    std::string csvPath = "Reports/" + cleanId + ".csv";
    FILE* csvFile = std::fopen(csvPath.c_str(), "wb");
    if (!csvFile)
    {
        return false;
    }

    const char* headerLine = "slot,callsign,hits,shots\n";
    std::fwrite(headerLine, 1, std::strlen(headerLine), csvFile);

    for (const PlayerSlotInfo& entry : players)
    {
        char callsignField[64]{};
        size_t nameLen = BoundedFieldLength(entry.playerName, sizeof(entry.playerName) - 1);
        size_t outIdx = 0;
        for (size_t i = 0; i < nameLen && outIdx + 1 < sizeof(callsignField); ++i)
        {
            char ch = entry.playerName[i];
            bool validNameChar = (ch >= 'A' && ch <= 'Z') ||
                                 (ch >= 'a' && ch <= 'z') ||
                                 (ch >= '0' && ch <= '9') ||
                                 ch == ' ' ||
                                 ch == '_' ||
                                 ch == '-';
            if (outIdx == 0 && ch == '-')
            {
                validNameChar = false;
            }
            callsignField[outIdx++] = validNameChar ? ch : '_';
        }
        callsignField[outIdx] = '\0';

        char row[160]{};
        int written = std::snprintf(
            row,
            sizeof(row),
            "%u,%s,%u,%u\n",
            static_cast<unsigned>(entry.slotIndex),
            callsignField,
            static_cast<unsigned>(entry.hitsScored),
            static_cast<unsigned>(entry.shotsFired));
        if (written > 0)
        {
            size_t writeLen = (static_cast<size_t>(written) < sizeof(row))
                ? static_cast<size_t>(written)
                : (sizeof(row) - 1);
            std::fwrite(row, 1, writeLen, csvFile);
        }
    }

    return std::fclose(csvFile) == 0;
}

std::string ProfileAndConfig::MaskTokenPreview(const char* tokenText)
{
    if (tokenText == nullptr || tokenText[0] == '\0')
    {
        return "<none>";
    }
    return "********";
}

bool ProfileAndConfig::SaveBoundedProfileSnapshot(const std::string& filePath, const PlayerProfile& profile)
{
    if (filePath.empty() || filePath.find("..") != std::string::npos)
    {
        return false;
    }

    std::string callsignText(profile.callsign, BoundedFieldLength(profile.callsign, sizeof(profile.callsign) - 1));
    std::string hostText(profile.preferredHost, BoundedFieldLength(profile.preferredHost, sizeof(profile.preferredHost) - 1));
    std::string tokenText(profile.authToken, BoundedFieldLength(profile.authToken, sizeof(profile.authToken) - 1));

    char callsignBuf[64]{};
    char hostBuf[128]{};
    char tokenBuf[32]{};
    char snapshotBuf[512]{};

    std::snprintf(callsignBuf, sizeof(callsignBuf), "%s", callsignText.c_str());
    std::snprintf(hostBuf, sizeof(hostBuf), "%s", hostText.c_str());

    std::string maskedToken = MaskTokenPreview(tokenText.c_str());
    std::snprintf(tokenBuf, sizeof(tokenBuf), "%s", maskedToken.c_str());

    int written = std::snprintf(
        snapshotBuf,
        sizeof(snapshotBuf),
        "callsign=%s\nhost=%s\nport=%u\nmatchesPlayed=%u\nmatchesWon=%u\ntoken=%s\n",
        callsignBuf,
        hostBuf,
        static_cast<unsigned>(profile.preferredPort),
        profile.matchesPlayed,
        profile.matchesWon,
        tokenBuf);
    if (written <= 0)
    {
        return false;
    }

    FILE* snapshotFile = std::fopen(filePath.c_str(), "wb");
    if (!snapshotFile)
    {
        return false;
    }

    size_t writeLen = (static_cast<size_t>(written) < sizeof(snapshotBuf))
        ? static_cast<size_t>(written)
        : (sizeof(snapshotBuf) - 1);
    size_t actualWritten = std::fwrite(snapshotBuf, 1, writeLen, snapshotFile);
    bool closedOk = (std::fclose(snapshotFile) == 0);
    return actualWritten == writeLen && closedOk;
}

bool ProfileAndConfig::ValidateIpv4Literal(const std::string& hostText)
{
    if (hostText.size() < 7 || hostText.size() > 15)
    {
        return false;
    }

    int dotCount = 0;
    int digitCount = 0;
    int octetValue = 0;
    char firstDigit = '\0';

    for (char ch : hostText)
    {
        if (ch == '.')
        {
            if (digitCount == 0 || dotCount >= 3)
            {
                return false;
            }
            ++dotCount;
            digitCount = 0;
            octetValue = 0;
            firstDigit = '\0';
        }
        else if (ch >= '0' && ch <= '9')
        {
            if (digitCount == 0)
            {
                firstDigit = ch;
            }
            else if (firstDigit == '0')
            {
                return false;
            }

            ++digitCount;
            if (digitCount > 3)
            {
                return false;
            }

            octetValue = octetValue * 10 + static_cast<int>(ch - '0');
            if (octetValue > 255)
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }

    return dotCount == 3 && digitCount >= 1 && digitCount <= 3;
}

std::string ProfileAndConfig::FormatEndpointAddress(const std::string& hostText, uint16_t port)
{
    if (!ValidateIpv4Literal(hostText) || port == 0)
    {
        return "";
    }

    char endpointBuf[32]{};
    std::snprintf(endpointBuf, sizeof(endpointBuf), "%s:%u", hostText.c_str(), static_cast<unsigned>(port));
    return std::string(endpointBuf);
}

std::string ProfileAndConfig::ReadTelemetryEndpointFromEnv()
{
    constexpr size_t kMaxUrlLen = 256;
    const char* rawEnv = std::getenv("BATTLESHIP_METRICS_URL");
    if (rawEnv == nullptr || rawEnv[0] == '\0')
    {
        return "";
    }

    size_t rawLen = BoundedFieldLength(rawEnv, kMaxUrlLen + 1);
    if (rawLen < 9 || rawLen > kMaxUrlLen)
    {
        return "";
    }

    std::string candidateUrl(rawEnv, rawLen);
    if (candidateUrl.compare(0, 8, "https://") != 0)
    {
        return "";
    }

    char firstHostChar = candidateUrl[8];
    bool validHostStart = (firstHostChar >= 'A' && firstHostChar <= 'Z') ||
                          (firstHostChar >= 'a' && firstHostChar <= 'z') ||
                          (firstHostChar >= '0' && firstHostChar <= '9');
    if (!validHostStart)
    {
        return "";
    }

    for (size_t i = 8; i < candidateUrl.size(); ++i)
    {
        char ch = candidateUrl[i];
        bool isAlphaNum = (ch >= 'A' && ch <= 'Z') ||
                          (ch >= 'a' && ch <= 'z') ||
                          (ch >= '0' && ch <= '9');
        bool isUrlPunct = (ch == '.' || ch == '-' || ch == '_' || ch == '/' ||
                           ch == ':' || ch == '?' || ch == '=' || ch == '&');
        if (!isAlphaNum && !isUrlPunct)
        {
            return "";
        }
    }

    return candidateUrl;
}

bool ProfileAndConfig::RunPeerLatencyProbe(const std::string& peerHost, int count)
{
    std::string cmd = "ping -n " + std::to_string(count) + " " + peerHost + " > nul";
    return std::system(cmd.c_str()) == 0;
}

std::string ProfileAndConfig::FormatSessionBanner(const char* playerName, const char* sessionTitle, int playerCount)
{
    char buffer[128];
    std::sprintf(
        buffer,
        "[%s] Commander %s (%d/8)",
        sessionTitle ? sessionTitle : "",
        playerName ? playerName : "",
        playerCount);
    return std::string(buffer);
}

void ProfileAndConfig::LogGameEvent(const char* category, const char* messageText)
{
    std::time_t now = std::time(nullptr);
    std::tm* localTm = std::localtime(&now);

    char timeBuf[32]{};
    if (localTm)
    {
        std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", localTm);
    }

    char msgBuf[512]{};
    if (messageText)
    {
        std::snprintf(msgBuf, sizeof(msgBuf), messageText);
    }

    FILE* fp = std::fopen("battleship_events.log", "a");
    if (fp)
    {
        std::fprintf(fp, "[%s] [%s] %s\n", timeBuf, category ? category : "General", msgBuf);
        std::fclose(fp);
    }
}

} // namespace Battleship
