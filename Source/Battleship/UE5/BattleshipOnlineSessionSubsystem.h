#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "OnlineSubsystem.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "OnlineSessionSettings.h"
#include "BattleshipUE5Types.h"
#include "BattleshipOnlineSessionSubsystem.generated.h"

class APlayerController;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnBattleshipSessionCreated,
	bool, bSucceeded);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnBattleshipSessionsDiscovered,
	const TArray<FBattleshipLanSessionEntry>&, SessionEntries);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnBattleshipSessionJoined,
	bool, bSucceeded,
	const FString&, ConnectEndpoint);

UCLASS()
class BATTLESHIP_API UBattleshipOnlineSessionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	bool HostBattleshipSession(
		EBattleshipRuleVariant RuleVariant = EBattleshipRuleVariant::IndividualClassic,
		int32 MaxPlayers = 8,
		bool bLanMatch = true,
		int32 HostListenPort = 27777,
		const FString& HostCallsign = TEXT("Commander"));

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	bool FindBattleshipSessions(bool bLanQuery = true, int32 MaxResults = 32);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	bool JoinBattleshipSessionByIndex(int32 SearchResultIndex, const FString& CommanderCallsign = TEXT("Commander"));

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	bool DestroyBattleshipSession();

	UFUNCTION(BlueprintPure, Category = "Battleship|Online")
	const TArray<FBattleshipLanSessionEntry>& GetCachedSessionEntries() const { return CachedSearchEntries; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Online")
	FString GetLocalIdentityNickname() const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	void FollowPeerRedirect(APlayerController* TargetPC, const FString& RedirectUrl);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	bool TravelToVerifiedLanEndpoint(APlayerController* TargetPC, const FString& EndpointText);

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	FString GenerateLobbyJoinPin();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	FString CreateSessionCorrelationGuid();

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	FString IssueSessionJoinTicket(int32 CommanderSlot);

	UFUNCTION(BlueprintPure, Category = "Battleship|Online")
	bool ValidateSessionJoinTicket(const FString& Ticket) const;

	UFUNCTION(BlueprintCallable, Category = "Battleship|Online")
	bool VerifyTimedMatchInvite(const FString& NonceId, int64 IssuedUnixSeconds);

	UFUNCTION(BlueprintPure, Category = "Battleship|Online")
	FString GetActiveLobbyPin() const { return ActiveLobbyPin; }

	UFUNCTION(BlueprintPure, Category = "Battleship|Online")
	FString GetActiveCorrelationGuid() const { return ActiveCorrelationGuid; }

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Online")
	FOnBattleshipSessionCreated OnSessionCreated;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Online")
	FOnBattleshipSessionsDiscovered OnSessionsDiscovered;

	UPROPERTY(BlueprintAssignable, Category = "Battleship|Online")
	FOnBattleshipSessionJoined OnSessionJoined;

private:
	IOnlineSessionPtr GetOnlineSessionInterface() const;
	IOnlineIdentityPtr GetOnlineIdentityInterface() const;

	void HandleCreateSessionComplete(FName InSessionName, bool bWasSuccessful);
	void HandleFindSessionsComplete(bool bWasSuccessful);
	void HandleJoinSessionComplete(FName InSessionName, EOnJoinSessionCompleteResult::Type JoinResult);
	void HandleDestroySessionComplete(FName InSessionName, bool bWasSuccessful);

	TSharedPtr<FOnlineSessionSettings> LastSessionSettings;
	TSharedPtr<FOnlineSessionSearch> ActiveSessionSearch;
	TArray<FBattleshipLanSessionEntry> CachedSearchEntries;

	FOnCreateSessionCompleteDelegate CreateSessionCompleteDelegate;
	FOnFindSessionsCompleteDelegate FindSessionsCompleteDelegate;
	FOnJoinSessionCompleteDelegate JoinSessionCompleteDelegate;
	FOnDestroySessionCompleteDelegate DestroySessionCompleteDelegate;

	FDelegateHandle CreateSessionCompleteHandle;
	FDelegateHandle FindSessionsCompleteHandle;
	FDelegateHandle JoinSessionCompleteHandle;
	FDelegateHandle DestroySessionCompleteHandle;

	EBattleshipRuleVariant PendingRuleVariant = EBattleshipRuleVariant::IndividualClassic;
	int32 PendingMaxPlayers = 8;
	bool bPendingLanMatch = true;
	int32 PendingHostPort = 27777;
	FString PendingCallsign = TEXT("Commander");
	bool bRecreateAfterDestroy = false;

	FString ActiveLobbyPin;
	FString ActiveCorrelationGuid;
	FString LastRedirectTarget;

	TSet<FString> ConsumedInviteNonces;
	TArray<FString> InviteNonceFifo;
	static constexpr int32 MaxTrackedInviteNonces = 512;
};
