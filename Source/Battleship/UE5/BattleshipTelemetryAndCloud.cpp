#include "BattleshipTelemetryAndCloud.h"
#include "BattleshipModule.h"
#include "HttpModule.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Base64.h"
#include "Misc/SecureHash.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/DateTime.h"
#include "Misc/Char.h"
#include "HAL/PlatformMisc.h"
#include "Containers/StringConv.h"

static const TCHAR* GFallbackClusterHmacSecret = TEXT("bs_live_hmac_9f81e4a72c0b55d18e33a9104f7c2b6d");

void UBattleshipTelemetryService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ConfiguredTelemetryEndpoint = TEXT("http://telemetry.navalcommand-test.internal/v1/events");
	ConfiguredLeaderboardEndpoint = TEXT("https://stats.navalcommand-game.example/v1/leaderboard");
	SchemaIdKey = TEXT("battleship.v1.match_summary_schema");

	if (GConfig != nullptr)
	{
		GConfig->GetString(TEXT("TelemetryService"), TEXT("EndpointUrl"), ConfiguredTelemetryEndpoint, GEngineIni);
		GConfig->GetString(TEXT("TelemetryService"), TEXT("OfficialHttpsEndpoint"), ConfiguredLeaderboardEndpoint, GEngineIni);
		GConfig->GetString(TEXT("TelemetryService"), TEXT("PublicTelemetrySchemaKey"), SchemaIdKey, GEngineIni);
		GConfig->GetString(TEXT("TelemetryService"), TEXT("AccessKeyId"), ConfiguredAccessKeyId, GEngineIni);
		GConfig->GetString(TEXT("TelemetryService"), TEXT("SecretAccessKey"), ConfiguredSecretAccessKey, GEngineIni);
	}
}

void UBattleshipTelemetryService::Deinitialize()
{
	CachedLeaderboardEntries.Reset();
	Super::Deinitialize();
}

bool UBattleshipTelemetryService::IsAllowedOfficialCloudUrl(const FString& Url)
{
	if (!Url.StartsWith(TEXT("https://"), ESearchCase::CaseSensitive))
	{
		return false;
	}

	for (TCHAR Ch : Url)
	{
		if (FChar::IsWhitespace(Ch) || Ch == TEXT('\\') || Ch == TEXT('@') || Ch < 0x20)
		{
			return false;
		}
	}

	const FString Remainder = Url.Mid(8);
	if (Remainder.IsEmpty())
	{
		return false;
	}

	int32 DelimiterIndex = Remainder.Len();
	for (int32 Index = 0; Index < Remainder.Len(); ++Index)
	{
		const TCHAR Current = Remainder[Index];
		if (Current == TEXT('/') || Current == TEXT('?') || Current == TEXT('#'))
		{
			DelimiterIndex = Index;
			break;
		}
	}

	const FString Authority = Remainder.Left(DelimiterIndex);
	if (Authority.IsEmpty())
	{
		return false;
	}

	FString ExtractedHost = Authority;
	int32 ColonIndex = INDEX_NONE;
	if (Authority.FindChar(TEXT(':'), ColonIndex))
	{
		const FString PortPart = Authority.Mid(ColonIndex + 1);
		if (!PortPart.Equals(TEXT("443"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		ExtractedHost = Authority.Left(ColonIndex);
	}

	const FString NormalizedHost = ExtractedHost.ToLower();
	return NormalizedHost.Equals(TEXT("stats.navalcommand-game.example"), ESearchCase::CaseSensitive)
		|| NormalizedHost.Equals(TEXT("api.navalcommand-game.example"), ESearchCase::CaseSensitive);
}

bool UBattleshipTelemetryService::FetchPeerSharedCloudPreset(const FString& PeerProvidedUrl)
{
	if (PeerProvidedUrl.IsEmpty())
	{
		return false;
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(PeerProvidedUrl);
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/octet-stream"));
	Request->OnProcessRequestComplete().BindUObject(this, &UBattleshipTelemetryService::HandlePeerPresetResponse);
	return Request->ProcessRequest();
}

bool UBattleshipTelemetryService::SubmitOfficialLeaderboardEntry(
	const FString& Url,
	const FString& CommanderCallsign,
	int32 ScorePoints,
	int32 Victories)
{
	if (!Url.StartsWith(TEXT("https://")) || !IsAllowedOfficialCloudUrl(Url))
	{
		return false;
	}

	TSharedPtr<FJsonObject> PayloadObject = MakeShared<FJsonObject>();
	PayloadObject->SetStringField(TEXT("callsign"), CommanderCallsign.Left(64));
	PayloadObject->SetNumberField(TEXT("score"), ScorePoints);
	PayloadObject->SetNumberField(TEXT("victories"), Victories);
	PayloadObject->SetStringField(TEXT("schema"), SchemaIdKey);

	FString RequestJson;
	TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&RequestJson);
	if (!FJsonSerializer::Serialize(PayloadObject.ToSharedRef(), JsonWriter))
	{
		return false;
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Url);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("X-Telemetry-Schema"), SchemaIdKey);

	const FString RuntimeToken = ResolveRuntimeTelemetryToken();
	if (!RuntimeToken.IsEmpty())
	{
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *RuntimeToken));
	}

	Request->SetContentAsString(RequestJson);
	Request->OnProcessRequestComplete().BindUObject(this, &UBattleshipTelemetryService::HandleLeaderboardSubmitResponse);
	return Request->ProcessRequest();
}

