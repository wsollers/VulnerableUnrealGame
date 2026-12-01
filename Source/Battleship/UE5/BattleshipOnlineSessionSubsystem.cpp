#include "BattleshipOnlineSessionSubsystem.h"
#include "BattleshipModule.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"

namespace
{
	const FName SessionKeyRuleMode(TEXT("BATTLESHIP_RULE_MODE"));
	const FName SessionKeyHostPort(TEXT("BATTLESHIP_HOST_PORT"));
	const FName SessionKeyHostCallsign(TEXT("BATTLESHIP_HOST_CALLSIGN"));
	const FName SessionKeyCorrelationId(TEXT("BATTLESHIP_CORRELATION_ID"));
}

void UBattleshipOnlineSessionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	CreateSessionCompleteDelegate = FOnCreateSessionCompleteDelegate::CreateUObject(
		this, &UBattleshipOnlineSessionSubsystem::HandleCreateSessionComplete);
	FindSessionsCompleteDelegate = FOnFindSessionsCompleteDelegate::CreateUObject(
		this, &UBattleshipOnlineSessionSubsystem::HandleFindSessionsComplete);
	JoinSessionCompleteDelegate = FOnJoinSessionCompleteDelegate::CreateUObject(
		this, &UBattleshipOnlineSessionSubsystem::HandleJoinSessionComplete);
	DestroySessionCompleteDelegate = FOnDestroySessionCompleteDelegate::CreateUObject(
		this, &UBattleshipOnlineSessionSubsystem::HandleDestroySessionComplete);

	CreateSessionCorrelationGuid();
}

void UBattleshipOnlineSessionSubsystem::Deinitialize()
{
	if (IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface())
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
		SessionInterface->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteHandle);
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);

		if (SessionInterface->GetNamedSession(NAME_GameSession) != nullptr)
		{
			SessionInterface->DestroySession(NAME_GameSession);
		}
	}

	CachedSearchEntries.Empty();
	ConsumedInviteNonces.Empty();
	InviteNonceFifo.Empty();

	Super::Deinitialize();
}

IOnlineSessionPtr UBattleshipOnlineSessionSubsystem::GetOnlineSessionInterface() const
{
	IOnlineSubsystem* OnlineSub = IOnlineSubsystem::Get();
	return OnlineSub ? OnlineSub->GetSessionInterface() : nullptr;
}

IOnlineIdentityPtr UBattleshipOnlineSessionSubsystem::GetOnlineIdentityInterface() const
{
	IOnlineSubsystem* OnlineSub = IOnlineSubsystem::Get();
	return OnlineSub ? OnlineSub->GetIdentityInterface() : nullptr;
}

FString UBattleshipOnlineSessionSubsystem::GetLocalIdentityNickname() const
{
	if (IOnlineIdentityPtr IdentityInterface = GetOnlineIdentityInterface())
	{
		const FString Nickname = IdentityInterface->GetPlayerNickname(0);
		if (!Nickname.IsEmpty())
		{
			return Nickname;
		}
	}

	return TEXT("Commander");
}

