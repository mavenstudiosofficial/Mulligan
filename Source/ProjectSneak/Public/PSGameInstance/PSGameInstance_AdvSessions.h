#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "PlayerSettingsTypes.h"
#include "AdvancedFriendsGameInstance.h"
#include "PSSessionsTypes.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "Engine/EngineBaseTypes.h"
#include "PSGameInstance_AdvSessions.generated.h"


DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnSessionBrowserUpdated);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnSessionFlowStateChanged,
	EPSessionFlowState, OldState,
	EPSessionFlowState, NewState
);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(
	FOnSessionErrorRaised,
	EPSessionFlowError, Error,
	const FString&, Message
);

class UNetDriver;
class SWidget;
class UGameViewportClient;

UCLASS()
class PROJECTSNEAK_API UPSGameInstance_AdvSessions : public UAdvancedFriendsGameInstance
{
	GENERATED_BODY()

public:
	virtual void Init() override;
	virtual void Shutdown() override;
	virtual void LoadComplete(const float LoadTime, const FString& MapName) override;

public:
	UPROPERTY(BlueprintReadWrite, Category = "Player Settings")
	TMap<int32, FPlayerSetting> PlayerSettingsById;

	UFUNCTION(BlueprintCallable, Category = "Player Settings")
	void SetPlayerSettings(int32 PlayerId, const FPlayerSetting& Settings);

	UFUNCTION(BlueprintPure, Category = "Player Settings")
	bool GetPlayerSettings(int32 PlayerId, FPlayerSetting& OutSettings) const;

public:
	UPROPERTY(BlueprintReadOnly, Category = "Sessions")
	EPSessionFlowState SessionFlowState = EPSessionFlowState::Idle;

	UPROPERTY(BlueprintReadOnly, Category = "Sessions")
	EPSessionFlowError LastSessionError = EPSessionFlowError::None;

	UPROPERTY(BlueprintReadOnly, Category = "Sessions")
	FString LastSessionErrorMessage;

	UPROPERTY(BlueprintAssignable, Category = "Sessions")
	FOnSessionBrowserUpdated OnSessionBrowserUpdated;

	UPROPERTY(BlueprintAssignable, Category = "Sessions")
	FOnSessionFlowStateChanged OnSessionFlowStateChanged;

	UPROPERTY(BlueprintAssignable, Category = "Sessions")
	FOnSessionErrorRaised OnSessionErrorRaised;

public:
	UFUNCTION(BlueprintCallable, Category = "Sessions")
	bool RequestRefreshSessions(const FSessionSearchRequest& Request);

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	bool RequestHostSession(const FHostSessionRequest& Request);

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	bool RequestJoinSessionById(const FString& StableId);

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	bool RequestJoinSessionByCode(const FString& SessionCode);

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	bool RequestDestroyCurrentSession();

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	void NotifyEnteredLobby();

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	void NotifyEnteredMatch();

	UFUNCTION(BlueprintCallable, Category = "Sessions")
	void NotifyReturnedToMenu();

	UFUNCTION(BlueprintPure, Category = "Sessions")
	bool IsSessionFlowBusy() const;

	void ShowSessionNotice(const FString& Message);

	// Steam recovery is a separate rendezvous from the player-facing five-character code.
	bool ReadRecoverySettings(int32& BuildId, int32& Capacity, FString& Mode, bool& bAllowInvites) const;
	bool IsRestoredRoom(const FString& Id, const FString& Owner, const FString& Election) const;
	bool RequestRoomSearch(const FSessionSearchRequest& Request, const FString& Election);

	UFUNCTION(BlueprintPure, Category = "Sessions")
	TArray<FSessionBrowserEntry> GetCachedBrowserEntries() const { return CachedBrowserEntries; }

	UFUNCTION(BlueprintPure, Category = "Sessions")
	EPSessionFlowError GetLastSessionError() const { return LastSessionError; }

	UFUNCTION(BlueprintPure, Category = "Sessions")
	FString GetLastSessionErrorMessage() const { return LastSessionErrorMessage; }

private:
	enum class EDeferredSessionAction : uint8
	{
		None,
		Create,
		Join
	};

