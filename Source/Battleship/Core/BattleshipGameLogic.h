#pragma once

#include "BattleshipBoard.h"

namespace Battleship
{

class BattleshipGameLogic
{
public:
    BattleshipGameLogic();

    void ResetMatch(EGameRuleMode mode = EGameRuleMode::IndividualClassic);
    void SetRuleMode(EGameRuleMode mode);
    EGameRuleMode GetRuleMode() const { return ruleMode_; }

    EMatchPhase GetPhase() const { return phase_; }
    void SetPhase(EMatchPhase phase) { phase_ = phase; }

    int AssignNextFreeSlot(uint32_t peerId, const char* name, bool isBot);
    bool AddOrUpdatePlayer(uint8_t slot, uint32_t peerId, const char* name, bool isBot);
    void RemovePlayer(uint8_t slot);
    int FindSlotByPeerId(uint32_t peerId) const;
    void SetPlayerReady(uint8_t slot, bool ready);

    int GetOccupiedPlayerCount() const;
    int GetSurvivingPlayerCount() const;
    bool CanStartMatch() const;
    bool StartPlacementPhase();

    SectorBounds GetPlacementBoundsForSlot(uint8_t slot) const;
    bool PlacePlayerShip(uint8_t slot, EShipType type, GridCoord origin, EOrientation orient);
    void ClearPlayerShips(uint8_t slot);
    bool AutoPlaceForPlayer(uint8_t slot, uint32_t seed);
    bool MarkPlacementComplete(uint8_t slot);
    bool AreAllPlacementsComplete() const;
    bool TryBeginBattlePhase();

    bool CanPlayerFire(uint8_t shooterSlot, uint8_t targetSlot, GridCoord coord) const;
    ShotRecord ExecuteShot(uint8_t shooterSlot, uint8_t targetSlot, GridCoord coord);
    void ApplyAuthoritativeShot(const ShotRecord& record, uint8_t nextTurnSlot, int nextShotsRemaining, int winnerSlot);

    bool ComputeBotMove(uint8_t botSlot, uint8_t& outTargetSlot, GridCoord& outCoord, uint32_t rngSeed) const;

    uint8_t GetActiveTurnSlot() const { return activeTurnSlot_; }
    int GetShotsRemainingInTurn() const { return shotsRemainingInTurn_; }
    int GetWinnerSlot() const { return winnerSlot_; }

    const PlayerSlotInfo& GetPlayer(uint8_t slot) const { return players_[slot % MAX_PLAYERS]; }
    PlayerSlotInfo& GetPlayerMutable(uint8_t slot) { return players_[slot % MAX_PLAYERS]; }

    const BattleshipBoard& GetIndividualBoard(uint8_t slot) const { return individualBoards_[slot % MAX_PLAYERS]; }
    BattleshipBoard& GetIndividualBoardMutable(uint8_t slot) { return individualBoards_[slot % MAX_PLAYERS]; }

    const BattleshipBoard& GetSharedBoard() const { return sharedBoard_; }
    BattleshipBoard& GetSharedBoardMutable() { return sharedBoard_; }

    const std::vector<ShotRecord>& GetShotHistory() const { return shotHistory_; }
    void AddChatMessage(uint8_t senderSlot, const char* senderName, const char* text);
    const std::vector<ChatEntry>& GetChatLog() const { return chatLog_; }

    void AdvanceToNextSurvivingPlayer();

private:
    int ComputeSalvoCountForSlot(uint8_t slot) const;
    void CheckEliminationAndVictory();

    EGameRuleMode ruleMode_ = EGameRuleMode::IndividualClassic;
    EMatchPhase phase_ = EMatchPhase::Lobby;
    std::array<PlayerSlotInfo, MAX_PLAYERS> players_{};
    std::array<BattleshipBoard, MAX_PLAYERS> individualBoards_{};
    BattleshipBoard sharedBoard_{};

    uint8_t activeTurnSlot_ = 0;
    int shotsRemainingInTurn_ = 1;
    int winnerSlot_ = -1;

    std::vector<ShotRecord> shotHistory_;
    std::vector<ChatEntry> chatLog_;
};

} // namespace Battleship
