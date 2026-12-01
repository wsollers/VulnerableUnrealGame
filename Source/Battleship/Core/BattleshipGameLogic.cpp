#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

#include "BattleshipGameLogic.h"

#include <algorithm>
#include <cstdio>
#include <random>

namespace Battleship
{

namespace
{

int ComputeArenaSlotSpan(const std::array<PlayerSlotInfo, MAX_PLAYERS>& players, int occupiedCount)
{
    int highestSlotPlusOne = MIN_PLAYERS;
    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        if (players[i].occupied)
        {
            highestSlotPlusOne = i + 1;
        }
    }
    return std::max(occupiedCount, highestSlotPlusOne);
}

bool SelectBestTargetOnBoard(
    const BattleshipBoard& board,
    uint8_t viewerSlot,
    std::mt19937& rng,
    GridCoord& outCoord,
    bool& outHasWoundedTarget)
{
    outHasWoundedTarget = false;
    int w = board.GetWidth();
    int h = board.GetHeight();

    auto isOwnShipCell = [&](GridCoord c) {
        return board.GetVisibleCellState(c, viewerSlot, false) == ECellState::Ship;
    };

    auto isValidUntargeted = [&](GridCoord c) {
        return board.InBounds(c) && !board.HasBeenTargeted(c) && !isOwnShipCell(c);
    };

    std::vector<GridCoord> enemyHits;
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            GridCoord c{x, y};
            if (board.GetVisibleCellState(c, viewerSlot, false) == ECellState::Hit)
            {
                bool onOwnVessel = false;
                for (const auto& s : board.GetShips())
                {
                    if (s.placed && s.ownerSlot == viewerSlot && s.FindSegmentIndex(c) >= 0)
                    {
                        onOwnVessel = true;
                        break;
                    }
                }
                if (!onOwnVessel)
                {
                    enemyHits.push_back(c);
                }
            }
        }
    }

    std::vector<GridCoord> lineTargets;
    std::vector<GridCoord> neighborTargets;
    static constexpr int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    for (const GridCoord& hit : enemyHits)
    {
        for (const auto& d : kDirs)
        {
            GridCoord prev{hit.x - d[0], hit.y - d[1]};
            GridCoord next{hit.x + d[0], hit.y + d[1]};
            if (isValidUntargeted(next))
            {
                neighborTargets.push_back(next);
                if (std::find(enemyHits.begin(), enemyHits.end(), prev) != enemyHits.end())
                {
                    lineTargets.push_back(next);
                }
            }
        }
    }

    if (!lineTargets.empty())
    {
        outHasWoundedTarget = true;
        outCoord = lineTargets[rng() % lineTargets.size()];
        return true;
    }

    if (!neighborTargets.empty())
    {
        outHasWoundedTarget = true;
        outCoord = neighborTargets[rng() % neighborTargets.size()];
        return true;
    }

    std::vector<GridCoord> parityCells;
    std::vector<GridCoord> fallbackCells;
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            GridCoord c{x, y};
            if (isValidUntargeted(c))
            {
                fallbackCells.push_back(c);
                if (((x + y) & 1) == 0)
                {
                    parityCells.push_back(c);
                }
            }
        }
    }

    if (!parityCells.empty())
    {
        outCoord = parityCells[rng() % parityCells.size()];
        return true;
    }

    if (!fallbackCells.empty())
    {
        outCoord = fallbackCells[rng() % fallbackCells.size()];
        return true;
    }

    return false;
}

} // namespace

BattleshipGameLogic::BattleshipGameLogic()
{
    ResetMatch(EGameRuleMode::IndividualClassic);
}

void BattleshipGameLogic::ResetMatch(EGameRuleMode mode)
{
    ruleMode_ = mode;
    phase_ = EMatchPhase::Lobby;

    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        players_[i] = PlayerSlotInfo{};
        players_[i].slotIndex = static_cast<uint8_t>(i);
        players_[i].shipsRemaining = FLEET_SHIP_COUNT;
        individualBoards_[i].Reset(STANDARD_GRID_SIZE, STANDARD_GRID_SIZE);
    }

    int defaultArena = ComputeSharedArenaSize(MIN_PLAYERS);
    sharedBoard_.Reset(defaultArena, defaultArena);

    activeTurnSlot_ = 0;
    shotsRemainingInTurn_ = 1;
    winnerSlot_ = -1;
    shotHistory_.clear();
    chatLog_.clear();
}

