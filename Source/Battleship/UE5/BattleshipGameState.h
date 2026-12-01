#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "BattleshipUE5Types.h"
#include "BattleshipGameState.generated.h"

class ABattleshipPlayerState;

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipCommanderSlotStats
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Stats")
	int32 CommanderSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Stats")
	int32 ShipsRemaining = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Stats")
	int32 HitsScored = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Stats")
	int32 ShotsFired = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Stats")
	bool bSlotOccupied = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Stats")
	bool bEliminated = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnBattleshipPhaseReplicated,
	EBattleshipPhase, NewPhase);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnBattleshipSalvoImpactMulticast,
	const FBattleshipSalvoResult&, SalvoResult);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(
	FOnBattleshipChatLineMulticast,
	int32, SenderSlot,
	const FString&, SenderCallsign,
	const FString&, MessageText);

UCLASS()
class BATTLESHIP_API ABattleshipGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	ABattleshipGameState();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(NetMulticast, Reliable)
	void MulticastNotifySalvoImpact(const FBattleshipSalvoResult& SalvoResult);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastReceiveChatLine(int32 SenderSlot, const FString& SenderCallsign, const FString& MessageText);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastSyncFullBoardPlacements(const TArray<FBattleshipVesselPlacement>& AllPlayerVessels);

	UFUNCTION(BlueprintPure, Category = "Battleship|Visibility")
	TArray<FBattleshipVesselPlacement> BuildFogFilteredVesselsForViewer(int32 ViewerSlot) const;

	UFUNCTION(BlueprintPure, Category = "Battleship|Visibility")
	EBattleshipCellMark GetVisibleGridCellMark(int32 BoardSlot, int32 GridX, int32 GridY, int32 ViewerSlot) const;

	UFUNCTION(BlueprintPure, Category = "Battleship|Stats")
	FBattleshipCommanderSlotStats GetCommanderStatsForSlot(int32 SlotIndex) const;

	void SetCommanderStatsForSlot(int32 SlotIndex, const FBattleshipCommanderSlotStats& InStats);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	EBattleshipPhase GetCurrentPhase() const { return CurrentPhase; }

	void SetCurrentPhase(EBattleshipPhase InPhase);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	EBattleshipRuleVariant GetRuleVariant() const { return RuleVariant; }

	void SetRuleVariant(EBattleshipRuleVariant InVariant);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	int32 GetActiveTurnSlot() const { return ActiveTurnSlot; }

	void SetActiveTurnSlot(int32 InTurnSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	int32 GetShotsRemainingInTurn() const { return ShotsRemainingInTurn; }

	void SetShotsRemainingInTurn(int32 InShotsRemaining);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	int32 GetWinnerSlot() const { return WinnerSlot; }

	void SetWinnerSlot(int32 InWinnerSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	int32 GetSharedArenaDimension() const { return SharedArenaDimension; }

	void SetSharedArenaDimension(int32 InDimension);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	const TArray<FBattleshipPeerDescriptor>& GetCommanderRoster() const { return CommanderRoster; }

	void SetCommanderRoster(const TArray<FBattleshipPeerDescriptor>& InRoster);

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	const TArray<FBattleshipSalvoResult>& GetReplicatedSalvoHistory() const { return ReplicatedSalvoHistory; }

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	const TArray<FString>& GetFormattedChatLog() const { return FormattedChatLog; }

	UFUNCTION(BlueprintPure, Category = "Battleship|MatchState")
	ABattleshipPlayerState* FindCommanderPlayerState(int32 SlotIndex) const;

	void ReplaceAuthoritativeSlotFleet(int32 OwnerSlot, const TArray<FBattleshipVesselPlacement>& SlotVessels);
	void SetAllAuthoritativePlacements(const TArray<FBattleshipVesselPlacement>& InPlacements);
	const TArray<FBattleshipVesselPlacement>& GetAuthoritativePlacements() const { return AuthoritativeVesselPlacements; }
	const TArray<FBattleshipVesselPlacement>& GetSyncedBoardPlacements() const { return SyncedBoardPlacements; }

	UPROPERTY(BlueprintAssignable, Category = "Battleship|MatchState")
	FOnBattleshipPhaseReplicated OnMatchPhaseReplicated;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|MatchState")
	FOnBattleshipSalvoImpactMulticast OnSalvoImpactMulticast;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|MatchState")
	FOnBattleshipChatLineMulticast OnChatLineMulticast;

	uint8 RawGridMarks[8][100];

protected:
	UFUNCTION()
	void OnRep_CurrentPhase();

	UFUNCTION()
	void OnRep_RuleVariant();

	UFUNCTION()
	void OnRep_ActiveTurnSlot();

	UFUNCTION()
	void OnRep_WinnerSlot();

	UPROPERTY(ReplicatedUsing = OnRep_CurrentPhase, BlueprintReadOnly, Category = "Battleship|MatchState")
	EBattleshipPhase CurrentPhase = EBattleshipPhase::Lobby;

	UPROPERTY(ReplicatedUsing = OnRep_RuleVariant, BlueprintReadOnly, Category = "Battleship|MatchState")
	EBattleshipRuleVariant RuleVariant = EBattleshipRuleVariant::IndividualClassic;

	UPROPERTY(ReplicatedUsing = OnRep_ActiveTurnSlot, BlueprintReadOnly, Category = "Battleship|MatchState")
	int32 ActiveTurnSlot = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|MatchState")
	int32 ShotsRemainingInTurn = 1;

	UPROPERTY(ReplicatedUsing = OnRep_WinnerSlot, BlueprintReadOnly, Category = "Battleship|MatchState")
	int32 WinnerSlot = -1;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|MatchState")
	int32 SharedArenaDimension = 10;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|MatchState")
	TArray<FBattleshipPeerDescriptor> CommanderRoster;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|MatchState")
	TArray<FBattleshipSalvoResult> ReplicatedSalvoHistory;

private:
	FBattleshipCommanderSlotStats SlotScoreTable[8];
	TArray<FBattleshipVesselPlacement> AuthoritativeVesselPlacements;
	TArray<FBattleshipVesselPlacement> SyncedBoardPlacements;
	TArray<FString> FormattedChatLog;
};
