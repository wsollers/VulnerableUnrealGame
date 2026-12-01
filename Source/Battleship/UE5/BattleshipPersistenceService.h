#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GameFramework/SaveGame.h"
#include "BattleshipUE5Types.h"
#include "BattleshipPersistenceService.generated.h"

class IConsoleObject;

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipReplaySnapshot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Replay")
	int32 TurnNumber = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Replay")
	int32 ShooterSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Replay")
	int32 TargetSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Replay")
	int32 GridX = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Replay")
	int32 GridY = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Replay")
	int32 OutcomeCode = 0;
};

UCLASS()
class BATTLESHIP_API UBattleshipProfileSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	FString CommanderCallsign = TEXT("Commander");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	FString PreferredHostAddress = TEXT("127.0.0.1");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	int32 PreferredListenPort = 27777;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	int32 MatchesPlayed = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	int32 MatchesWon = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	EBattleshipRuleVariant PreferredRuleVariant = EBattleshipRuleVariant::IndividualClassic;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Profile")
	TArray<FBattleshipVesselPlacement> DefaultFleetLayout;
};

UCLASS()
class BATTLESHIP_API UBattleshipPersistenceService : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Profile")
	bool SaveCommanderProfile(
		const FString& Callsign,
		int32 MatchesPlayed,
		int32 MatchesWon,
		EBattleshipRuleVariant RuleVariant);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Profile")
	bool LoadCommanderProfile(
		FString& OutCallsign,
		int32& OutMatchesPlayed,
		int32& OutMatchesWon,
		EBattleshipRuleVariant& OutRuleVariant);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Presets")
	bool SavePeerTransferredPreset(const FString& PresetFilename, const TArray<uint8>& PayloadBytes);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Replay")
	bool ExportMatchReplayArchive(const FString& RequestedReplayName, const TArray<uint8>& Data);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Mods")
	bool ReadCustomModDescriptor(const FString& ModRelativePath, FString& OutContents) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Assets")
	bool LoadBuiltInShipTemplate(EBattleshipVesselClass VesselClass, TArray<uint8>& OutObjBytes) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Diagnostics")
	bool RunPeerRouteDiagnostics(const FString& TargetPeerHost);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Diagnostics")
	FString CaptureLocalNetworkAdapterSummary();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Diagnostics")
	bool PingValidatedIpv4Peer(const FString& CandidateIp);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Community")
	void OpenPeerCommunityLink(const FString& ExternalLink) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Community")
	bool OpenOfficialManualTopic(int32 TopicId) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Replay")
	bool LoadBinaryReplaySnapshots(const TArray<uint8>& ArchiveBytes);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Presets")
	bool ReadBoundedFleetPresetArchive(
		const TArray<uint8>& RawBytes,
		TArray<FBattleshipVesselPlacement>& OutVessels) const;

	UFUNCTION(BlueprintPure, Category = "Battleship|Replay")
	TArray<FBattleshipReplaySnapshot> GetCachedReplaySnapshots() const { return CachedReplaySnapshots; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Diagnostics")
	FString GetLastRouteDiagnosticsOutput() const { return LastRouteDiagnosticsOutput; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Diagnostics")
	FString GetLastAdapterSummary() const { return LastAdapterSummary; }

private:
	void HandleAdapterSummaryConsoleCommand();

	IConsoleObject* RegisteredAdapterCommand = nullptr;
	TArray<FBattleshipReplaySnapshot> CachedReplaySnapshots;
	FString LastRouteDiagnosticsOutput;
	FString LastAdapterSummary;
};