void BattleshipGameLogic::SetRuleMode(EGameRuleMode mode)
{
    ruleMode_ = mode;
}

int BattleshipGameLogic::AssignNextFreeSlot(uint32_t peerId, const char* name, bool isBot)
{
    if (!isBot && peerId != 0)
    {
        int existing = FindSlotByPeerId(peerId);
        if (existing >= 0)
        {
            AddOrUpdatePlayer(static_cast<uint8_t>(existing), peerId, name, false);
            return existing;
        }
    }

    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        if (!players_[i].occupied)
        {
            AddOrUpdatePlayer(static_cast<uint8_t>(i), peerId, name, isBot);
            return i;
        }
    }

    return -1;
}

bool BattleshipGameLogic::AddOrUpdatePlayer(uint8_t slot, uint32_t peerId, const char* name, bool isBot)
{
    if (slot >= MAX_PLAYERS)
    {
        return false;
    }

    PlayerSlotInfo& p = players_[slot];
    bool wasOccupied = p.occupied;

    p.slotIndex = slot;
    p.peerId = peerId;
    p.occupied = true;
    p.isBot = isBot;
    p.connected = true;

    if (!wasOccupied)
    {
        p.ready = isBot;
        p.placementDone = false;
        p.eliminated = false;
        p.shipsRemaining = FLEET_SHIP_COUNT;
        p.hitsScored = 0;
        p.shotsFired = 0;
    }

    std::snprintf(p.playerName, sizeof(p.playerName), "%s", (name && name[0] != '\0') ? name : "Player");
    return true;
}

void BattleshipGameLogic::RemovePlayer(uint8_t slot)
{
    if (slot >= MAX_PLAYERS)
    {
        return;
    }

    if (phase_ == EMatchPhase::Lobby || phase_ == EMatchPhase::Placement)
    {
        individualBoards_[slot].Reset(STANDARD_GRID_SIZE, STANDARD_GRID_SIZE);
        if (ruleMode_ == EGameRuleMode::SharedOceanArena)
        {
            sharedBoard_.RemovePlayerFleet(slot);
        }
        players_[slot] = PlayerSlotInfo{};
        players_[slot].slotIndex = slot;
        players_[slot].shipsRemaining = FLEET_SHIP_COUNT;
    }
    else if (phase_ == EMatchPhase::Battle)
    {
        players_[slot].connected = false;
        players_[slot].eliminated = true;
        players_[slot].shipsRemaining = 0;
        CheckEliminationAndVictory();
        if (phase_ == EMatchPhase::Battle && activeTurnSlot_ == slot)
        {
            AdvanceToNextSurvivingPlayer();
        }
    }
    else
    {
        players_[slot].connected = false;
    }
}

int BattleshipGameLogic::FindSlotByPeerId(uint32_t peerId) const
{
    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        if (players_[i].occupied && players_[i].peerId == peerId)
        {
            return i;
        }
    }
    return -1;
}

void BattleshipGameLogic::SetPlayerReady(uint8_t slot, bool ready)
{
    if (slot < MAX_PLAYERS && players_[slot].occupied)
    {
        players_[slot].ready = ready;
    }
}

int BattleshipGameLogic::GetOccupiedPlayerCount() const
{
    int count = 0;
    for (const auto& p : players_)
    {
        if (p.occupied)
        {
            ++count;
        }
    }
    return count;
}

int BattleshipGameLogic::GetSurvivingPlayerCount() const
{
    int count = 0;
    for (const auto& p : players_)
    {
        if (p.occupied && !p.eliminated)
        {
            ++count;
        }
    }
    return count;
}

bool BattleshipGameLogic::CanStartMatch() const
{
    return GetOccupiedPlayerCount() >= MIN_PLAYERS;
}