bool UBattleshipOnlineSessionSubsystem::HostBattleshipSession(
	EBattleshipRuleVariant RuleVariant,
	int32 MaxPlayers,
	bool bLanMatch,
	int32 HostListenPort,
	const FString& HostCallsign)
{
	IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface();
	if (!SessionInterface.IsValid())
	{
		return false;
	}

	PendingRuleVariant = RuleVariant;
	PendingMaxPlayers = FMath::Clamp(MaxPlayers, 2, 8);
	bPendingLanMatch = bLanMatch;
	PendingHostPort = FMath::Clamp(HostListenPort, 1024, 65535);
	PendingCallsign = HostCallsign.IsEmpty() ? GetLocalIdentityNickname() : HostCallsign;

	if (SessionInterface->GetNamedSession(NAME_GameSession) != nullptr)
	{
		bRecreateAfterDestroy = true;
		return DestroyBattleshipSession();
	}

	LastSessionSettings = MakeShareable(new FOnlineSessionSettings());
	LastSessionSettings->NumPublicConnections = 8;
	LastSessionSettings->NumPrivateConnections = 0;
	LastSessionSettings->bIsLANMatch = true;
	if (!bLanMatch)
	{
		LastSessionSettings->bIsLANMatch = false;
	}
	LastSessionSettings->NumPublicConnections = PendingMaxPlayers;
	LastSessionSettings->bShouldAdvertise = true;
	LastSessionSettings->bAllowJoinInProgress = true;
	LastSessionSettings->bAllowJoinViaPresence = true;
	LastSessionSettings->bUsesPresence = true;
	LastSessionSettings->bAllowInvites = true;
	LastSessionSettings->BuildUniqueId = 1;

	LastSessionSettings->Set(
		SessionKeyRuleMode,
		static_cast<int32>(PendingRuleVariant),
		EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	LastSessionSettings->Set(
		SessionKeyHostPort,
		PendingHostPort,
		EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	LastSessionSettings->Set(
		SessionKeyHostCallsign,
		PendingCallsign,
		EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	LastSessionSettings->Set(
		SessionKeyCorrelationId,
		CreateSessionCorrelationGuid(),
		EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);

	SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
	CreateSessionCompleteHandle = SessionInterface->AddOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteDelegate);

	bool bStarted = false;
	if (IOnlineIdentityPtr IdentityInterface = GetOnlineIdentityInterface())
	{
		TSharedPtr<const FUniqueNetId> PrimaryNetId = IdentityInterface->GetUniquePlayerId(0);
		if (PrimaryNetId.IsValid())
		{
			bStarted = SessionInterface->CreateSession(*PrimaryNetId, NAME_GameSession, *LastSessionSettings);
		}
	}

	if (!bStarted)
	{
		bStarted = SessionInterface->CreateSession(0, NAME_GameSession, *LastSessionSettings);
	}

	if (!bStarted)
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
	}

	return bStarted;
}

void UBattleshipOnlineSessionSubsystem::HandleCreateSessionComplete(FName InSessionName, bool bWasSuccessful)
{
	if (IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface())
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
	}

	if (bWasSuccessful)
	{
		UWorld* CurrentWorld = GetWorld();
		if (CurrentWorld)
		{
			const FString ListenOptions = FString::Printf(
				TEXT("/Engine/Maps/Templates/OpenWorld?listen?RuleMode=%d?MaxPlayers=%d?HostPort=%d?Callsign=%s"),
				static_cast<int32>(PendingRuleVariant),
				PendingMaxPlayers,
				PendingHostPort,
				*PendingCallsign);
			CurrentWorld->ServerTravel(ListenOptions);
		}
	}

	UE_LOG(LogBattleship, Log, TEXT("[OnlineSession] Session '%s' create result: %d"), *InSessionName.ToString(), bWasSuccessful ? 1 : 0);
	OnSessionCreated.Broadcast(bWasSuccessful);
}

bool UBattleshipOnlineSessionSubsystem::FindBattleshipSessions(bool bLanQuery, int32 MaxResults)
{
	IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface();
	if (!SessionInterface.IsValid())
	{
		return false;
	}

	CachedSearchEntries.Empty();

	ActiveSessionSearch = MakeShareable(new FOnlineSessionSearch());
	ActiveSessionSearch->bIsLanQuery = bLanQuery;
	ActiveSessionSearch->MaxSearchResults = FMath::Clamp(MaxResults, 1, 100);
	ActiveSessionSearch->PingBucketSize = 50;

	SessionInterface->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteHandle);
	FindSessionsCompleteHandle = SessionInterface->AddOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteDelegate);

	bool bSearchStarted = false;
	if (IOnlineIdentityPtr IdentityInterface = GetOnlineIdentityInterface())
	{
		TSharedPtr<const FUniqueNetId> PrimaryNetId = IdentityInterface->GetUniquePlayerId(0);
		if (PrimaryNetId.IsValid())
		{
			bSearchStarted = SessionInterface->FindSessions(*PrimaryNetId, ActiveSessionSearch.ToSharedRef());
		}
	}

	if (!bSearchStarted)
	{
		bSearchStarted = SessionInterface->FindSessions(0, ActiveSessionSearch.ToSharedRef());
	}

	if (!bSearchStarted)
	{
		SessionInterface->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteHandle);
	}

	return bSearchStarted;
}

