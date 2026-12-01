#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

#include "ProfileAndConfig.h"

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