bool BattleshipGameLogic::StartPlacementPhase()
{
    if (!CanStartMatch())
    {
        return false;
    }

    phase_ = EMatchPhase::Placement;
    winnerSlot_ = -1;
    shotHistory_.clear();

    int spanCount = ComputeArenaSlotSpan(players_, GetOccupiedPlayerCount());
    int arenaSize = ComputeSharedArenaSize(spanCount);
    sharedBoard_.Reset(arenaSize, arenaSize);

    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        individualBoards_[i].Reset(STANDARD_GRID_SIZE, STANDARD_GRID_SIZE);
        if (players_[i].occupied)
        {
            players_[i].shipsRemaining = FLEET_SHIP_COUNT;
            players_[i].eliminated = false;
            players_[i].placementDone = false;
            players_[i].hitsScored = 0;
            players_[i].shotsFired = 0;
        }
    }

    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        if (players_[i].occupied && players_[i].isBot)
        {
            uint32_t botSeed = 0x51F7A21Du ^ (static_cast<uint32_t>(i + 1) * 2654435761u);
            AutoPlaceForPlayer(static_cast<uint8_t>(i), botSeed);
            MarkPlacementComplete(static_cast<uint8_t>(i));
        }
    }

    return true;
}

SectorBounds BattleshipGameLogic::GetPlacementBoundsForSlot(uint8_t slot) const
{
    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        int spanCount = ComputeArenaSlotSpan(players_, GetOccupiedPlayerCount());
        int arenaSize = (phase_ == EMatchPhase::Lobby)
            ? ComputeSharedArenaSize(spanCount)
            : sharedBoard_.GetWidth();
        return BattleshipBoard::ComputePlayerSector(arenaSize, slot, spanCount);
    }

    return SectorBounds{0, 0, STANDARD_GRID_SIZE - 1, STANDARD_GRID_SIZE - 1};
}

bool BattleshipGameLogic::PlacePlayerShip(uint8_t slot, EShipType type, GridCoord origin, EOrientation orient)
{
    if (slot >= MAX_PLAYERS || !players_[slot].occupied)
    {
        return false;
    }

    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        SectorBounds sector = GetPlacementBoundsForSlot(slot);
        return sharedBoard_.PlaceShip(slot, type, origin, orient, &sector);
    }

    return individualBoards_[slot].PlaceShip(slot, type, origin, orient, nullptr);
}

void BattleshipGameLogic::ClearPlayerShips(uint8_t slot)
{
    if (slot >= MAX_PLAYERS)
    {
        return;
    }

    players_[slot].placementDone = false;
    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        sharedBoard_.RemovePlayerFleet(slot);
    }
    else
    {
        individualBoards_[slot].RemovePlayerFleet(slot);
    }
}

bool BattleshipGameLogic::AutoPlaceForPlayer(uint8_t slot, uint32_t seed)
{
    if (slot >= MAX_PLAYERS || !players_[slot].occupied)
    {
        return false;
    }

    players_[slot].placementDone = false;
    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        SectorBounds sector = GetPlacementBoundsForSlot(slot);
        return sharedBoard_.AutoPlaceFleet(slot, seed, &sector);
    }

    return individualBoards_[slot].AutoPlaceFleet(slot, seed, nullptr);
}

bool BattleshipGameLogic::MarkPlacementComplete(uint8_t slot)
{
    if (slot >= MAX_PLAYERS || !players_[slot].occupied)
    {
        return false;
    }

    bool complete = (ruleMode_ == EGameRuleMode::SharedOceanArena)
        ? sharedBoard_.HasCompleteFleet(slot)
        : individualBoards_[slot].HasCompleteFleet(slot);

    if (!complete)
    {
        return false;
    }

    players_[slot].placementDone = true;
    return true;
}

bool BattleshipGameLogic::AreAllPlacementsComplete() const
{
    if (GetOccupiedPlayerCount() < MIN_PLAYERS)
    {
        return false;
    }

    for (const auto& p : players_)
    {
        if (p.occupied && !p.placementDone)
        {
            return false;
        }
    }
    return true;
}

bool BattleshipGameLogic::TryBeginBattlePhase()
{
    if (phase_ == EMatchPhase::Battle)
    {
        return true;
    }

    if (!AreAllPlacementsComplete())
    {
        return false;
    }

    phase_ = EMatchPhase::Battle;
    winnerSlot_ = -1;

    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        if (players_[i].occupied && !players_[i].eliminated)
        {
            activeTurnSlot_ = static_cast<uint8_t>(i);
            break;
        }
    }

    shotsRemainingInTurn_ = ComputeSalvoCountForSlot(activeTurnSlot_);
    return true;
}