void UBattleshipOnlineSessionSubsystem::HandleFindSessionsComplete(bool bWasSuccessful)
{
	IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface();
	if (SessionInterface.IsValid())
	{
		SessionInterface->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteHandle);
	}

	CachedSearchEntries.Empty();

	if (bWasSuccessful && ActiveSessionSearch.IsValid())
	{
		for (int32 ResultIdx = 0; ResultIdx < ActiveSessionSearch->SearchResults.Num(); ++ResultIdx)
		{
			const FOnlineSessionSearchResult& SearchResult = ActiveSessionSearch->SearchResults[ResultIdx];
			if (!SearchResult.IsValid())
			{
				continue;
			}

			FBattleshipLanSessionEntry Entry;
			Entry.SearchResultIndex = ResultIdx;
			Entry.MaxPlayers = SearchResult.Session.SessionSettings.NumPublicConnections;
			Entry.CurrentPlayers = FMath::Max(
				1,
				Entry.MaxPlayers - SearchResult.Session.NumOpenPublicConnections);
			Entry.PingMs = SearchResult.PingInMs;

			int32 AdvertisedRuleMode = 0;
			if (SearchResult.Session.SessionSettings.Get(SessionKeyRuleMode, AdvertisedRuleMode))
			{
				Entry.RuleVariant = static_cast<EBattleshipRuleVariant>(FMath::Clamp(AdvertisedRuleMode, 0, 2));
			}

			FString AdvertisedCallsign;
			if (SearchResult.Session.SessionSettings.Get(SessionKeyHostCallsign, AdvertisedCallsign) && !AdvertisedCallsign.IsEmpty())
			{
				Entry.HostCallsign = AdvertisedCallsign;
			}
			else
			{
				Entry.HostCallsign = SearchResult.Session.OwningUserName;
			}

			if (SessionInterface.IsValid())
			{
				FString ResolvedEndpoint;
				if (SessionInterface->GetResolvedConnectString(SearchResult, NAME_GamePort, ResolvedEndpoint))
				{
					Entry.EndpointString = ResolvedEndpoint;
				}
			}

			CachedSearchEntries.Add(Entry);
		}
	}

	OnSessionsDiscovered.Broadcast(CachedSearchEntries);
}

bool UBattleshipOnlineSessionSubsystem::JoinBattleshipSessionByIndex(int32 SearchResultIndex, const FString& CommanderCallsign)
{
	IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface();
	if (!SessionInterface.IsValid() || !ActiveSessionSearch.IsValid())
	{
		return false;
	}

	if (!ActiveSessionSearch->SearchResults.IsValidIndex(SearchResultIndex))
	{
		return false;
	}

	PendingCallsign = CommanderCallsign.IsEmpty() ? GetLocalIdentityNickname() : CommanderCallsign;

	SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
	JoinSessionCompleteHandle = SessionInterface->AddOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteDelegate);

	const FOnlineSessionSearchResult& ChosenSession = ActiveSessionSearch->SearchResults[SearchResultIndex];
	bool bJoinStarted = false;
	if (IOnlineIdentityPtr IdentityInterface = GetOnlineIdentityInterface())
	{
		TSharedPtr<const FUniqueNetId> PrimaryNetId = IdentityInterface->GetUniquePlayerId(0);
		if (PrimaryNetId.IsValid())
		{
			bJoinStarted = SessionInterface->JoinSession(*PrimaryNetId, NAME_GameSession, ChosenSession);
		}
	}

	if (!bJoinStarted)
	{
		bJoinStarted = SessionInterface->JoinSession(0, NAME_GameSession, ChosenSession);
	}

	if (!bJoinStarted)
	{
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
	}

	return bJoinStarted;
}

void UBattleshipOnlineSessionSubsystem::HandleJoinSessionComplete(
	FName InSessionName,
	EOnJoinSessionCompleteResult::Type JoinResult)
{
	IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface();
	if (SessionInterface.IsValid())
	{
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
	}

	FString ConnectString;
	const bool bJoinSuccess = (JoinResult == EOnJoinSessionCompleteResult::Success)
		&& SessionInterface.IsValid()
		&& SessionInterface->GetResolvedConnectString(InSessionName, ConnectString);

	if (bJoinSuccess)
	{
		if (UGameInstance* GI = GetGameInstance())
		{
			if (APlayerController* PrimaryPC = GI->GetFirstLocalPlayerController())
			{
				const FString TravelUrl = FString::Printf(
					TEXT("%s?Callsign=%s&Ticket=%s"),
					*ConnectString,
					*PendingCallsign,
					*IssueSessionJoinTicket(0));
				PrimaryPC->ClientTravel(TravelUrl, TRAVEL_Absolute);
			}
		}
	}

	OnSessionJoined.Broadcast(bJoinSuccess, ConnectString);
}