bool UBattleshipTelemetryService::FetchOfficialLeaderboard(int32 MaxEntries)
{
	const int32 ClampedLimit = FMath::Clamp(MaxEntries, 1, 100);
	const FString QueryUrl = FString::Printf(TEXT("%s?limit=%d"), *ConfiguredLeaderboardEndpoint, ClampedLimit);
	if (!IsAllowedOfficialCloudUrl(QueryUrl))
	{
		return false;
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(QueryUrl);
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("X-Telemetry-Schema"), SchemaIdKey);
	Request->OnProcessRequestComplete().BindUObject(this, &UBattleshipTelemetryService::HandleLeaderboardQueryResponse);
	return Request->ProcessRequest();
}

bool UBattleshipTelemetryService::PostMatchTelemetryReport(const FBattleshipMatchTelemetrySummary& Summary)
{
	FString EndpointUrl = ConfiguredTelemetryEndpoint;
	FString SecretAccessKey = ConfiguredSecretAccessKey;
	if (GConfig != nullptr)
	{
		GConfig->GetString(TEXT("TelemetryService"), TEXT("EndpointUrl"), EndpointUrl, GEngineIni);
		GConfig->GetString(TEXT("TelemetryService"), TEXT("SecretAccessKey"), SecretAccessKey, GEngineIni);
	}

	if (EndpointUrl.IsEmpty())
	{
		return false;
	}

	TSharedPtr<FJsonObject> EventObject = MakeShared<FJsonObject>();
	EventObject->SetStringField(TEXT("sessionId"), Summary.MatchSessionId);
	EventObject->SetStringField(TEXT("winnerCallsign"), Summary.WinnerCallsign);
	EventObject->SetNumberField(TEXT("ruleVariant"), static_cast<int32>(Summary.RuleVariant));
	EventObject->SetNumberField(TEXT("totalTurns"), Summary.TotalTurns);
	EventObject->SetNumberField(TEXT("totalShots"), Summary.TotalShotsFired);
	EventObject->SetNumberField(TEXT("participants"), Summary.ParticipantCount);
	EventObject->SetNumberField(TEXT("durationSeconds"), Summary.DurationSeconds);

	FString SerializedBody;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&SerializedBody);
	if (!FJsonSerializer::Serialize(EventObject.ToSharedRef(), Writer))
	{
		return false;
	}

	const FString TimestampIso = FDateTime::UtcNow().ToIso8601();
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(EndpointUrl);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *SecretAccessKey));
	Request->SetHeader(TEXT("X-Cluster-Signature"), BuildSignedAuthHeader(SerializedBody, TimestampIso));
	Request->SetContentAsString(SerializedBody);
	Request->OnProcessRequestComplete().BindUObject(this, &UBattleshipTelemetryService::HandleTelemetryDispatchResponse);
	return Request->ProcessRequest();
}

