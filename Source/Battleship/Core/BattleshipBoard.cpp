#include "BattleshipBoard.h"

#include <algorithm>
#include <random>

namespace Battleship
{

BattleshipBoard::BattleshipBoard(int width, int height)
{
    Reset(width, height);
}

void BattleshipBoard::Reset(int width, int height)
{
    width_ = (width > 0) ? width : STANDARD_GRID_SIZE;
    height_ = (height > 0) ? height : STANDARD_GRID_SIZE;
    cells_.assign(static_cast<size_t>(width_ * height_), ECellState::Empty);
    ships_.clear();
}

bool BattleshipBoard::InBounds(GridCoord c) const
{
    return c.x >= 0 && c.x < width_ && c.y >= 0 && c.y < height_;
}

bool BattleshipBoard::CanPlaceShip(
    uint8_t ownerSlot,
    EShipType type,
    GridCoord origin,
    EOrientation orient,
    const SectorBounds* optionalSector) const
{
    if (static_cast<uint8_t>(type) >= static_cast<uint8_t>(EShipType::Count))
    {
        return false;
    }

    for (const auto& existing : ships_)
    {
        if (existing.placed && existing.ownerSlot == ownerSlot && existing.type == type)
        {
            return false;
        }
    }

    ShipInstance candidate{};
    candidate.type = type;
    candidate.ownerSlot = ownerSlot;
    candidate.origin = origin;
    candidate.orientation = orient;
    candidate.length = static_cast<uint8_t>(GetShipLength(type));
    candidate.placed = true;

    for (int i = 0; i < static_cast<int>(candidate.length); ++i)
    {
        GridCoord seg = candidate.GetSegmentCoord(i);
        if (!InBounds(seg))
        {
            return false;
        }
        if (optionalSector != nullptr && !optionalSector->Contains(seg))
        {
            return false;
        }
        if (cells_[CellIndex(seg)] != ECellState::Empty)
        {
            return false;
        }
        for (const auto& existing : ships_)
        {
            if (existing.placed && existing.FindSegmentIndex(seg) >= 0)
            {
                return false;
            }
        }
    }

    return true;
}

bool BattleshipBoard::PlaceShip(
    uint8_t ownerSlot,
    EShipType type,
    GridCoord origin,
    EOrientation orient,
    const SectorBounds* optionalSector)
{
    if (!CanPlaceShip(ownerSlot, type, origin, orient, optionalSector))
    {
        return false;
    }

    ShipInstance ship{};
    ship.type = type;
    ship.ownerSlot = ownerSlot;
    ship.origin = origin;
    ship.orientation = orient;
    ship.length = static_cast<uint8_t>(GetShipLength(type));
    ship.hitMask = 0;
    ship.placed = true;

    for (int i = 0; i < static_cast<int>(ship.length); ++i)
    {
        GridCoord seg = ship.GetSegmentCoord(i);
        cells_[CellIndex(seg)] = ECellState::Ship;
    }

    ships_.push_back(ship);
    return true;
}

void BattleshipBoard::RemovePlayerFleet(uint8_t ownerSlot)
{
    for (const auto& ship : ships_)
    {
        if (ship.placed && ship.ownerSlot == ownerSlot)
        {
            for (int i = 0; i < static_cast<int>(ship.length); ++i)
            {
                GridCoord seg = ship.GetSegmentCoord(i);
                if (InBounds(seg))
                {
                    cells_[CellIndex(seg)] = ECellState::Empty;
                }
            }
        }
    }

    for (auto& cell : cells_)
    {
        if (cell == ECellState::Ship)
        {
            cell = ECellState::Empty;
        }
    }

    ships_.erase(
        std::remove_if(
            ships_.begin(),
            ships_.end(),
            [ownerSlot](const ShipInstance& s) { return s.ownerSlot == ownerSlot; }),
        ships_.end());

    for (const auto& ship : ships_)
    {
        if (!ship.placed)
        {
            continue;
        }
        bool sunk = ship.IsSunk();
        for (int i = 0; i < static_cast<int>(ship.length); ++i)
        {
            GridCoord seg = ship.GetSegmentCoord(i);
            if (!InBounds(seg))
            {
                continue;
            }
            if (sunk)
            {
                cells_[CellIndex(seg)] = ECellState::Sunk;
            }
            else if ((ship.hitMask & (1u << i)) != 0)
            {
                cells_[CellIndex(seg)] = ECellState::Hit;
            }
            else
            {
                cells_[CellIndex(seg)] = ECellState::Ship;
            }
        }
    }
}

bool BattleshipBoard::AutoPlaceFleet(uint8_t ownerSlot, uint32_t seed, const SectorBounds* optionalSector)
{
    SectorBounds area{0, 0, width_ - 1, height_ - 1};
    if (optionalSector != nullptr)
    {
        area.minX = std::max(0, optionalSector->minX);
        area.minY = std::max(0, optionalSector->minY);
        area.maxX = std::min(width_ - 1, optionalSector->maxX);
        area.maxY = std::min(height_ - 1, optionalSector->maxY);
    }

    if (area.minX > area.maxX || area.minY > area.maxY)
    {
        return false;
    }

    std::mt19937 rng(seed ^ (static_cast<uint32_t>(ownerSlot) * 2654435761u + 0x9E3779B9u));
    std::uniform_int_distribution<int> distX(area.minX, area.maxX);
    std::uniform_int_distribution<int> distY(area.minY, area.maxY);

    static constexpr std::array<EShipType, FLEET_SHIP_COUNT> kFleetTypes = {
        EShipType::Carrier,
        EShipType::Battleship,
        EShipType::Cruiser,
        EShipType::Submarine,
        EShipType::Destroyer
    };

    for (int cycle = 0; cycle < 16; ++cycle)
    {
        RemovePlayerFleet(ownerSlot);
        bool allPlaced = true;

        for (EShipType type : kFleetTypes)
        {
            bool placedOne = false;
            for (int attempt = 0; attempt < 500; ++attempt)
            {
                EOrientation orient = (rng() & 1u) ? EOrientation::Vertical : EOrientation::Horizontal;
                GridCoord origin{distX(rng), distY(rng)};
                if (PlaceShip(ownerSlot, type, origin, orient, optionalSector))
                {
                    placedOne = true;
                    break;
                }
            }
            if (!placedOne)
            {
                allPlaced = false;
                break;
            }
        }

        if (allPlaced)
        {
            return true;
        }
    }

    RemovePlayerFleet(ownerSlot);
    return false;
}

bool BattleshipBoard::HasCompleteFleet(uint8_t ownerSlot) const
{
    uint32_t mask = 0;
    int count = 0;
    for (const auto& ship : ships_)
    {
        if (ship.placed && ship.ownerSlot == ownerSlot)
        {
            mask |= (1u << static_cast<uint8_t>(ship.type));
            ++count;
        }
    }
    return count == FLEET_SHIP_COUNT && mask == ((1u << FLEET_SHIP_COUNT) - 1u);
}

int BattleshipBoard::GetSurvivingShipCount(uint8_t ownerSlot) const
{
    int count = 0;
    for (const auto& ship : ships_)
    {
        if (ship.placed && ship.ownerSlot == ownerSlot && !ship.IsSunk())
        {
            ++count;
        }
    }
    return count;
}

bool BattleshipBoard::HasBeenTargeted(GridCoord coord) const
{
    if (!InBounds(coord))
    {
        return false;
    }
    ECellState state = cells_[CellIndex(coord)];
    return state == ECellState::Miss || state == ECellState::Hit || state == ECellState::Sunk;
}

ShotRecord BattleshipBoard::ResolveShot(uint8_t shooterSlot, uint8_t targetSlot, GridCoord coord)
{
    ShotRecord rec{};
    rec.shooterSlot = shooterSlot;
    rec.targetSlot = targetSlot;
    rec.coord = coord;
    rec.outcome = EShotOutcome::Invalid;
    rec.impactedOwnerSlot = 0xFF;
    rec.sunkShipType = EShipType::Count;

    if (!InBounds(coord))
    {
        return rec;
    }

    int idx = CellIndex(coord);
    ECellState current = cells_[idx];
    if (current == ECellState::Miss || current == ECellState::Hit || current == ECellState::Sunk)
    {
        rec.outcome = EShotOutcome::AlreadyShot;
        return rec;
    }

    ShipInstance* hitShip = nullptr;
    int segIdx = -1;
    for (auto& ship : ships_)
    {
        if (!ship.placed)
        {
            continue;
        }
        int found = ship.FindSegmentIndex(coord);
        if (found >= 0)
        {
            hitShip = &ship;
            segIdx = found;
            break;
        }
    }

    if (hitShip == nullptr)
    {
        cells_[idx] = ECellState::Miss;
        rec.outcome = EShotOutcome::Miss;
        return rec;
    }

    if (hitShip->ownerSlot == shooterSlot)
    {
        rec.outcome = EShotOutcome::Invalid;
        return rec;
    }

    hitShip->hitMask = static_cast<uint8_t>(hitShip->hitMask | (1u << segIdx));
    rec.impactedOwnerSlot = hitShip->ownerSlot;

    if (hitShip->IsSunk())
    {
        for (int i = 0; i < static_cast<int>(hitShip->length); ++i)
        {
            GridCoord seg = hitShip->GetSegmentCoord(i);
            if (InBounds(seg))
            {
                cells_[CellIndex(seg)] = ECellState::Sunk;
            }
        }
        rec.sunkShipType = hitShip->type;
        rec.revealedShip = *hitShip;
        if (GetSurvivingShipCount(hitShip->ownerSlot) == 0)
        {
            rec.outcome = EShotOutcome::PlayerEliminated;
        }
        else
        {
            rec.outcome = EShotOutcome::Sunk;
        }
    }
    else
    {
        cells_[idx] = ECellState::Hit;
        rec.outcome = EShotOutcome::Hit;
    }

    return rec;
}

void BattleshipBoard::ApplyRemoteShotRecord(const ShotRecord& record)
{
    if (!InBounds(record.coord))
    {
        return;
    }

    if (record.outcome == EShotOutcome::Miss)
    {
        cells_[CellIndex(record.coord)] = ECellState::Miss;
        return;
    }

    if (record.outcome == EShotOutcome::Hit)
    {
        cells_[CellIndex(record.coord)] = ECellState::Hit;
        for (auto& ship : ships_)
        {
            int segIdx = ship.FindSegmentIndex(record.coord);
            if (segIdx >= 0)
            {
                ship.hitMask = static_cast<uint8_t>(ship.hitMask | (1u << segIdx));
                break;
            }
        }
        return;
    }

    if (record.outcome == EShotOutcome::Sunk || record.outcome == EShotOutcome::PlayerEliminated)
    {
        cells_[CellIndex(record.coord)] = ECellState::Sunk;
        if (record.revealedShip.placed)
        {
            ShipInstance revealed = record.revealedShip;
            revealed.hitMask = static_cast<uint8_t>((1u << revealed.length) - 1u);

            for (int i = 0; i < static_cast<int>(revealed.length); ++i)
            {
                GridCoord seg = revealed.GetSegmentCoord(i);
                if (InBounds(seg))
                {
                    cells_[CellIndex(seg)] = ECellState::Sunk;
                }
            }

            bool updated = false;
            for (auto& existing : ships_)
            {
                if (existing.ownerSlot == revealed.ownerSlot && existing.type == revealed.type)
                {
                    existing = revealed;
                    updated = true;
                    break;
                }
            }
            if (!updated)
            {
                ships_.push_back(revealed);
            }
        }
        else
        {
            for (auto& existing : ships_)
            {
                if (existing.FindSegmentIndex(record.coord) >= 0)
                {
                    existing.hitMask = static_cast<uint8_t>((1u << existing.length) - 1u);
                    for (int i = 0; i < static_cast<int>(existing.length); ++i)
                    {
                        GridCoord seg = existing.GetSegmentCoord(i);
                        if (InBounds(seg))
                        {
                            cells_[CellIndex(seg)] = ECellState::Sunk;
                        }
                    }
                    break;
                }
            }
        }
    }
}

ECellState BattleshipBoard::GetRawCellState(GridCoord coord) const
{
    if (!InBounds(coord))
    {
        return ECellState::Empty;
    }
    return cells_[CellIndex(coord)];
}

ECellState BattleshipBoard::GetVisibleCellState(GridCoord coord, uint8_t viewerSlot, bool revealAll) const
{
    if (!InBounds(coord))
    {
        return ECellState::Empty;
    }

    ECellState raw = cells_[CellIndex(coord)];
    if (revealAll || raw != ECellState::Ship)
    {
        return raw;
    }

    for (const auto& ship : ships_)
    {
        if (ship.placed && ship.ownerSlot == viewerSlot && ship.FindSegmentIndex(coord) >= 0)
        {
            return ECellState::Ship;
        }
    }

    return ECellState::Empty;
}

std::vector<ShipInstance> BattleshipBoard::GetPlayerShips(uint8_t ownerSlot) const
{
    std::vector<ShipInstance> out;
    for (const auto& ship : ships_)
    {
        if (ship.placed && ship.ownerSlot == ownerSlot)
        {
            out.push_back(ship);
        }
    }
    return out;
}

std::vector<ShipInstance> BattleshipBoard::GetVisibleShips(uint8_t viewerSlot, bool revealAll) const
{
    std::vector<ShipInstance> out;
    for (const auto& ship : ships_)
    {
        if (!ship.placed)
        {
            continue;
        }
        if (revealAll || ship.ownerSlot == viewerSlot || ship.IsSunk())
        {
            out.push_back(ship);
        }
    }
    return out;
}

SectorBounds BattleshipBoard::ComputePlayerSector(int arenaSize, uint8_t slotIndex, int totalPlayers)
{
    int effectivePlayers = std::max(totalPlayers, MIN_PLAYERS);
    int cols = 2;
    int rows = 2;

    if (effectivePlayers <= 4)
    {
        cols = 2;
        rows = 2;
    }
    else if (effectivePlayers <= 6 && arenaSize < 21)
    {
        cols = 3;
        rows = 2;
    }
    else
    {
        cols = 3;
        rows = 3;
    }

    int cellIdx = static_cast<int>(slotIndex) % (cols * rows);
    int col = cellIdx % cols;
    int row = cellIdx / cols;

    int sectorW = arenaSize / cols;
    int sectorH = arenaSize / rows;

    SectorBounds bounds{};
    bounds.minX = col * sectorW;
    bounds.maxX = (col == cols - 1) ? (arenaSize - 1) : ((col + 1) * sectorW - 1);
    bounds.minY = row * sectorH;
    bounds.maxY = (row == rows - 1) ? (arenaSize - 1) : ((row + 1) * sectorH - 1);
    return bounds;
}

} // namespace Battleship
