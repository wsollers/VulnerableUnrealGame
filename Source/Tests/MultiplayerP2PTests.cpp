#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

#include "BattleshipBoard.h"
#include "BattleshipGameLogic.h"
#include "ProfileAndConfig.h"
#include "P2PProtocol.h"
#include "P2PPeerNode.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#endif

using namespace Battleship;

namespace
{

int gFailures = 0;

void CheckImpl(bool cond, const char* expr, int line)
{
    if (!cond)
    {
        std::cerr << "[FAIL] Line " << line << ": " << expr << "\n";
        ++gFailures;
    }
}

#define CHECK(expr) CheckImpl((expr), #expr, __LINE__)
#define REQUIRE(expr) \
    do { \
        if (!(expr)) { \
            CheckImpl(false, #expr, __LINE__); \
            return; \
        } \
    } while (0)

void SleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void TestIndividualClassicMatches()
{
    std::cout << "[TEST] IndividualClassic 2-player and 4-player matches...\n";

    {
        BattleshipGameLogic game;
        game.ResetMatch(EGameRuleMode::IndividualClassic);
        CHECK(game.AssignNextFreeSlot(101, "Alpha", false) == 0);
        CHECK(game.AssignNextFreeSlot(102, "Bravo", false) == 1);
        REQUIRE(game.StartPlacementPhase());

        REQUIRE(game.PlacePlayerShip(0, EShipType::Carrier, {0, 0}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(0, EShipType::Battleship, {0, 1}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(0, EShipType::Cruiser, {0, 2}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(0, EShipType::Submarine, {0, 3}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(0, EShipType::Destroyer, {0, 4}, EOrientation::Horizontal));

        REQUIRE(game.PlacePlayerShip(1, EShipType::Carrier, {2, 0}, EOrientation::Vertical));
        REQUIRE(game.PlacePlayerShip(1, EShipType::Battleship, {4, 0}, EOrientation::Vertical));
        REQUIRE(game.PlacePlayerShip(1, EShipType::Cruiser, {6, 0}, EOrientation::Vertical));
        REQUIRE(game.PlacePlayerShip(1, EShipType::Submarine, {8, 0}, EOrientation::Vertical));
        REQUIRE(game.PlacePlayerShip(1, EShipType::Destroyer, {9, 5}, EOrientation::Vertical));

        REQUIRE(game.MarkPlacementComplete(0));
        REQUIRE(game.MarkPlacementComplete(1));
        REQUIRE(game.TryBeginBattlePhase());
        CHECK(game.GetPhase() == EMatchPhase::Battle);
        CHECK(game.GetActiveTurnSlot() == 0);

        auto enemyShipCells = game.GetIndividualBoard(1).GetPlayerShips(1);
        REQUIRE(enemyShipCells.size() == 5);

        std::vector<GridCoord> allTargetCoords;
        for (const auto& s : enemyShipCells)
        {
            for (int i = 0; i < static_cast<int>(s.length); ++i)
            {
                allTargetCoords.push_back(s.GetSegmentCoord(i));
            }
        }
        CHECK(allTargetCoords.size() == 17);

        int missRow = 9;
        int missCol = 0;
        bool sawHit = false;
        bool sawSunk = false;
        bool sawEliminated = false;

        for (size_t idx = 0; idx < allTargetCoords.size(); ++idx)
        {
            REQUIRE(game.GetActiveTurnSlot() == 0);
            ShotRecord r0 = game.ExecuteShot(0, 1, allTargetCoords[idx]);
            if (r0.outcome == EShotOutcome::Hit) sawHit = true;
            if (r0.outcome == EShotOutcome::Sunk)
            {
                sawSunk = true;
                CHECK(r0.revealedShip.placed);
                CHECK(r0.revealedShip.IsSunk());
            }
            if (r0.outcome == EShotOutcome::PlayerEliminated)
            {
                sawEliminated = true;
                break;
            }

            REQUIRE(game.GetActiveTurnSlot() == 1);
            ShotRecord r1 = game.ExecuteShot(1, 0, {missCol, missRow});
            CHECK(r1.outcome == EShotOutcome::Miss);
            ++missCol;
            if (missCol >= 10)
            {
                missCol = 0;
                --missRow;
            }
        }

        CHECK(sawHit);
        CHECK(sawSunk);
        CHECK(sawEliminated);
        CHECK(game.GetPhase() == EMatchPhase::GameOver);
        CHECK(game.GetWinnerSlot() == 0);
        CHECK(game.GetPlayer(1).eliminated);
    }

    {
        BattleshipGameLogic game4;
        game4.ResetMatch(EGameRuleMode::IndividualClassic);
        for (int i = 0; i < 4; ++i)
        {
            char name[16];
            std::snprintf(name, sizeof(name), "Bot%d", i);
            CHECK(game4.AssignNextFreeSlot(200 + i, name, true) == i);
        }
        REQUIRE(game4.StartPlacementPhase());
        REQUIRE(game4.AreAllPlacementsComplete());
        REQUIRE(game4.TryBeginBattlePhase());

        int guard = 0;
        while (game4.GetPhase() == EMatchPhase::Battle && guard < 2000)
        {
            uint8_t active = game4.GetActiveTurnSlot();
            uint8_t target = 0xFF;
            GridCoord coord{};
            REQUIRE(game4.ComputeBotMove(active, target, coord, 9000u + guard));
            ShotRecord rec = game4.ExecuteShot(active, target, coord);
            CHECK(rec.outcome != EShotOutcome::Invalid && rec.outcome != EShotOutcome::AlreadyShot);
            ++guard;
        }

        CHECK(game4.GetPhase() == EMatchPhase::GameOver);
        CHECK(game4.GetWinnerSlot() >= 0 && game4.GetWinnerSlot() < 4);
        CHECK(game4.GetSurvivingPlayerCount() == 1);
    }
}

void TestIndividualSalvoMatch()
{
    std::cout << "[TEST] IndividualSalvo 4-player match...\n";

    BattleshipGameLogic game;
    game.ResetMatch(EGameRuleMode::IndividualSalvo);
    for (int i = 0; i < 4; ++i)
    {
        char name[16];
        std::snprintf(name, sizeof(name), "Cmdr%d", i);
        CHECK(game.AssignNextFreeSlot(300 + i, name, false) == i);
    }
    REQUIRE(game.StartPlacementPhase());

    for (int i = 0; i < 4; ++i)
    {
        REQUIRE(game.PlacePlayerShip(static_cast<uint8_t>(i), EShipType::Carrier, {0, 0}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(static_cast<uint8_t>(i), EShipType::Battleship, {0, 1}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(static_cast<uint8_t>(i), EShipType::Cruiser, {0, 2}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(static_cast<uint8_t>(i), EShipType::Submarine, {0, 3}, EOrientation::Horizontal));
        REQUIRE(game.PlacePlayerShip(static_cast<uint8_t>(i), EShipType::Destroyer, {0, 4}, EOrientation::Horizontal));
        REQUIRE(game.MarkPlacementComplete(static_cast<uint8_t>(i)));
    }

    REQUIRE(game.TryBeginBattlePhase());
    CHECK(game.GetActiveTurnSlot() == 0);
    CHECK(game.GetShotsRemainingInTurn() == 5);

    auto finishCurrentSalvoOnEmptyWater = [&](uint8_t shooter, uint8_t target, int baseRow) {
        int col = 0;
        while (game.GetPhase() == EMatchPhase::Battle && game.GetActiveTurnSlot() == shooter)
        {
            GridCoord c{col % 10, baseRow + (col / 10)};
            if (!game.GetIndividualBoard(target).HasBeenTargeted(c))
            {
                game.ExecuteShot(shooter, target, c);
            }
            ++col;
        }
    };

    const std::array<int, 4> rowsToSinkOnP0 = {4, 3, 2, 1};
    const std::array<int, 4> expectedSalvoAfter = {4, 3, 2, 1};

    for (size_t step = 0; step < rowsToSinkOnP0.size(); ++step)
    {
        uint8_t p0 = 0;
        REQUIRE(game.GetActiveTurnSlot() == p0);
        CHECK(game.GetShotsRemainingInTurn() == static_cast<int>(5 - step));
        finishCurrentSalvoOnEmptyWater(0, 2, 5 + static_cast<int>(step));

        REQUIRE(game.GetActiveTurnSlot() == 1);
        int row = rowsToSinkOnP0[step];
        int len = (row == 4) ? 2 : ((row == 3 || row == 2) ? 3 : 4);
        for (int x = 0; x < len; ++x)
        {
            ShotRecord r = game.ExecuteShot(1, 0, {x, row});
            CHECK(r.outcome == EShotOutcome::Hit || r.outcome == EShotOutcome::Sunk);
        }
        finishCurrentSalvoOnEmptyWater(1, 3, 5 + static_cast<int>(step));

        if (game.GetActiveTurnSlot() == 2)
        {
            finishCurrentSalvoOnEmptyWater(2, 3, 5 + static_cast<int>(step));
        }
        if (game.GetActiveTurnSlot() == 3)
        {
            finishCurrentSalvoOnEmptyWater(3, 2, 5 + static_cast<int>(step));
        }

        REQUIRE(game.GetActiveTurnSlot() == 0);
        CHECK(game.GetShotsRemainingInTurn() == expectedSalvoAfter[step]);
    }

    int guard = 0;
    while (game.GetPhase() == EMatchPhase::Battle && guard < 3000)
    {
        uint8_t active = game.GetActiveTurnSlot();
        uint8_t target = 0xFF;
        GridCoord coord{};
        REQUIRE(game.ComputeBotMove(active, target, coord, 42000u + guard));
        game.ExecuteShot(active, target, coord);
        ++guard;
    }

    CHECK(game.GetPhase() == EMatchPhase::GameOver);
    CHECK(game.GetWinnerSlot() >= 0 && game.GetWinnerSlot() < 4);
}

void TestSharedOceanArena8Players()
{
    std::cout << "[TEST] SharedOceanArena 8-player match...\n";

    BattleshipGameLogic game;
    game.ResetMatch(EGameRuleMode::SharedOceanArena);
    for (int i = 0; i < 8; ++i)
    {
        char name[16];
        std::snprintf(name, sizeof(name), "Fleet%d", i);
        CHECK(game.AssignNextFreeSlot(400 + i, name, false) == i);
    }

    REQUIRE(game.StartPlacementPhase());
    CHECK(game.GetSharedBoard().GetWidth() == 22);
    CHECK(game.GetSharedBoard().GetHeight() == 22);

    std::vector<SectorBounds> sectors(8);
    for (int i = 0; i < 8; ++i)
    {
        sectors[i] = game.GetPlacementBoundsForSlot(static_cast<uint8_t>(i));
        CHECK((sectors[i].maxX - sectors[i].minX + 1) >= 7);
        CHECK((sectors[i].maxY - sectors[i].minY + 1) >= 7);

        for (int j = 0; j < i; ++j)
        {
            bool xDisjoint = sectors[i].maxX < sectors[j].minX || sectors[j].maxX < sectors[i].minX;
            bool yDisjoint = sectors[i].maxY < sectors[j].minY || sectors[j].maxY < sectors[i].minY;
            CHECK(xDisjoint || yDisjoint);
        }

        REQUIRE(game.AutoPlaceForPlayer(static_cast<uint8_t>(i), 7000u + i));
        REQUIRE(game.MarkPlacementComplete(static_cast<uint8_t>(i)));
    }

    CHECK(game.GetSharedBoard().GetShips().size() == 40);

    auto p1Ships = game.GetSharedBoard().GetPlayerShips(1);
    REQUIRE(p1Ships.size() == 5);
    GridCoord enemySeg = p1Ships[0].GetSegmentCoord(0);
    CHECK(game.GetSharedBoard().GetVisibleCellState(enemySeg, 0, false) == ECellState::Empty);
    CHECK(game.GetSharedBoard().GetVisibleCellState(enemySeg, 1, false) == ECellState::Ship);
    CHECK(game.GetSharedBoard().GetVisibleShips(0, false).size() == 5);

    REQUIRE(game.TryBeginBattlePhase());

    auto p0Ships = game.GetSharedBoard().GetPlayerShips(0);
    ShotRecord selfFire = game.ExecuteShot(0, 0xFF, p0Ships[0].GetSegmentCoord(0));
    CHECK(selfFire.outcome == EShotOutcome::Invalid);

    bool verifiedSunkReveal = false;
    int guard = 0;
    while (game.GetPhase() == EMatchPhase::Battle && guard < 4000)
    {
        uint8_t active = game.GetActiveTurnSlot();
        uint8_t target = 0xFF;
        GridCoord coord{};
        REQUIRE(game.ComputeBotMove(active, target, coord, 80000u + guard));
        ShotRecord rec = game.ExecuteShot(active, target, coord);
        CHECK(rec.outcome != EShotOutcome::Invalid && rec.outcome != EShotOutcome::AlreadyShot);

        if ((rec.outcome == EShotOutcome::Sunk || rec.outcome == EShotOutcome::PlayerEliminated) &&
            rec.impactedOwnerSlot != 0)
        {
            auto visFor0 = game.GetSharedBoard().GetVisibleShips(0, false);
            bool foundSunk = false;
            for (const auto& s : visFor0)
            {
                if (s.ownerSlot == rec.impactedOwnerSlot && s.type == rec.sunkShipType && s.IsSunk())
                {
                    foundSunk = true;
                    break;
                }
            }
            CHECK(foundSunk);
            verifiedSunkReveal = true;
        }
        ++guard;
    }

    CHECK(verifiedSunkReveal);
    CHECK(game.GetPhase() == EMatchPhase::GameOver);
    CHECK(game.GetSurvivingPlayerCount() == 1);
    CHECK(game.GetWinnerSlot() >= 0 && game.GetWinnerSlot() < 8);
}

void TestConfigAndProtocolHelpers()
{
    std::cout << "[TEST] ProfileAndConfig and P2PProtocol serialization...\n";

    std::string banner = ProfileAndConfig::FormatSessionBanner("Vance", "Pacific Clash", 6);
    CHECK(banner == "[Pacific Clash] Commander Vance (6/8)");

    std::string token = P2PProtocol::GenerateSessionToken("Vance");
    CHECK(token.size() == 32);

    BattleshipBoard board;
    REQUIRE(board.AutoPlaceFleet(2, 555u, nullptr));
    auto ships = board.GetPlayerShips(2);
    auto fleetBytes = P2PProtocol::SerializeFleet(2, ships);

    uint8_t outSlot = 0;
    std::vector<ShipInstance> outShips;
    REQUIRE(P2PProtocol::DeserializeFleet(fleetBytes.data(), fleetBytes.size(), outSlot, outShips));
    CHECK(outSlot == 2);
    CHECK(outShips.size() == 5);

    auto chatBytes = P2PProtocol::SerializeChat(3, "Admiral", "Enemy sighted!");
    uint8_t chatSlot = 0;
    std::string chatName;
    std::string chatMsg;
    REQUIRE(P2PProtocol::DeserializeChat(chatBytes.data(), chatBytes.size(), chatSlot, chatName, chatMsg));
    CHECK(chatSlot == 3);
    CHECK(chatName == "Admiral");
    CHECK(chatMsg == "Enemy sighted!");

    std::vector<PlayerSlotInfo> standings(2);
    standings[0].slotIndex = 0;
    standings[0].occupied = true;
    std::snprintf(standings[0].playerName, sizeof(standings[0].playerName), "Vance");
    standings[0].hitsScored = 17;
    standings[0].shotsFired = 29;
    standings[1].slotIndex = 1;
    standings[1].occupied = true;
    std::snprintf(standings[1].playerName, sizeof(standings[1].playerName), "Halsey");
    standings[1].hitsScored = 11;
    standings[1].shotsFired = 28;

    CHECK(ProfileAndConfig::ExportScoreboardCsv("MatchReport_01", standings));
    {
        std::ifstream csvIn("Reports/MatchReport_01.csv");
        CHECK(csvIn.is_open());
        std::ostringstream csvContents;
        csvContents << csvIn.rdbuf();
        std::string csvText = csvContents.str();
        CHECK(csvText.find("slot,callsign,hits,shots\n") == 0);
        CHECK(csvText.find("0,Vance,17,29\n") != std::string::npos);
        CHECK(csvText.find("1,Halsey,11,28\n") != std::string::npos);
    }
    std::remove("Reports/MatchReport_01.csv");

    std::string longReportId = "Match_2026_12_01_Extended_Identifier_Alpha_Bravo";
    CHECK(ProfileAndConfig::ExportScoreboardCsv(longReportId, standings));
    std::string clampedCsv = "Reports/" + longReportId.substr(0, 32) + ".csv";
    {
        std::ifstream clampedIn(clampedCsv);
        CHECK(clampedIn.is_open());
    }
    std::remove(clampedCsv.c_str());
    CHECK(!ProfileAndConfig::ExportScoreboardCsv("", standings));
    CHECK(!ProfileAndConfig::ExportScoreboardCsv("../outside", standings));
    CHECK(!ProfileAndConfig::ExportScoreboardCsv("..\\outside", standings));
    CHECK(!ProfileAndConfig::ExportScoreboardCsv("nested/report", standings));
    CHECK(!ProfileAndConfig::ExportScoreboardCsv("CON", standings));
#ifdef _WIN32
    _rmdir("Reports");
#endif

    CHECK(ProfileAndConfig::MaskTokenPreview(nullptr) == "<none>");
    CHECK(ProfileAndConfig::MaskTokenPreview("") == "<none>");
    CHECK(ProfileAndConfig::MaskTokenPreview("tok_live_987654321") == "********");

    PlayerProfile snapshotProf{};
    std::snprintf(snapshotProf.callsign, sizeof(snapshotProf.callsign), "Nimitz");
    std::snprintf(snapshotProf.preferredHost, sizeof(snapshotProf.preferredHost), "192.168.10.20");
    snapshotProf.preferredPort = 27779;
    snapshotProf.matchesPlayed = 14;
    snapshotProf.matchesWon = 9;
    std::snprintf(snapshotProf.authToken, sizeof(snapshotProf.authToken), "session_secret_value_42");

    const char* snapshotFile = "unit_profile_snapshot.cfg";
    REQUIRE(ProfileAndConfig::SaveBoundedProfileSnapshot(snapshotFile, snapshotProf));
    {
        std::ifstream snapIn(snapshotFile);
        REQUIRE(snapIn.is_open());
        std::ostringstream snapStream;
        snapStream << snapIn.rdbuf();
        std::string snapText = snapStream.str();
        CHECK(snapText.find("callsign=Nimitz") != std::string::npos);
        CHECK(snapText.find("token=********") != std::string::npos);
        CHECK(snapText.find("session_secret_value_42") == std::string::npos);
    }
    std::remove(snapshotFile);
    CHECK(!ProfileAndConfig::SaveBoundedProfileSnapshot("../bad_snapshot.cfg", snapshotProf));

    std::vector<ReplayEventFrame> replayFrames(3);
    replayFrames[0] = ReplayEventFrame{120u, 0, 1, 3, 4, 2};
    replayFrames[1] = ReplayEventFrame{260u, 1, 0, 5, 5, 3};
    replayFrames[2] = ReplayEventFrame{410u, 0, 1, 3, 5, 4};
    const char* replayFile = "unit_replay_preview.bsrp";
    REQUIRE(ProfileAndConfig::SaveMatchReplay(replayFile, replayFrames));
    uint32_t previewFrames = 0;
    CHECK(ProfileAndConfig::LoadReplayHeaderPreview(replayFile, previewFrames));
    CHECK(previewFrames == 3u);
    std::remove(replayFile);

    const char* oversizedReplayFile = "unit_replay_oversized.bsrp";
    {
        FILE* rawReplay = std::fopen(oversizedReplayFile, "wb");
        REQUIRE(rawReplay != nullptr);
        uint32_t magic = 0x42535250u;
        uint32_t hugeCount = 50000u;
        std::fwrite(&magic, sizeof(uint32_t), 1, rawReplay);
        std::fwrite(&hugeCount, sizeof(uint32_t), 1, rawReplay);
        std::fclose(rawReplay);
    }
    uint32_t rejectedFrames = 99u;
    CHECK(!ProfileAndConfig::LoadReplayHeaderPreview(oversizedReplayFile, rejectedFrames));
    CHECK(rejectedFrames == 0u);
    std::remove(oversizedReplayFile);

    CHECK(ProfileAndConfig::ValidateIpv4Literal("127.0.0.1"));
    CHECK(ProfileAndConfig::ValidateIpv4Literal("0.0.0.0"));
    CHECK(ProfileAndConfig::ValidateIpv4Literal("192.168.1.255"));
    CHECK(!ProfileAndConfig::ValidateIpv4Literal(""));
    CHECK(!ProfileAndConfig::ValidateIpv4Literal("256.1.1.1"));
    CHECK(!ProfileAndConfig::ValidateIpv4Literal("127.0.1"));
    CHECK(!ProfileAndConfig::ValidateIpv4Literal("127.0.0.1.2"));
    CHECK(!ProfileAndConfig::ValidateIpv4Literal("01.2.3.4"));
    CHECK(!ProfileAndConfig::ValidateIpv4Literal("127.0.0.1 & calc"));
    CHECK(ProfileAndConfig::FormatEndpointAddress("10.20.30.40", 27777) == "10.20.30.40:27777");
    CHECK(ProfileAndConfig::FormatEndpointAddress("999.20.30.40", 27777).empty());

    std::vector<PeerEndpointRecord> peerIn(2);
    peerIn[0].slot = 0;
    peerIn[0].peerId = 1001u;
    std::snprintf(peerIn[0].ipAddress, sizeof(peerIn[0].ipAddress), "127.0.0.1");
    std::snprintf(peerIn[0].playerName, sizeof(peerIn[0].playerName), "Host");
    peerIn[1].slot = 1;
    peerIn[1].peerId = 1002u;
    std::snprintf(peerIn[1].ipAddress, sizeof(peerIn[1].ipAddress), "127.0.0.1");
    std::snprintf(peerIn[1].playerName, sizeof(peerIn[1].playerName), "Wingman");

    auto peerBytes = P2PProtocol::SerializePeerList(EGameRuleMode::IndividualSalvo, EMatchPhase::Lobby, peerIn);
    EGameRuleMode parsedMode = EGameRuleMode::IndividualClassic;
    EMatchPhase parsedPhase = EMatchPhase::Battle;
    std::vector<PeerEndpointRecord> peerOut;
    REQUIRE(P2PProtocol::DeserializePeerList(peerBytes.data(), peerBytes.size(), parsedMode, parsedPhase, peerOut));
    CHECK(parsedMode == EGameRuleMode::IndividualSalvo);
    CHECK(parsedPhase == EMatchPhase::Lobby);
    CHECK(peerOut.size() == 2);

    std::vector<uint8_t> excessivePeers(3 + 9 * sizeof(PeerEndpointRecord), 0);
    excessivePeers[2] = 9;
    CHECK(!P2PProtocol::DeserializePeerList(excessivePeers.data(), excessivePeers.size(), parsedMode, parsedPhase, peerOut));

    auto hbBytes = P2PProtocol::PackHeartbeatFrame(4500u, 3u, EMatchPhase::Battle, "nominal");
    HeartbeatFrame hbParsed{};
    REQUIRE(P2PProtocol::UnpackHeartbeatFrame(hbBytes.data(), hbBytes.size(), hbParsed));
    CHECK(hbParsed.uptimeMs == 4500u);
    CHECK(hbParsed.activePeers == 3u);
    CHECK(hbParsed.matchPhase == static_cast<uint8_t>(EMatchPhase::Battle));
    CHECK(std::string(hbParsed.statusTag) == "nominal");
    CHECK(!P2PProtocol::UnpackHeartbeatFrame(hbBytes.data(), hbBytes.size() - 1, hbParsed));

    const uint8_t macRef[16] = {
        0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88
    };
    uint8_t macSame[16]{};
    std::memcpy(macSame, macRef, sizeof(macRef));
    uint8_t macDiff[16]{};
    std::memcpy(macDiff, macRef, sizeof(macRef));
    macDiff[15] ^= 0x01u;
    CHECK(P2PProtocol::ConstantTimeVerifyMac(macRef, macSame, sizeof(macRef)));
    CHECK(!P2PProtocol::ConstantTimeVerifyMac(macRef, macDiff, sizeof(macRef)));
    CHECK(!P2PProtocol::ConstantTimeVerifyMac(nullptr, macSame, sizeof(macRef)));
    CHECK(!P2PProtocol::ConstantTimeVerifyMac(macRef, macSame, 0));

    std::vector<uint8_t> cellGrid(100, 0);
    cellGrid[12] = static_cast<uint8_t>(ECellState::Ship);
    uint32_t crcA = P2PProtocol::ComputeBoardStateChecksum(cellGrid.data(), cellGrid.size());
    CHECK(crcA != 0u);
    cellGrid[12] = static_cast<uint8_t>(ECellState::Hit);
    uint32_t crcB = P2PProtocol::ComputeBoardStateChecksum(cellGrid.data(), cellGrid.size());
    CHECK(crcB != 0u && crcB != crcA);
    CHECK(P2PProtocol::ComputeBoardStateChecksum(nullptr, 10) == 0u);
    std::vector<uint8_t> tooLargeGrid(MAX_GRID_SIZE * MAX_GRID_SIZE + 1, 1);
    CHECK(P2PProtocol::ComputeBoardStateChecksum(tooLargeGrid.data(), tooLargeGrid.size()) == 0u);

#ifdef _WIN32
    _putenv_s("BATTLESHIP_METRICS_URL", "");
    CHECK(ProfileAndConfig::ReadTelemetryEndpointFromEnv().empty());
    _putenv_s("BATTLESHIP_METRICS_URL", "http://metrics.navalcommand.local/events");
    CHECK(ProfileAndConfig::ReadTelemetryEndpointFromEnv().empty());
    _putenv_s("BATTLESHIP_METRICS_URL", "https://metrics.navalcommand.local:8443/v1/events");
    CHECK(ProfileAndConfig::ReadTelemetryEndpointFromEnv() == "https://metrics.navalcommand.local:8443/v1/events");
    _putenv_s("BATTLESHIP_METRICS_URL", "https://metrics.navalcommand.local/events;calc");
    CHECK(ProfileAndConfig::ReadTelemetryEndpointFromEnv().empty());
    _putenv_s("BATTLESHIP_METRICS_URL", "");
#endif

    P2PPeerNode localCheckNode;
    REQUIRE(localCheckNode.StartNode(DEFAULT_P2P_PORT + 10, "DiagCmdr"));
    localCheckNode.HostNewLobby(EGameRuleMode::IndividualClassic, "DiagLobby");
    CHECK(localCheckNode.ComputeLocalBoardChecksum() != 0u);
    CHECK(localCheckNode.GetTelemetryEndpoint().empty());
    CHECK(localCheckNode.ExportMatchStandings("PeerStandings_01"));
    std::remove("Reports/PeerStandings_01.csv");
#ifdef _WIN32
    _rmdir("Reports");
#endif
    localCheckNode.StopNode();
}

void TestLiveP2P6PlayerWithBots()
{
    std::cout << "[TEST] Live P2P UDP 6-player match (4 peers + 2 bots)...\n";

    std::vector<std::unique_ptr<P2PPeerNode>> peers(4);
    std::vector<int> sunkCallbacks(4, 0);
    std::vector<int> soundCallbacks(4, 0);

    for (int i = 0; i < 4; ++i)
    {
        peers[i] = std::make_unique<P2PPeerNode>();
        char name[32];
        std::snprintf(name, sizeof(name), "PeerHuman%d", i);
        REQUIRE(peers[i]->StartNode(DEFAULT_P2P_PORT, name));

        peers[i]->SetShotEventCallback([&, i](const ShotRecord& rec) {
            if (rec.outcome == EShotOutcome::Sunk || rec.outcome == EShotOutcome::PlayerEliminated)
            {
                if (rec.revealedShip.placed && rec.revealedShip.IsSunk())
                {
                    ++sunkCallbacks[i];
                }
            }
        });
        peers[i]->SetSoundCueCallback([&, i](ESoundCue) {
            ++soundCallbacks[i];
        });
    }

    auto pumpAll = [&](float dt, int loops = 4) {
        for (int k = 0; k < loops; ++k)
        {
            for (auto& p : peers)
            {
                p->PollNetwork(dt);
            }
            SleepMs(2);
        }
    };

    peers[0]->HostNewLobby(EGameRuleMode::IndividualClassic, "Six Fleet Skirmish");
    peers[1]->BroadcastDiscoveryQuery();

    for (int attempt = 0; attempt < 40 && peers[1]->GetDiscoveredSessions().empty(); ++attempt)
    {
        pumpAll(0.01f, 2);
    }
    REQUIRE(!peers[1]->GetDiscoveredSessions().empty());
    CHECK(peers[1]->GetDiscoveredSessions()[0].sessionTitle == "Six Fleet Skirmish");
    uint16_t hostPort = peers[0]->GetListenPort();

    for (int i = 1; i < 4; ++i)
    {
        REQUIRE(peers[i]->JoinPeer("127.0.0.1", hostPort));
        pumpAll(0.01f, 5);
    }

    REQUIRE(peers[0]->AddBotOpponent());
    REQUIRE(peers[0]->AddBotOpponent());
    pumpAll(0.01f, 8);

    for (int i = 0; i < 4; ++i)
    {
        CHECK(peers[i]->GetConnectedPeers().size() == 3);
        CHECK(peers[i]->GetGame().GetOccupiedPlayerCount() == 6);
    }

    peers[2]->SendChat("Ready on flank!");
    pumpAll(0.01f, 5);
    for (int i = 0; i < 4; ++i)
    {
        REQUIRE(!peers[i]->GetGame().GetChatLog().empty());
        CHECK(peers[i]->GetGame().GetChatLog().back().text == "Ready on flank!");
    }

    REQUIRE(peers[0]->RequestStartMatch());
    pumpAll(0.01f, 6);

    for (int i = 0; i < 4; ++i)
    {
        CHECK(peers[i]->GetGame().GetPhase() == EMatchPhase::Placement);
        uint8_t mySlot = peers[i]->GetLocalSlot();
        REQUIRE(peers[i]->GetGame().AutoPlaceForPlayer(mySlot, 12000u + i));
        REQUIRE(peers[i]->SubmitLocalFleetPlacement());
        pumpAll(0.01f, 4);
    }

    for (int attempt = 0; attempt < 40; ++attempt)
    {
        bool allBattle = true;
        for (int i = 0; i < 4; ++i)
        {
            if (peers[i]->GetGame().GetPhase() != EMatchPhase::Battle)
            {
                allBattle = false;
            }
        }
        if (allBattle) break;
        pumpAll(0.01f, 3);
    }

    for (int i = 0; i < 4; ++i)
    {
        REQUIRE(peers[i]->GetGame().GetPhase() == EMatchPhase::Battle);
    }

    int stepGuard = 0;
    while (peers[0]->GetGame().GetPhase() == EMatchPhase::Battle && stepGuard < 3000)
    {
        size_t beforeShots = peers[0]->GetGame().GetShotHistory().size();
        uint8_t turnSlot = peers[0]->GetGame().GetActiveTurnSlot();

        if (peers[0]->GetGame().GetPlayer(turnSlot).isBot)
        {
            peers[0]->PollNetwork(0.50f);
        }
        else
        {
            P2PPeerNode* turnPeer = nullptr;
            for (auto& p : peers)
            {
                if (p->GetLocalSlot() == turnSlot)
                {
                    turnPeer = p.get();
                    break;
                }
            }
            REQUIRE(turnPeer != nullptr);

            uint8_t targetSlot = 0xFF;
            GridCoord coord{};
            REQUIRE(turnPeer->GetGame().ComputeBotMove(turnSlot, targetSlot, coord, 50000u + stepGuard));
            REQUIRE(turnPeer->SendFireShot(targetSlot, coord));
        }

        for (int syncIter = 0; syncIter < 100; ++syncIter)
        {
            for (auto& p : peers)
            {
                p->PollNetwork(0.002f);
            }
            bool synced = true;
            for (auto& p : peers)
            {
                if (p->GetGame().GetShotHistory().size() < beforeShots + 1)
                {
                    synced = false;
                    break;
                }
            }
            if (synced) break;
            SleepMs(1);
        }

        ++stepGuard;
    }

    REQUIRE(peers[0]->GetGame().GetPhase() == EMatchPhase::GameOver);
    int expectedWinner = peers[0]->GetGame().GetWinnerSlot();
    CHECK(expectedWinner >= 0 && expectedWinner < 6);

    for (int i = 0; i < 4; ++i)
    {
        CHECK(peers[i]->GetGame().GetPhase() == EMatchPhase::GameOver);
        CHECK(peers[i]->GetGame().GetWinnerSlot() == expectedWinner);
        CHECK(sunkCallbacks[i] >= 25);
        CHECK(soundCallbacks[i] > 0);
        peers[i]->StopNode();
    }
}

void TestLiveP2P8PeerFullMesh()
{
    std::cout << "[TEST] Live P2P UDP 8-peer SharedOceanArena full-mesh match...\n";

    constexpr int kPeerCount = 8;
    std::vector<std::unique_ptr<P2PPeerNode>> peers(kPeerCount);
    std::vector<int> sunkEvents(kPeerCount, 0);

    for (int i = 0; i < kPeerCount; ++i)
    {
        peers[i] = std::make_unique<P2PPeerNode>();
        char name[32];
        std::snprintf(name, sizeof(name), "MeshCmdr%d", i);
        REQUIRE(peers[i]->StartNode(DEFAULT_P2P_PORT, name));
        peers[i]->SetShotEventCallback([&, i](const ShotRecord& rec) {
            if ((rec.outcome == EShotOutcome::Sunk || rec.outcome == EShotOutcome::PlayerEliminated) &&
                rec.revealedShip.placed)
            {
                ++sunkEvents[i];
            }
        });
    }

    auto pumpMesh = [&](float dt, int loops = 4) {
        for (int k = 0; k < loops; ++k)
        {
            for (auto& p : peers)
            {
                p->PollNetwork(dt);
            }
            SleepMs(2);
        }
    };

    peers[0]->HostNewLobby(EGameRuleMode::SharedOceanArena, "Eight Admiral Arena");
    uint16_t hostPort = peers[0]->GetListenPort();

    for (int i = 1; i < kPeerCount; ++i)
    {
        REQUIRE(peers[i]->JoinPeer("127.0.0.1", hostPort));
        pumpMesh(0.01f, 5);
    }

    pumpMesh(0.01f, 10);

    for (int i = 0; i < kPeerCount; ++i)
    {
        CHECK(peers[i]->GetConnectedPeers().size() == kPeerCount - 1);
        CHECK(peers[i]->GetGame().GetOccupiedPlayerCount() == kPeerCount);
        CHECK(peers[i]->GetGame().GetRuleMode() == EGameRuleMode::SharedOceanArena);
    }

    peers[7]->SendChat("All 8 admirals connected!");
    pumpMesh(0.01f, 6);
    for (int i = 0; i < kPeerCount; ++i)
    {
        REQUIRE(!peers[i]->GetGame().GetChatLog().empty());
        CHECK(peers[i]->GetGame().GetChatLog().back().text == "All 8 admirals connected!");
    }

    REQUIRE(peers[0]->RequestStartMatch());
    pumpMesh(0.01f, 8);

    for (int i = 0; i < kPeerCount; ++i)
    {
        REQUIRE(peers[i]->GetGame().GetPhase() == EMatchPhase::Placement);
        uint8_t slot = peers[i]->GetLocalSlot();
        REQUIRE(peers[i]->GetGame().AutoPlaceForPlayer(slot, 33000u + i));
        REQUIRE(peers[i]->SubmitLocalFleetPlacement());
        pumpMesh(0.01f, 4);
    }

    for (int attempt = 0; attempt < 50; ++attempt)
    {
        bool allReady = true;
        for (int i = 0; i < kPeerCount; ++i)
        {
            if (peers[i]->GetGame().GetPhase() != EMatchPhase::Battle)
            {
                allReady = false;
            }
        }
        if (allReady) break;
        pumpMesh(0.01f, 3);
    }

    for (int i = 0; i < kPeerCount; ++i)
    {
        REQUIRE(peers[i]->GetGame().GetPhase() == EMatchPhase::Battle);
    }

    int stepGuard = 0;
    while (peers[0]->GetGame().GetPhase() == EMatchPhase::Battle && stepGuard < 4000)
    {
        size_t prevShots = peers[0]->GetGame().GetShotHistory().size();
        uint8_t turnSlot = peers[0]->GetGame().GetActiveTurnSlot();

        P2PPeerNode* shooter = nullptr;
        for (auto& p : peers)
        {
            if (p->GetLocalSlot() == turnSlot)
            {
                shooter = p.get();
                break;
            }
        }
        REQUIRE(shooter != nullptr);

        uint8_t targetSlot = 0xFF;
        GridCoord coord{};
        REQUIRE(shooter->GetGame().ComputeBotMove(turnSlot, targetSlot, coord, 99000u + stepGuard));
        REQUIRE(shooter->SendFireShot(targetSlot, coord));

        for (int syncIter = 0; syncIter < 120; ++syncIter)
        {
            for (auto& p : peers)
            {
                p->PollNetwork(0.002f);
            }
            bool synced = true;
            for (auto& p : peers)
            {
                if (p->GetGame().GetShotHistory().size() < prevShots + 1)
                {
                    synced = false;
                    break;
                }
            }
            if (synced) break;
            SleepMs(1);
        }

        ++stepGuard;
    }

    REQUIRE(peers[0]->GetGame().GetPhase() == EMatchPhase::GameOver);
    int winner = peers[0]->GetGame().GetWinnerSlot();
    CHECK(winner >= 0 && winner < kPeerCount);

    for (int i = 0; i < kPeerCount; ++i)
    {
        CHECK(peers[i]->GetGame().GetPhase() == EMatchPhase::GameOver);
        CHECK(peers[i]->GetGame().GetWinnerSlot() == winner);
        CHECK(sunkEvents[i] >= 35);
        peers[i]->StopNode();
    }
}

} // namespace

int main()
{
    std::cout << "=== Running Naval Command Multiplayer P2P Test Suite ===\n";

    TestIndividualClassicMatches();
    TestIndividualSalvoMatch();
    TestSharedOceanArena8Players();
    TestConfigAndProtocolHelpers();
    TestLiveP2P6PlayerWithBots();
    TestLiveP2P8PeerFullMesh();

    if (gFailures == 0)
    {
        std::cout << "=== ALL TESTS PASSED ===\n";
        return 0;
    }

    std::cerr << "=== TESTS FAILED (" << gFailures << " failures) ===\n";
    return 1;
}
