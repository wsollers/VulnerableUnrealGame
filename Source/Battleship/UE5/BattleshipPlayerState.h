#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "BattleshipUE5Types.h"
#include "BattleshipPlayerState.generated.h"

UCLASS()
class BATTLESHIP_API ABattleshipPlayerState : public APlayerState
{
	GENERATED_BODY()

public:
	ABattleshipPlayerState();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	int32 GetCommanderSlot() const { return CommanderSlot; }

	void SetCommanderSlot(int32 InSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	FString GetCommanderCallsign() const { return CommanderCallsign; }

	void SetCommanderCallsign(const FString& InCallsign);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	int32 GetShipsRemaining() const { return ShipsRemaining; }

	void SetShipsRemaining(int32 InShipsRemaining);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	int32 GetHitsScored() const { return HitsScored; }

	void SetHitsScored(int32 InHitsScored);
	void IncrementHitsScored();

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	int32 GetShotsFired() const { return ShotsFired; }

	void SetShotsFired(int32 InShotsFired);
	void IncrementShotsFired();

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	bool IsCommanderReady() const { return bCommanderReady; }

	void SetCommanderReady(bool bInReady);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	bool IsFleetCommitted() const { return bFleetCommitted; }

	void SetFleetCommitted(bool bInCommitted);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	bool IsCommanderEliminated() const { return bCommanderEliminated; }

	void SetCommanderEliminated(bool bInEliminated);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	FString GetAssignedJoinTicket() const { return AssignedJoinTicket; }

	void SetAssignedJoinTicket(const FString& InTicket);

	void SetExpectedHostToken(const FString& InHostToken);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	bool VerifyHostPrivilegeToken(const FString& CandidateToken) const;

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	bool CompareSessionDigestConstantTime(const TArray<uint8>& Left, const TArray<uint8>& Right) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|PlayerState")
	void SetCommanderTagRaw(const FString& RawTag);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	FString GetCommanderTagRaw() const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|PlayerState")
	FString FormatSquadCallsignCode(const FString& InputCode);

	UFUNCTION(BlueprintPure, Category = "Battleship|PlayerState")
	FBattleshipPeerDescriptor BuildPeerDescriptor() const;

protected:
	UFUNCTION()
	void OnRep_CommanderSlot();

	UFUNCTION()
	void OnRep_CommanderReady();

	UPROPERTY(ReplicatedUsing = OnRep_CommanderSlot, BlueprintReadOnly, Category = "Battleship|PlayerState")
	int32 CommanderSlot = -1;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	FString CommanderCallsign = TEXT("Commander");

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	int32 ShipsRemaining = 5;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	int32 HitsScored = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	int32 ShotsFired = 0;

	UPROPERTY(ReplicatedUsing = OnRep_CommanderReady, BlueprintReadOnly, Category = "Battleship|PlayerState")
	bool bCommanderReady = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	bool bFleetCommitted = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	bool bCommanderEliminated = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	FString ReplicatedSquadCode;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battleship|PlayerState")
	FString AssignedJoinTicket;

private:
	FString ExpectedHostToken;
	ANSICHAR ShortTag[16];
	ANSICHAR SquadCode[16];
};
