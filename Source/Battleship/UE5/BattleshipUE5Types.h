#pragma once

#include "CoreMinimal.h"
#include "BattleshipUE5Types.generated.h"

UENUM(BlueprintType)
enum class EBattleshipRuleVariant : uint8
{
	IndividualClassic = 0,
	IndividualSalvo = 1,
	SharedOceanArena = 2
};

UENUM(BlueprintType)
enum class EBattleshipPhase : uint8
{
	Lobby = 0,
	Placement = 1,
	Battle = 2,
	PostMatch = 3
};

UENUM(BlueprintType)
enum class EBattleshipVesselClass : uint8
{
	Carrier = 0,
	Battleship = 1,
	Cruiser = 2,
	Submarine = 3,
	Destroyer = 4
};

UENUM(BlueprintType)
enum class EBattleshipCellMark : uint8
{
	Water = 0,
	Vessel = 1,
	Miss = 2,
	Hit = 3,
	Sunk = 4
};

UENUM(BlueprintType)
enum class EBattleshipAudioCue : uint8
{
	CannonFire = 0,
	WaterSplash = 1,
	ExplosionHit = 2,
	ShipSinking = 3,
	SonarPing = 4,
	VictoryFanfare = 5,
	DefeatHorn = 6,
	OceanAmbient = 7
};

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipPeerDescriptor
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	int32 PeerSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	int32 PeerHashId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	FString Callsign;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	FString EndpointAddress;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	int32 ListenPort = 27777;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	bool bIsBot = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	bool bReady = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	bool bFleetCommitted = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	bool bEliminated = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	int32 ShipsRemaining = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	int32 HitsScored = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|P2P")
	int32 ShotsFired = 0;
};

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipVesselPlacement
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	EBattleshipVesselClass VesselClass = EBattleshipVesselClass::Destroyer;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	int32 OwnerSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	int32 OriginX = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	int32 OriginY = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	bool bVertical = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	int32 Length = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Board")
	int32 HitMask = 0;

	bool IsSunk() const
	{
		return Length > 0 && HitMask == ((1 << Length) - 1);
	}
};

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipSalvoResult
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	int32 ShooterSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	int32 TargetSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	int32 GridX = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	int32 GridY = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	int32 OutcomeCode = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	int32 ImpactedOwnerSlot = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	bool bShipSunk = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	bool bPlayerEliminated = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Combat")
	FBattleshipVesselPlacement RevealedVessel;
};

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipLanSessionEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	int32 SearchResultIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	FString HostCallsign;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	FString EndpointString;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	EBattleshipRuleVariant RuleVariant = EBattleshipRuleVariant::IndividualClassic;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	int32 CurrentPlayers = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	int32 MaxPlayers = 8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Online")
	int32 PingMs = 0;
};