bool BattleshipGameLogic::CanPlayerFire(uint8_t shooterSlot, uint8_t targetSlot, GridCoord coord) const
{
    if (phase_ != EMatchPhase::Battle)
    {
        return false;
    }
    if (shooterSlot >= MAX_PLAYERS || shooterSlot != activeTurnSlot_)
    {
        return false;
    }
    if (!players_[shooterSlot].occupied || players_[shooterSlot].eliminated)
    {
        return false;
    }
    if (shotsRemainingInTurn_ <= 0)
    {
        return false;
    }

    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        if (!sharedBoard_.InBounds(coord) || sharedBoard_.HasBeenTargeted(coord))
        {
            return false;
        }
        for (const auto& ship : sharedBoard_.GetShips())
        {
            if (ship.placed && ship.ownerSlot == shooterSlot && ship.FindSegmentIndex(coord) >= 0)
            {
                return false;
            }
        }
        return true;
    }

    if (targetSlot >= MAX_PLAYERS || targetSlot == shooterSlot)
    {
        return false;
    }
    if (!players_[targetSlot].occupied || players_[targetSlot].eliminated)
    {
        return false;
    }
    if (!individualBoards_[targetSlot].InBounds(coord) || individualBoards_[targetSlot].HasBeenTargeted(coord))
    {
        return false;
    }
    return true;
}

ShotRecord BattleshipGameLogic::ExecuteShot(uint8_t shooterSlot, uint8_t targetSlot, GridCoord coord)
{
    ShotRecord invalidRec{};
    invalidRec.shooterSlot = shooterSlot;
    invalidRec.targetSlot = targetSlot;
    invalidRec.coord = coord;
    invalidRec.outcome = EShotOutcome::Invalid;
    invalidRec.impactedOwnerSlot = 0xFF;
    invalidRec.sunkShipType = EShipType::Count;

    if (phase_ != EMatchPhase::Battle ||
        shooterSlot >= MAX_PLAYERS ||
        shooterSlot != activeTurnSlot_ ||
        !players_[shooterSlot].occupied ||
        players_[shooterSlot].eliminated ||
        shotsRemainingInTurn_ <= 0)
    {
        return invalidRec;
    }

    ShotRecord rec{};
    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        rec = sharedBoard_.ResolveShot(shooterSlot, 0xFF, coord);
    }
    else
    {
        if (targetSlot >= MAX_PLAYERS ||
            targetSlot == shooterSlot ||
            !players_[targetSlot].occupied ||
            players_[targetSlot].eliminated)
        {
            return invalidRec;
        }
        rec = individualBoards_[targetSlot].ResolveShot(shooterSlot, targetSlot, coord);
    }

    if (rec.outcome == EShotOutcome::Invalid || rec.outcome == EShotOutcome::AlreadyShot)
    {
        return rec;
    }

    players_[shooterSlot].shotsFired++;
    if (rec.outcome == EShotOutcome::Hit ||
        rec.outcome == EShotOutcome::Sunk ||
        rec.outcome == EShotOutcome::PlayerEliminated)
    {
        players_[shooterSlot].hitsScored++;
        if (rec.impactedOwnerSlot < MAX_PLAYERS)
        {
            int surviving = (ruleMode_ == EGameRuleMode::SharedOceanArena)
                ? sharedBoard_.GetSurvivingShipCount(rec.impactedOwnerSlot)
                : individualBoards_[rec.impactedOwnerSlot].GetSurvivingShipCount(rec.impactedOwnerSlot);
            players_[rec.impactedOwnerSlot].shipsRemaining = static_cast<uint8_t>(surviving);
            if (surviving <= 0)
            {
                players_[rec.impactedOwnerSlot].eliminated = true;
                rec.outcome = EShotOutcome::PlayerEliminated;
            }
        }
    }

    shotHistory_.push_back(rec);
    CheckEliminationAndVictory();

    if (phase_ == EMatchPhase::Battle)
    {
        shotsRemainingInTurn_--;

        bool anyTargetableLeft = false;
        if (shotsRemainingInTurn_ > 0)
        {
            if (ruleMode_ == EGameRuleMode::SharedOceanArena)
            {
                for (int y = 0; y < sharedBoard_.GetHeight() && !anyTargetableLeft; ++y)
                {
                    for (int x = 0; x < sharedBoard_.GetWidth(); ++x)
                    {
                        if (CanPlayerFire(activeTurnSlot_, 0xFF, GridCoord{x, y}))
                        {
                            anyTargetableLeft = true;
                            break;
                        }
                    }
                }
            }
            else
            {
                for (int s = 0; s < MAX_PLAYERS && !anyTargetableLeft; ++s)
                {
                    if (s == activeTurnSlot_ || !players_[s].occupied || players_[s].eliminated)
                    {
                        continue;
                    }
                    for (int y = 0; y < individualBoards_[s].GetHeight() && !anyTargetableLeft; ++y)
                    {
                        for (int x = 0; x < individualBoards_[s].GetWidth(); ++x)
                        {
                            if (!individualBoards_[s].HasBeenTargeted(GridCoord{x, y}))
                            {
                                anyTargetableLeft = true;
                                break;
                            }
                        }
                    }
                }
            }
        }

        if (shotsRemainingInTurn_ <= 0 || !anyTargetableLeft)
        {
            AdvanceToNextSurvivingPlayer();
        }
    }

    return rec;
}

