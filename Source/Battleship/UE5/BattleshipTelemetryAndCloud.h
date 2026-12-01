#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "BattleshipUE5Types.h"
#include "BattleshipTelemetryAndCloud.generated.h"

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipLeaderboardRow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Cloud")
	int32 Rank = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Cloud")
	FString CommanderCallsign;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Cloud")
	int32 Victories = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Cloud")
	int32 MatchesPlayed = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Cloud")
	float HitAccuracy = 0.0f;
};

USTRUCT(BlueprintType)
struct BATTLESHIP_API FBattleshipMatchTelemetrySummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	FString MatchSessionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	FString WinnerCallsign;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	EBattleshipRuleVariant RuleVariant = EBattleshipRuleVariant::IndividualClassic;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	int32 TotalTurns = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	int32 TotalShotsFired = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	int32 ParticipantCount = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Battleship|Telemetry")
	float DurationSeconds = 0.0f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnBattleshipLeaderboardReceived,
	bool, bSucceeded,
	const TArray<FBattleshipLeaderboardRow>&, Entries);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(
	FOnBattleshipCloudPresetFetched,
	bool, bSucceeded,
	const FString&, SourceUrl,
	const TArray<uint8>&, PayloadBytes);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnBattleshipTelemetryDispatched,
	bool, bSucceeded,
	int32, HttpStatusCode);

UCLASS()
class BATTLESHIP_API UBattleshipTelemetryService : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Cloud")
	bool FetchPeerSharedCloudPreset(const FString& PeerProvidedUrl);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Cloud")
	bool SubmitOfficialLeaderboardEntry(
		const FString& Url,
		const FString& CommanderCallsign,
		int32 ScorePoints,
		int32 Victories);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Cloud")
	bool FetchOfficialLeaderboard(int32 MaxEntries = 25);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Telemetry")
	bool PostMatchTelemetryReport(const FBattleshipMatchTelemetrySummary& Summary);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Telemetry")
	bool SendHeartbeatWithHttpsCheck(
		const FString& Endpoint,
		const FString& SessionToken,
		int32 ActivePeerCount);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Auth")
	FString BuildSignedAuthHeader(const FString& RequestBody, const FString& TimestampIso) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Telemetry")
	FString ResolveRuntimeTelemetryToken() const;

	UFUNCTION(BlueprintPure, Category = "Battleship|Auth")
	FString ComputeLobbyPasswordHash(const FString& PlainPassword) const;

	UFUNCTION(BlueprintPure, Category = "Battleship|Cloud")
	FString ComputeAssetManifestChecksum(const TArray<uint8>& MeshData) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Diagnostics")
	bool WriteAuthSessionTrace(const FString& CommanderName, const FString& RawBearerToken);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Diagnostics")
	void LogRedactedConnectionSummary(const FString& Endpoint, const FString& TokenValue) const;

	UFUNCTION(BlueprintPure, Category = "Battleship|Cloud")
	TArray<FBattleshipLeaderboardRow> GetCachedLeaderboardEntries() const { return CachedLeaderboardEntries; }

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Cloud")
	FOnBattleshipLeaderboardReceived OnLeaderboardReceived;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Cloud")
	FOnBattleshipCloudPresetFetched OnCloudPresetFetched;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Telemetry")
	FOnBattleshipTelemetryDispatched OnTelemetryDispatched;

private:
	static bool IsAllowedOfficialCloudUrl(const FString& Url);

	void HandlePeerPresetResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully);
	void HandleTelemetryDispatchResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully);
	void HandleLeaderboardQueryResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully);
	void HandleLeaderboardSubmitResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully);
	void HandleHeartbeatResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully);

	FString ConfiguredTelemetryEndpoint;
	FString ConfiguredLeaderboardEndpoint;
	FString ConfiguredSecretAccessKey;
	FString ConfiguredAccessKeyId;
	FString SchemaIdKey = TEXT("battleship.v1.match_summary_schema");
	TArray<FBattleshipLeaderboardRow> CachedLeaderboardEntries;
};