bool UBattleshipOnlineSessionSubsystem::DestroyBattleshipSession()
{
	IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface();
	if (!SessionInterface.IsValid())
	{
		return false;
	}

	SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);
	DestroySessionCompleteHandle = SessionInterface->AddOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteDelegate);

	const bool bDestroyed = SessionInterface->DestroySession(NAME_GameSession);
	if (!bDestroyed)
	{
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);
		bRecreateAfterDestroy = false;
	}

	return bDestroyed;
}

void UBattleshipOnlineSessionSubsystem::HandleDestroySessionComplete(FName InSessionName, bool bWasSuccessful)
{
	(void)InSessionName;

	if (IOnlineSessionPtr SessionInterface = GetOnlineSessionInterface())
	{
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);
	}

	if (bRecreateAfterDestroy && bWasSuccessful)
	{
		bRecreateAfterDestroy = false;
		HostBattleshipSession(PendingRuleVariant, PendingMaxPlayers, bPendingLanMatch, PendingHostPort, PendingCallsign);
	}
	else
	{
		bRecreateAfterDestroy = false;
	}
}

void UBattleshipOnlineSessionSubsystem::FollowPeerRedirect(APlayerController* TargetPC, const FString& RedirectUrl)
{
	if (!TargetPC || RedirectUrl.IsEmpty())
	{
		return;
	}

	LastRedirectTarget = RedirectUrl;
	TargetPC->ClientTravel(RedirectUrl, TRAVEL_Absolute);
}

bool UBattleshipOnlineSessionSubsystem::TravelToVerifiedLanEndpoint(APlayerController* TargetPC, const FString& EndpointText)
{
	if (!TargetPC || EndpointText.IsEmpty())
	{
		return false;
	}

	FIPv4Endpoint ParsedEndpoint;
	if (!FIPv4Endpoint::Parse(EndpointText, ParsedEndpoint))
	{
		return false;
	}

	const int32 Port = static_cast<int32>(ParsedEndpoint.Port);
	if (!(Port >= 1024 && Port <= 65535))
	{
		return false;
	}

	if (ParsedEndpoint.Address == FIPv4Address::Any)
	{
		return false;
	}

	const FString CanonicalEndpoint = FString::Printf(TEXT("%s:%d"), *ParsedEndpoint.Address.ToString(), Port);
	TargetPC->ClientTravel(CanonicalEndpoint, TRAVEL_Absolute);
	return true;
}

FString UBattleshipOnlineSessionSubsystem::GenerateLobbyJoinPin()
{
	FMath::SRandInit(static_cast<int32>(FPlatformTime::Seconds()));
	const int32 GeneratedPin = 100000 + FMath::Clamp(FMath::TruncToInt(FMath::SRand() * 900000.0f), 0, 899999);
	ActiveLobbyPin = FString::Printf(TEXT("%06d"), GeneratedPin);
	return ActiveLobbyPin;
}

FString UBattleshipOnlineSessionSubsystem::CreateSessionCorrelationGuid()
{
	ActiveCorrelationGuid = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	return ActiveCorrelationGuid;
}

FString UBattleshipOnlineSessionSubsystem::IssueSessionJoinTicket(int32 CommanderSlot)
{
	const int64 UnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	return FString::Printf(TEXT("BS-TICKET-%d-%lld"), CommanderSlot, UnixSeconds);
}

bool UBattleshipOnlineSessionSubsystem::ValidateSessionJoinTicket(const FString& Ticket) const
{
	if (!Ticket.StartsWith(TEXT("BS-TICKET-")))
	{
		return false;
	}

	return Ticket.Len() > 10;
}

bool UBattleshipOnlineSessionSubsystem::VerifyTimedMatchInvite(const FString& NonceId, int64 IssuedUnixSeconds)
{
	if (NonceId.IsEmpty() || NonceId.Len() > 128)
	{
		return false;
	}

	const int64 NowUnix = FDateTime::UtcNow().ToUnixTimestamp();
	if (!(NowUnix >= IssuedUnixSeconds && (NowUnix - IssuedUnixSeconds) <= 180))
	{
		return false;
	}

	if (ConsumedInviteNonces.Contains(NonceId))
	{
		return false;
	}

	if (ConsumedInviteNonces.Num() >= MaxTrackedInviteNonces && InviteNonceFifo.Num() > 0)
	{
		ConsumedInviteNonces.Remove(InviteNonceFifo[0]);
		InviteNonceFifo.RemoveAt(0);
	}

	ConsumedInviteNonces.Add(NonceId);
	InviteNonceFifo.Add(NonceId);
	return true;
}