void BattleshipGameLogic::ApplyAuthoritativeShot(
    const ShotRecord& record,
    uint8_t nextTurnSlot,
    int nextShotsRemaining,
    int winnerSlot)
{
    if (record.outcome == EShotOutcome::Invalid || record.outcome == EShotOutcome::AlreadyShot)
    {
        return;
    }

    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        sharedBoard_.ApplyRemoteShotRecord(record);
    }
    else if (record.targetSlot < MAX_PLAYERS)
    {
        individualBoards_[record.targetSlot].ApplyRemoteShotRecord(record);
    }

    if (record.shooterSlot < MAX_PLAYERS)
    {
        players_[record.shooterSlot].shotsFired++;
        if (record.outcome == EShotOutcome::Hit ||
            record.outcome == EShotOutcome::Sunk ||
            record.outcome == EShotOutcome::PlayerEliminated)
        {
            players_[record.shooterSlot].hitsScored++;
        }
    }

    if (record.impactedOwnerSlot < MAX_PLAYERS)
    {
        PlayerSlotInfo& victim = players_[record.impactedOwnerSlot];
        if (record.outcome == EShotOutcome::PlayerEliminated)
        {
            victim.shipsRemaining = 0;
            victim.eliminated = true;
        }
        else if (record.outcome == EShotOutcome::Sunk)
        {
            const BattleshipBoard& board = (ruleMode_ == EGameRuleMode::SharedOceanArena)
                ? sharedBoard_
                : individualBoards_[record.impactedOwnerSlot];
            if (board.HasCompleteFleet(record.impactedOwnerSlot))
            {
                victim.shipsRemaining = static_cast<uint8_t>(board.GetSurvivingShipCount(record.impactedOwnerSlot));
            }
            else if (victim.shipsRemaining > 0)
            {
                victim.shipsRemaining--;
            }

            if (victim.shipsRemaining == 0)
            {
                victim.eliminated = true;
            }
        }
    }

    shotHistory_.push_back(record);
    activeTurnSlot_ = nextTurnSlot;
    shotsRemainingInTurn_ = nextShotsRemaining;
    winnerSlot_ = winnerSlot;

    if (winnerSlot_ >= 0)
    {
        phase_ = EMatchPhase::GameOver;
        shotsRemainingInTurn_ = 0;
    }
    else
    {
        CheckEliminationAndVictory();
    }
}

