#pragma once

#include "BattleshipTypes.h"

namespace Battleship
{

class BattleshipBoard
{
public:
    BattleshipBoard(int width = STANDARD_GRID_SIZE, int height = STANDARD_GRID_SIZE);

    void Reset(int width = STANDARD_GRID_SIZE, int height = STANDARD_GRID_SIZE);

    int GetWidth() const { return width_; }
    int GetHeight() const { return height_; }
    bool InBounds(GridCoord c) const;

    bool CanPlaceShip(uint8_t ownerSlot, EShipType type, GridCoord origin, EOrientation orient, const SectorBounds* optionalSector = nullptr) const;
    bool PlaceShip(uint8_t ownerSlot, EShipType type, GridCoord origin, EOrientation orient, const SectorBounds* optionalSector = nullptr);
    void RemovePlayerFleet(uint8_t ownerSlot);
    bool AutoPlaceFleet(uint8_t ownerSlot, uint32_t seed, const SectorBounds* optionalSector = nullptr);

    bool HasCompleteFleet(uint8_t ownerSlot) const;
    int GetSurvivingShipCount(uint8_t ownerSlot) const;
    bool HasBeenTargeted(GridCoord coord) const;

    ShotRecord ResolveShot(uint8_t shooterSlot, uint8_t targetSlot, GridCoord coord);
    void ApplyRemoteShotRecord(const ShotRecord& record);

    ECellState GetRawCellState(GridCoord coord) const;
    ECellState GetVisibleCellState(GridCoord coord, uint8_t viewerSlot, bool revealAll = false) const;

    const std::vector<ShipInstance>& GetShips() const { return ships_; }
    std::vector<ShipInstance> GetPlayerShips(uint8_t ownerSlot) const;
    std::vector<ShipInstance> GetVisibleShips(uint8_t viewerSlot, bool revealAll = false) const;

    static SectorBounds ComputePlayerSector(int arenaSize, uint8_t slotIndex, int totalPlayers);

private:
    int CellIndex(GridCoord c) const { return c.y * width_ + c.x; }

    int width_ = STANDARD_GRID_SIZE;
    int height_ = STANDARD_GRID_SIZE;
    std::vector<ECellState> cells_;
    std::vector<ShipInstance> ships_;
};

} // namespace Battleship