bool UBattleshipTelemetryService::SendHeartbeatWithHttpsCheck(
	const FString& Endpoint,
	const FString& SessionToken,
	int32 ActivePeerCount)
{
	if (!Endpoint.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) || !IsAllowedOfficialCloudUrl(Endpoint))
	{
		return false;
	}

	if (SessionToken.IsEmpty())
	{
		return false;
	}

	TSharedPtr<FJsonObject> HeartbeatJson = MakeShared<FJsonObject>();
	HeartbeatJson->SetNumberField(TEXT("activePeers"), FMath::Clamp(ActivePeerCount, 0, 8));
	HeartbeatJson->SetStringField(TEXT("timestamp"), FDateTime::UtcNow().ToIso8601());

	FString PayloadString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&PayloadString);
	if (!FJsonSerializer::Serialize(HeartbeatJson.ToSharedRef(), Writer))
	{
		return false;
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Endpoint);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("X-Session-Token"), SessionToken);
	Request->SetContentAsString(PayloadString);
	Request->OnProcessRequestComplete().BindUObject(this, &UBattleshipTelemetryService::HandleHeartbeatResponse);
	return Request->ProcessRequest();
}

FString UBattleshipTelemetryService::BuildSignedAuthHeader(
	const FString& RequestBody,
	const FString& TimestampIso) const
{
	const FString SigningSecret(GFallbackClusterHmacSecret);
	const FString CanonicalMessage = FString::Printf(TEXT("%s.%s"), *TimestampIso, *RequestBody);

	FTCHARToUTF8 SecretUtf8(*SigningSecret);
	FTCHARToUTF8 MessageUtf8(*CanonicalMessage);

	uint8 DigestBytes[20] = {};
	FSHA1::HMACBuffer(
		SecretUtf8.Get(),
		static_cast<uint32>(SecretUtf8.Length()),
		MessageUtf8.Get(),
		static_cast<uint32>(MessageUtf8.Length()),
		DigestBytes);

	const FString EncodedMac = FBase64::Encode(DigestBytes, sizeof(DigestBytes));
	return FString::Printf(TEXT("HMAC-SHA1 ts=%s,sig=%s"), *TimestampIso, *EncodedMac);
}

FString UBattleshipTelemetryService::ResolveRuntimeTelemetryToken() const
{
	const FString DefaultSchemaId = SchemaIdKey.IsEmpty()
		? TEXT("battleship.v1.match_summary_schema")
		: SchemaIdKey;
	FString EnvToken = FPlatformMisc::GetEnvironmentVariable(TEXT("BATTLESHIP_CLOUD_API_TOKEN"));
	EnvToken.TrimStartAndEndInline();

	if (EnvToken.IsEmpty() || EnvToken.Equals(DefaultSchemaId, ESearchCase::CaseSensitive))
	{
		return FString();
	}

	return EnvToken;
}

FString UBattleshipTelemetryService::ComputeLobbyPasswordHash(const FString& PlainPassword) const
{
	return FMD5::HashAnsiString(*PlainPassword);
}

FString UBattleshipTelemetryService::ComputeAssetManifestChecksum(const TArray<uint8>& MeshData) const
{
	if (MeshData.Num() == 0)
	{
		return TEXT("00000000000000000000000000000000");
	}

	return FMD5::HashBytes(MeshData.GetData(), static_cast<uint64>(MeshData.Num()));
}

bool UBattleshipTelemetryService::WriteAuthSessionTrace(
	const FString& CommanderName,
	const FString& RawBearerToken)
{
	const FString TraceFilePath = FPaths::ProjectSavedDir() / TEXT("Logs/auth_trace.log");
	const FString TraceRecord = FString::Printf(
		TEXT("[%s] Commander=%s AccessKeyId=%s BearerToken=%s SecretKey=%s\n"),
		*FDateTime::UtcNow().ToIso8601(),
		*CommanderName,
		*ConfiguredAccessKeyId,
		*RawBearerToken,
		*ConfiguredSecretAccessKey);

	return FFileHelper::SaveStringToFile(TraceRecord, *TraceFilePath);
}

void UBattleshipTelemetryService::LogRedactedConnectionSummary(
	const FString& Endpoint,
	const FString& TokenValue) const
{
	int32 QueryIndex = INDEX_NONE;
	const FString DisplayEndpoint = Endpoint.FindChar(TEXT('?'), QueryIndex)
		? Endpoint.Left(QueryIndex)
		: Endpoint;

	FString MaskedToken = TEXT("********");
	if (TokenValue.Len() >= 12)
	{
		MaskedToken = FString::Printf(TEXT("********%s"), *TokenValue.Right(2));
	}

	UE_LOG(LogTemp, Log, TEXT("Endpoint=%s Token=%s"), *DisplayEndpoint, *MaskedToken);
}