bool BattleshipGameLogic::ComputeBotMove(
    uint8_t botSlot,
    uint8_t& outTargetSlot,
    GridCoord& outCoord,
    uint32_t rngSeed) const
{
    if (botSlot >= MAX_PLAYERS || phase_ != EMatchPhase::Battle)
    {
        return false;
    }

    std::mt19937 rng(
        rngSeed ^
        (static_cast<uint32_t>(botSlot + 1) * 2654435761u) ^
        (static_cast<uint32_t>(shotHistory_.size()) * 2246822519u));

    if (ruleMode_ == EGameRuleMode::SharedOceanArena)
    {
        outTargetSlot = 0xFF;
        bool wounded = false;
        return SelectBestTargetOnBoard(sharedBoard_, botSlot, rng, outCoord, wounded);
    }

    std::vector<uint8_t> opponents;
    for (int s = 0; s < MAX_PLAYERS; ++s)
    {
        if (s != botSlot && players_[s].occupied && !players_[s].eliminated)
        {
            opponents.push_back(static_cast<uint8_t>(s));
        }
    }

    if (opponents.empty())
    {
        return false;
    }

    std::shuffle(opponents.begin(), opponents.end(), rng);

    bool foundFallback = false;
    uint8_t fallbackSlot = 0xFF;
    GridCoord fallbackCoord{0, 0};

    for (uint8_t target : opponents)
    {
        GridCoord candidate{0, 0};
        bool hasWounded = false;
        if (SelectBestTargetOnBoard(individualBoards_[target], botSlot, rng, candidate, hasWounded))
        {
            if (hasWounded)
            {
                outTargetSlot = target;
                outCoord = candidate;
                return true;
            }
            if (!foundFallback)
            {
                foundFallback = true;
                fallbackSlot = target;
                fallbackCoord = candidate;
            }
        }
    }

    if (foundFallback)
    {
        outTargetSlot = fallbackSlot;
        outCoord = fallbackCoord;
        return true;
    }

    return false;
}

void BattleshipGameLogic::AddChatMessage(uint8_t senderSlot, const char* senderName, const char* text)
{
    ChatEntry entry{};
    entry.senderSlot = senderSlot;
    entry.senderName = senderName ? senderName : "";
    entry.text = text ? text : "";
    chatLog_.push_back(std::move(entry));
}

void BattleshipGameLogic::AdvanceToNextSurvivingPlayer()
{
    if (phase_ != EMatchPhase::Battle)
    {
        return;
    }

    if (GetSurvivingPlayerCount() <= 1)
    {
        CheckEliminationAndVictory();
        return;
    }

    for (int step = 1; step <= MAX_PLAYERS; ++step)
    {
        uint8_t nextSlot = static_cast<uint8_t>((activeTurnSlot_ + step) % MAX_PLAYERS);
        if (players_[nextSlot].occupied && !players_[nextSlot].eliminated)
        {
            activeTurnSlot_ = nextSlot;
            shotsRemainingInTurn_ = ComputeSalvoCountForSlot(activeTurnSlot_);
            return;
        }
    }
}

int BattleshipGameLogic::ComputeSalvoCountForSlot(uint8_t slot) const
{
    if (slot >= MAX_PLAYERS || ruleMode_ != EGameRuleMode::IndividualSalvo)
    {
        return 1;
    }

    int shipCount = individualBoards_[slot].GetPlayerShips(slot).empty()
        ? static_cast<int>(players_[slot].shipsRemaining)
        : individualBoards_[slot].GetSurvivingShipCount(slot);

    int salvo = std::max(1, shipCount);

    int untargetedOpponentCells = 0;
    for (int s = 0; s < MAX_PLAYERS; ++s)
    {
        if (s == slot || !players_[s].occupied || players_[s].eliminated)
        {
            continue;
        }
        const BattleshipBoard& b = individualBoards_[s];
        for (int y = 0; y < b.GetHeight(); ++y)
        {
            for (int x = 0; x < b.GetWidth(); ++x)
            {
                if (!b.HasBeenTargeted(GridCoord{x, y}))
                {
                    ++untargetedOpponentCells;
                }
            }
        }
    }

    if (untargetedOpponentCells > 0)
    {
        return std::min(salvo, untargetedOpponentCells);
    }
    return 1;
}

void BattleshipGameLogic::CheckEliminationAndVictory()
{
    int survivors = 0;
    int lastSurvivorSlot = -1;

    for (int i = 0; i < MAX_PLAYERS; ++i)
    {
        if (!players_[i].occupied)
        {
            continue;
        }
        if (players_[i].shipsRemaining == 0)
        {
            players_[i].eliminated = true;
        }
        if (!players_[i].eliminated)
        {
            ++survivors;
            lastSurvivorSlot = i;
        }
    }

    if (survivors <= 1)
    {
        phase_ = EMatchPhase::GameOver;
        shotsRemainingInTurn_ = 0;
        winnerSlot_ = (survivors == 1) ? lastSurvivorSlot : -1;
    }
}

} // namespace Battleship