	enum class EDestroySessionReason : uint8
	{
		UserRequest,
		ReplaceExistingSession,
		FailedTravel
	};

private:
	friend class UHostMigrationSubsystem;
	bool BeginHostRequest(const FHostSessionRequest& Request, bool bRecovery);
	bool BeginJoinRequest(const FString& StableId, bool bRecovery);
	void CancelAutomaticRecovery();
	void PublishRecoveredRoom(const FString& Election, bool bDungeon);
	bool IsRecoveredRoomPublished(const FString& Election) const;
	bool ExpirePublication(float DeltaSeconds, EPSessionFlowState SentState);
	bool StartFindSessions();
	bool StartCreateSession(const FHostSessionRequest& Request);
	bool StartJoinSessionById(const FString& StableId);
	const FOnlineSessionSearchResult* GetJoinableResult(const FString& StableId);
	void HandleInviteAccepted(const bool bWasSuccessful, const int32 ControllerId, FUniqueNetIdPtr UserId, const FOnlineSessionSearchResult& InviteResult);
	bool AnswerPendingInvite(float DeltaSeconds);
	void ShowInviteFailure(const FString& Message);
	bool BeginDestroyCurrentSession(EDestroySessionReason Reason);
	bool ExecuteDeferredActionIfAny();

	void SetFlowState(EPSessionFlowState NewState);
	void RaiseSessionError(EPSessionFlowError Error, const FString& Message);
	void ClearSessionError();

	const FNamedOnlineSession* GetExistingNamedSession() const;
	bool IsSearchResultFresh(const FString& StableId) const;
	FString GenerateSessionCode() const;
	FString GetLocalHostName() const;

	void BuildBrowserEntriesFromSearch(const FOnlineSessionSearch& Search);
	FSessionBrowserEntry MakeBrowserEntry(const FOnlineSessionSearchResult& Result) const;
	void CacheBrowserEntry(const FSessionBrowserEntry& Entry, const FOnlineSessionSearchResult& Result);

	void HandleCreateSessionComplete(FName SessionName, bool bWasSuccessful);
	void HandleFindSessionsComplete(bool bWasSuccessful);
	void HandleJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result);
	void HandleDestroySessionComplete(FName SessionName, bool bWasSuccessful, EDestroySessionReason Reason);

	void HandlePostLoadMap(UWorld* World);
	void UpdateDestinationState(UWorld* World, const FString& MapName);
	void EnterSessionDestination(EPSessionFlowState Destination);
	void PublishSessionDestination();
	void HandleDestinationPublished(FName SessionName, bool bWasSuccessful, EPSessionFlowState SentState);
	bool RetryDestinationPublication(float DeltaSeconds);
	void ResetDestinationPublication();

	bool IsTrackingSessionTravel() const;
	void RecoverFromSessionTravelFailure(EPSessionFlowError Error, const FString& Message);
	void HandleNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString);
	void HandleTravelFailure(UWorld* World, ETravelFailure::Type FailureType, const FString& ErrorString);

private:
	friend class FSessionRetryTest;

	void ReleaseSessionCallbacks();
	bool ExpireSessionRequest(float DeltaSeconds);
	bool UpdateDisconnectNotice(float DeltaSeconds);
	void DismissDisconnectNotice();
	void QueueDisconnectNotice(const FString& Message);
	FTSTicker::FDelegateHandle RequestDeadline;
	FTSTicker::FDelegateHandle NoticeTicker;
	FString PendingDisconnectNotice;
	bool bNoticeRequiresMenu = true;
	double NoticeDeadline = 0.0;
	TSharedPtr<SWidget> DisconnectNotice;
	TWeakObjectPtr<UGameViewportClient> NoticeViewport;

	FHostSessionRequest PendingHostRequest;
	FSessionSearchRequest LastSearchRequest;
	FString PendingJoinStableId;
	// An invite can arrive while the game is starting or another session request is finishing.
	TOptional<FOnlineSessionSearchResult> PendingInvite;
	double InviteDeadline = 0.0;
	FTSTicker::FDelegateHandle InviteTicker;
	bool bAnsweringInvite = false;

	EDeferredSessionAction DeferredAction = EDeferredSessionAction::None;

	TArray<FSessionBrowserEntry> CachedBrowserEntries;

	TMap<FString, FOnlineSessionSearchResult> CachedSearchResultsById;
	TMap<FString, double> SearchResultFoundAtById;

	// Steam cannot cancel an in-flight lobby query. Drain it before starting another.
	TSharedPtr<FOnlineSessionSearch> BackendSearch;
	TSharedPtr<FOnlineSessionSearch> RequestedSearch;
	EPSessionFlowState StateBeforeSearch = EPSessionFlowState::Idle;
	TOptional<EPSessionFlowState> DestinationToPublish;
	TOptional<EPSessionFlowState> PublishedDestination;
	FDelegateHandle UpdateSessionCompleteHandle;
	FTSTicker::FDelegateHandle PublicationRetry;
	FTSTicker::FDelegateHandle PublicationDeadline;
	int32 PublicationFailures = 0;
	bool bPublicationFailed = false;
	FString RestoredElection;

	FDelegateHandle CreateSessionCompleteHandle;
	FDelegateHandle FindSessionsCompleteHandle;
	FDelegateHandle JoinSessionCompleteHandle;
	FDelegateHandle DestroySessionCompleteHandle;
};