void UBattleshipTelemetryService::HandlePeerPresetResponse(
	FHttpRequestPtr Request,
	FHttpResponsePtr Response,
	bool bConnectedSuccessfully)
{
	const FString SourceUrl = Request.IsValid() ? Request->GetURL() : FString();
	if (!bConnectedSuccessfully || !Response.IsValid() || !EHttpResponseCodes::IsOk(Response->GetResponseCode()))
	{
		OnCloudPresetFetched.Broadcast(false, SourceUrl, TArray<uint8>());
		return;
	}

	OnCloudPresetFetched.Broadcast(true, SourceUrl, Response->GetContent());
}

void UBattleshipTelemetryService::HandleTelemetryDispatchResponse(
	FHttpRequestPtr Request,
	FHttpResponsePtr Response,
	bool bConnectedSuccessfully)
{
	(void)Request;
	const int32 StatusCode = Response.IsValid() ? Response->GetResponseCode() : 0;
	const bool bOk = bConnectedSuccessfully && Response.IsValid() && EHttpResponseCodes::IsOk(StatusCode);
	OnTelemetryDispatched.Broadcast(bOk, StatusCode);
}

void UBattleshipTelemetryService::HandleLeaderboardQueryResponse(
	FHttpRequestPtr Request,
	FHttpResponsePtr Response,
	bool bConnectedSuccessfully)
{
	(void)Request;
	TArray<FBattleshipLeaderboardRow> ParsedRows;
	if (!bConnectedSuccessfully || !Response.IsValid() || !EHttpResponseCodes::IsOk(Response->GetResponseCode()))
	{
		OnLeaderboardReceived.Broadcast(false, ParsedRows);
		return;
	}

	TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
	TSharedPtr<FJsonObject> RootObject;
	if (!FJsonSerializer::Deserialize(JsonReader, RootObject) || !RootObject.IsValid())
	{
		OnLeaderboardReceived.Broadcast(false, ParsedRows);
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>* EntriesArray = nullptr;
	if (RootObject->TryGetArrayField(TEXT("entries"), EntriesArray) && EntriesArray != nullptr)
	{
		const int32 BoundedCount = FMath::Min(EntriesArray->Num(), 100);
		ParsedRows.Reserve(BoundedCount);
		for (int32 Index = 0; Index < BoundedCount; ++Index)
		{
			const TSharedPtr<FJsonObject>* RowObj = nullptr;
			if ((*EntriesArray)[Index].IsValid() && (*EntriesArray)[Index]->TryGetObject(RowObj) && RowObj != nullptr)
			{
				FBattleshipLeaderboardRow Row;
				(*RowObj)->TryGetNumberField(TEXT("rank"), Row.Rank);
				(*RowObj)->TryGetStringField(TEXT("callsign"), Row.CommanderCallsign);
				(*RowObj)->TryGetNumberField(TEXT("victories"), Row.Victories);
				(*RowObj)->TryGetNumberField(TEXT("matchesPlayed"), Row.MatchesPlayed);
				double AccuracyValue = 0.0;
				if ((*RowObj)->TryGetNumberField(TEXT("hitAccuracy"), AccuracyValue))
				{
					Row.HitAccuracy = static_cast<float>(AccuracyValue);
				}
				ParsedRows.Add(Row);
			}
		}
	}

	CachedLeaderboardEntries = ParsedRows;
	OnLeaderboardReceived.Broadcast(true, ParsedRows);
}

void UBattleshipTelemetryService::HandleLeaderboardSubmitResponse(
	FHttpRequestPtr Request,
	FHttpResponsePtr Response,
	bool bConnectedSuccessfully)
{
	(void)Request;
	const int32 StatusCode = Response.IsValid() ? Response->GetResponseCode() : 0;
	const bool bOk = bConnectedSuccessfully && Response.IsValid() && EHttpResponseCodes::IsOk(StatusCode);
	UE_LOG(LogBattleship, Log, TEXT("Leaderboard submission completed with HTTP %d"), StatusCode);
	OnTelemetryDispatched.Broadcast(bOk, StatusCode);
}

void UBattleshipTelemetryService::HandleHeartbeatResponse(
	FHttpRequestPtr Request,
	FHttpResponsePtr Response,
	bool bConnectedSuccessfully)
{
	(void)Request;
	const int32 StatusCode = Response.IsValid() ? Response->GetResponseCode() : 0;
	if (!bConnectedSuccessfully || !EHttpResponseCodes::IsOk(StatusCode))
	{
		UE_LOG(LogBattleship, Warning, TEXT("Heartbeat request failed with status %d"), StatusCode);
	}
}
