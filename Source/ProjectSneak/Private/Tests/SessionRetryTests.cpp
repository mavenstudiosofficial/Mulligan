#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "IpNetDriver.h"
#include "Misc/AutomationTest.h"
#include "Migration/HostMigrationSubsystem.h"
#include <Online/OnlineSessionNames.h>
#include "OnlineSubsystem.h"
#include "OnlineSubsystemUtils.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSessionRetryTest,
	"MulliganKeep.Sessions.FailedTravelAllowsRetry",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FSessionRetryTest::RunTest(const FString& Parameters)
{
	UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	UPSGameInstance_AdvSessions* Instance = World ? World->GetGameInstance<UPSGameInstance_AdvSessions>() : nullptr;
	if (!TestNotNull(TEXT("The project game instance is available"), Instance))
	{
		return false;
	}

	FWorldContext* Context = Instance->GetWorldContext();
	if (!TestNotNull(TEXT("The game instance has a world context"), Context)
		|| !TestTrue(TEXT("The test starts in the standalone menu"), World->GetNetMode() == NM_Standalone && !Context->PendingNetGame))
	{
		return false;
	}

	TGuardValue<EPSessionFlowState> FlowState(Instance->SessionFlowState, EPSessionFlowState::Traveling);
	TGuardValue<EPSessionFlowError> LastError(Instance->LastSessionError, EPSessionFlowError::None);
	TGuardValue<FString> LastErrorMessage(Instance->LastSessionErrorMessage, FString());
	TGuardValue<FString> TravelURL(Context->TravelURL, Context->TravelURL);
	TGuardValue<uint8> TravelType(Context->TravelType, Context->TravelType);
	TGuardValue<FURL> LastURL(Context->LastURL, Context->LastURL);

	UPendingNetGame* PendingNetGame = NewObject<UPendingNetGame>(Instance);
	// A test-only driver name prevents the engine from tearing down a real connection.
	UIpNetDriver* TestDriver = NewObject<UIpNetDriver>(PendingNetGame);
	TestDriver->NetDriverName = TEXT("SessionRetryTestDriver");
	PendingNetGame->NetDriver = TestDriver;

	// These are the engine's warnings for the failures deliberately injected below.
	AddExpectedMessagePlain(TEXT("Network Failure: SessionRetryTestDriver[PendingConnectionFailure]: Synthetic unrelated lobby connection failure"), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("Travel failed, type: ETravelFailure::LoadMapFailure, reason: \"Synthetic lobby map failure\""), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("Travel Failure: [LoadMapFailure]: Synthetic lobby map failure"), ELogVerbosity::Warning);
	AddExpectedError(TEXT("ErrorString = Synthetic unrelated lobby connection failure"), EAutomationExpectedErrorFlags::Contains, 1);
	GEngine->BroadcastNetworkFailure(nullptr, PendingNetGame->NetDriver, ENetworkFailure::PendingConnectionFailure,
		TEXT("Synthetic unrelated lobby connection failure"));
	TestTrue(TEXT("An unrelated connection failure leaves this lobby attempt in progress"), Instance->IsSessionFlowBusy());
	TestTrue(TEXT("An unrelated failure leaves the current error clear"), Instance->GetLastSessionError() == EPSessionFlowError::None);

	{
		TGuardValue<TObjectPtr<UPendingNetGame>> PendingGame(Context->PendingNetGame, PendingNetGame);
		AddExpectedError(TEXT("ErrorString = Synthetic pending lobby connection failure"), EAutomationExpectedErrorFlags::Contains, 1);
		GEngine->BroadcastNetworkFailure(nullptr, PendingNetGame->NetDriver, ENetworkFailure::PendingConnectionFailure,
			TEXT("Synthetic pending lobby connection failure"));
	}

	TestFalse(TEXT("Retry is available after this game's pending connection fails"), Instance->IsSessionFlowBusy());
	TestTrue(TEXT("The pending connection failure surfaces a network error"), Instance->GetLastSessionError() == EPSessionFlowError::NetworkFailure);
	TestEqual(TEXT("The connection failure preserves the engine reason"), Instance->GetLastSessionErrorMessage(), FString(TEXT("Synthetic pending lobby connection failure")));

	Instance->SessionFlowState = EPSessionFlowState::Traveling;
	GEngine->BroadcastTravelFailure(World, ETravelFailure::LoadMapFailure, TEXT("Synthetic lobby map failure"));
	TestFalse(TEXT("Retry is available after the lobby map fails to load"), Instance->IsSessionFlowBusy());
	TestTrue(TEXT("The map failure surfaces a travel error"), Instance->GetLastSessionError() == EPSessionFlowError::TravelFailure);

	IOnlineSubsystem* Subsystem = Online::GetSubsystem(World);
	if (!Subsystem || Subsystem->GetSubsystemName() != FName(TEXT("NULL")))
	{
		AddInfo(TEXT("Named session cleanup coverage requires the NULL online subsystem (-nosteam)."));
		return true;
	}

	const IOnlineSessionPtr Sessions = Subsystem->GetSessionInterface();
	const FName SessionName(TEXT("GameSession"));
	if (!TestTrue(TEXT("The NULL session interface is available"), Sessions.IsValid())
		|| !TestNull(TEXT("The test starts without an existing game session"), Sessions->GetNamedSession(SessionName)))
	{
		return false;
	}

	FOnlineSessionSettings Settings;
	Settings.NumPublicConnections = 4;
	Settings.bShouldAdvertise = false;
	Settings.bAllowJoinViaPresence = true;
	Settings.bAllowJoinInProgress = true;
	Settings.bAllowInvites = false;
	Settings.Set(FName(TEXT("BUILD")), 23, EOnlineDataAdvertisementType::ViaOnlineService);
	Settings.Set(FName(TEXT("MODE")), FString(TEXT("Private")), EOnlineDataAdvertisementType::ViaOnlineService);
	Settings.Set(FName(TEXT("MAP_PATH")), FString(TEXT("/Game/Maps/TestLobby")), EOnlineDataAdvertisementType::ViaOnlineService);
	if (!TestTrue(TEXT("A test session can be created"), Sessions->CreateSession(0, SessionName, Settings)))
	{
		return false;
	}

	Instance->SessionFlowState = EPSessionFlowState::InLobby;
	const FString CandidateId(TEXT("MulliganKeep.Test.OtherLobby"));
	const FNamedOnlineSession* OriginalSession = Sessions->GetNamedSession(SessionName);
	if (!TestNotNull(TEXT("The original lobby exists"), OriginalSession))
	{
		return false;
	}
	int32 Build = 0;
	int32 Capacity = 0;
	FString Mode;
	bool bInvites = true;
	TestFalse(TEXT("A hidden room cannot be promoted to a public replacement"),
		Instance->ReadRecoverySettings(Build, Capacity, Mode, bInvites));
	const FOnlineSession OriginalSettings = *OriginalSession;
	auto CheckRejected = [&](const FString& Id, EPSessionFlowError Expected)
	{
		TestFalse(TEXT("The replacement request is rejected"), Instance->RequestJoinSessionById(Id));
		TestTrue(TEXT("The rejection reports the expected reason"), Instance->LastSessionError == Expected);
		TestTrue(TEXT("The original named lobby is preserved"), Sessions->GetNamedSession(SessionName) == OriginalSession);
		TestTrue(TEXT("The player remains in the original lobby"), Instance->SessionFlowState == EPSessionFlowState::InLobby);
	};
	CheckRejected(OriginalSession->GetSessionIdStr(), EPSessionFlowError::JoinRejected);
	CheckRejected(CandidateId, EPSessionFlowError::ResultNotFound);
	{
		TGuardValue<TArray<FSessionBrowserEntry>> Entries(Instance->CachedBrowserEntries, TArray<FSessionBrowserEntry>());
		TGuardValue<TMap<FString, FOnlineSessionSearchResult>> Results(Instance->CachedSearchResultsById, TMap<FString, FOnlineSessionSearchResult>());
		TGuardValue<TMap<FString, double>> Ages(Instance->SearchResultFoundAtById, TMap<FString, double>());
		TGuardValue<float> MaxAge(Instance->LastSearchRequest.MaxEntryAgeSeconds, 10.0f);
		FSessionBrowserEntry& Entry = Instance->CachedBrowserEntries.AddDefaulted_GetRef();
		Entry.StableId = CandidateId;
		Entry.bIsSameBuild = true;
		Entry.bIsJoinable = true;
		FOnlineSessionSearchResult& Result = Instance->CachedSearchResultsById.Add(CandidateId);
		Result.Session = OriginalSettings;
		Result.Session.NumOpenPublicConnections = 1;
		double& FoundAt = Instance->SearchResultFoundAtById.Add(CandidateId, FPlatformTime::Seconds() - 20.0);
		CheckRejected(CandidateId, EPSessionFlowError::ResultStale);
		FoundAt = FPlatformTime::Seconds();
		Entry.bIsSameBuild = false;
		CheckRejected(CandidateId, EPSessionFlowError::BuildMismatch);
		Entry.bIsSameBuild = true;
		Result.Session.NumOpenPublicConnections = 0;
		CheckRejected(CandidateId, EPSessionFlowError::JoinRejected);
		Result.Session.NumOpenPublicConnections = 1;
		TestNotNull(TEXT("A fresh compatible result passes replacement preflight"), Instance->GetJoinableResult(CandidateId));
		FoundAt -= 20.0;
		TestFalse(TEXT("The deferred join rechecks expiry before contacting the service"), Instance->StartJoinSessionById(CandidateId));
		TestTrue(TEXT("The second check reports expiry"), Instance->LastSessionError == EPSessionFlowError::ResultStale);
	}

	if (Sessions->GetNamedSession(SessionName) != OriginalSession)
	{
		return false;
	}
	{
		// Steam invites use the same checks as the room list, and only this flow answers them.
		TGuardValue<TArray<FSessionBrowserEntry>> Entries(Instance->CachedBrowserEntries, TArray<FSessionBrowserEntry>());
		TGuardValue<TMap<FString, FOnlineSessionSearchResult>> Results(Instance->CachedSearchResultsById, TMap<FString, FOnlineSessionSearchResult>());
		TGuardValue<TMap<FString, double>> Ages(Instance->SearchResultFoundAtById, TMap<FString, double>());
		TGuardValue<int32> RequiredBuild(Instance->LastSearchRequest.RequiredBuildId, 24);
		FOnlineSessionSearchResult Invite;
		Invite.Session = OriginalSettings;
		Invite.Session.NumOpenPublicConnections = 1;
		auto Accept = [&](bool bSuccess) { Sessions->TriggerOnSessionUserInviteAcceptedDelegates(bSuccess, 0, OriginalSettings.OwningUserId, Invite); };

		Instance->ClearSessionError();
		Accept(true);
		TestTrue(TEXT("An invite to the current room is refused by the native flow"),
			Instance->LastSessionError == EPSessionFlowError::JoinRejected && Instance->CachedBrowserEntries.Num() == 1);
		TestTrue(TEXT("The room survives, so no other handler joined or travelled"),
			Sessions->GetNamedSession(SessionName) == OriginalSession && Instance->SessionFlowState == EPSessionFlowState::InLobby);
		TestTrue(TEXT("A refused invite tells the player why"), !Instance->PendingDisconnectNotice.IsEmpty() && !Instance->bAnsweringInvite);

		// From another room the same result reaches the build and capacity checks.
		FSessionBrowserEntry Entry = Instance->MakeBrowserEntry(Invite);
		TestFalse(TEXT("An invite from another build is recognized"), Entry.bIsSameBuild);
		Instance->LastSearchRequest.RequiredBuildId = 23;
		Entry = Instance->MakeBrowserEntry(Invite);
		TestTrue(TEXT("An invite from this build is accepted"), Entry.bIsSameBuild && Entry.bIsJoinable);

		Instance->DismissDisconnectNotice();
		Instance->ClearSessionError();
		Instance->SessionFlowState = EPSessionFlowState::Finding;
		Accept(true);
		TestTrue(TEXT("An invite waits while another request is finishing"),
			Instance->PendingInvite.IsSet() && Instance->InviteTicker.IsValid() && Instance->LastSessionError == EPSessionFlowError::None);
		Instance->SessionFlowState = EPSessionFlowState::InLobby;
		FTSTicker::RemoveTicker(Instance->InviteTicker);
		TestFalse(TEXT("The waiting invite is answered once"), Instance->AnswerPendingInvite(0.f));
		TestTrue(TEXT("Nothing is left waiting"), !Instance->PendingInvite.IsSet() && !Instance->InviteTicker.IsValid()
			&& Instance->LastSessionError == EPSessionFlowError::JoinRejected);

		Instance->DismissDisconnectNotice();
		Accept(false);
		TestTrue(TEXT("A failed invite shows a message and leaves the room alone"),
			!Instance->PendingDisconnectNotice.IsEmpty() && Sessions->GetNamedSession(SessionName) == OriginalSession);
		Instance->DismissDisconnectNotice();
		Instance->ClearSessionError();
	}
	World->SetNetDriver(TestDriver);
	Instance->SessionFlowState = EPSessionFlowState::Traveling;
	Instance->LoadComplete(0.0f, TEXT("/Game/Maps/TestDungeon"));
	TestTrue(TEXT("Joining the active dungeon settles in the match state"), Instance->SessionFlowState == EPSessionFlowState::InMatch);
	FString PublishedPhase;
	OriginalSession->SessionSettings.Get(FName(TEXT("STATE")), PublishedPhase);
	TestEqual(TEXT("A host advertises its match after dungeon travel"), PublishedPhase, FString(TEXT("Match")));
	Instance->LoadComplete(0.0f, TEXT("/Game/Maps/TestLobby"));
	TestTrue(TEXT("Loading the advertised lobby map settles in the lobby state"), Instance->SessionFlowState == EPSessionFlowState::InLobby);
	OriginalSession->SessionSettings.Get(FName(TEXT("STATE")), PublishedPhase);
	TestEqual(TEXT("The returning host advertises a lobby again"), PublishedPhase, FString(TEXT("Lobby")));
	Instance->HandlePostLoadMap(World);
	OriginalSession->SessionSettings.Get(FName(TEXT("STATE")), PublishedPhase);
	TestEqual(TEXT("The seamless destination callback publishes its actual non-lobby map"), PublishedPhase, FString(TEXT("Match")));
	Instance->LoadComplete(0.0f, TEXT("/Game/Maps/TestLobby"));
	Instance->PublishRecoveredRoom(TEXT("SyntheticElection"), true);
	TestTrue(TEXT("Publication must confirm this election"), Instance->IsRecoveredRoomPublished(TEXT("SyntheticElection")));
	TestFalse(TEXT("A different election cannot reuse confirmation"), Instance->IsRecoveredRoomPublished(TEXT("OldElection")));
	FString Label;
	OriginalSession->SessionSettings.Get(SETTING_MAPNAME, Label);
	TestEqual(TEXT("The recovered dungeon has its own map label"), Label, FString(TEXT("Dungeon")));
	Instance->NotifyEnteredLobby();
	OriginalSession->SessionSettings.Get(SETTING_MAPNAME, Label);
	TestEqual(TEXT("The recovered lobby replaces the dungeon map label"), Label, FString(TEXT("Lobby")));
	TestTrue(TEXT("Public recovery preserves the original build, capacity and invite restriction"),
		Instance->ReadRecoverySettings(Build, Capacity, Mode, bInvites) && Build == 23 && Capacity == 4 && !bInvites);
	Instance->HandleDestinationPublished(SessionName, false, EPSessionFlowState::InLobby);
	TestFalse(TEXT("Failed publication revokes readiness"), Instance->IsRecoveredRoomPublished(TEXT("SyntheticElection")));
	TestTrue(TEXT("A failed write schedules a retry"), Instance->PublicationRetry.IsValid());
	FTSTicker::RemoveTicker(Instance->PublicationRetry);
	Instance->PublicationRetry.Reset();
	Instance->ExpirePublication(0.f, EPSessionFlowState::InLobby);
	TestTrue(TEXT("A missing callback ends publication without a false success"),
		Instance->bPublicationFailed && !Instance->PublicationRetry.IsValid() && !Instance->IsRecoveredRoomPublished(TEXT("SyntheticElection")));
	Instance->ResetDestinationPublication();
	if (auto* Migration = Instance->GetSubsystem<UHostMigrationSubsystem>())
	{
		Migration->Phase = UHostMigrationSubsystem::EPhase::Joining;
		Migration->Plan.Election = FGuid::NewGuid();
		Instance->CancelAutomaticRecovery();
		TestTrue(TEXT("Manual travel cancels the stale automatic join"),
			!Migration->IsRecovering() && !Migration->Plan.Election.IsValid());
	}
	AddExpectedError(TEXT("ErrorString = Synthetic listen-server peer timeout"), EAutomationExpectedErrorFlags::Contains, 1);
	GEngine->BroadcastNetworkFailure(World, TestDriver, ENetworkFailure::ConnectionTimeout, TEXT("Synthetic listen-server peer timeout"));
	World->SetNetDriver(nullptr);
	TestTrue(TEXT("A peer timeout leaves the listen host in the lobby"), Instance->SessionFlowState == EPSessionFlowState::InLobby);
	TestNotNull(TEXT("A peer timeout leaves the host session available"), Sessions->GetNamedSession(SessionName));

	// The OSS find delegate is shared and can complete after the menu or a disconnect.
	const auto LeaveDuringSearch = MakeShared<FOnlineSessionSearch>();
	LeaveDuringSearch->SearchState = EOnlineAsyncTaskState::InProgress;
	Instance->BackendSearch = LeaveDuringSearch;
	Instance->RequestedSearch = LeaveDuringSearch;
	Instance->StateBeforeSearch = EPSessionFlowState::InLobby;
	Instance->SessionFlowState = EPSessionFlowState::Finding;
	Instance->HandleFindSessionsComplete(true);
	TestTrue(TEXT("An unrelated completion leaves our in-progress refresh alone"),
		Instance->SessionFlowState == EPSessionFlowState::Finding && Instance->RequestedSearch == LeaveDuringSearch);

	Instance->NotifyReturnedToMenu();
	TestTrue(TEXT("The menu immediately allows another action"), Instance->SessionFlowState == EPSessionFlowState::Idle);
	TestTrue(TEXT("A new menu refresh can wait for the abandoned query"), Instance->RequestRefreshSessions(FSessionSearchRequest{}));
	TestTrue(TEXT("The new refresh has independent settings and results"),
		Instance->RequestedSearch.IsValid() && Instance->RequestedSearch != LeaveDuringSearch && Instance->BackendSearch == LeaveDuringSearch);
	Instance->NotifyReturnedToMenu();
	LeaveDuringSearch->SearchState = EOnlineAsyncTaskState::Done;
	Instance->HandleFindSessionsComplete(true);
	TestTrue(TEXT("The old refresh cannot send the title screen back into the lobby"),
		Instance->SessionFlowState == EPSessionFlowState::Idle && !Instance->BackendSearch && !Instance->RequestedSearch);

	const auto DisconnectDuringSearch = MakeShared<FOnlineSessionSearch>();
	DisconnectDuringSearch->SearchState = EOnlineAsyncTaskState::InProgress;
	Instance->BackendSearch = DisconnectDuringSearch;
	Instance->RequestedSearch = DisconnectDuringSearch;
	Instance->StateBeforeSearch = EPSessionFlowState::InLobby;
	Instance->SessionFlowState = EPSessionFlowState::Finding;
	{
		TGuardValue<TObjectPtr<UPendingNetGame>> PendingGame(Context->PendingNetGame, PendingNetGame);
		AddExpectedError(TEXT("ErrorString = Synthetic named lobby connection failure"), EAutomationExpectedErrorFlags::Contains, 1);
		GEngine->BroadcastNetworkFailure(nullptr, TestDriver, ENetworkFailure::PendingConnectionFailure,
			TEXT("Synthetic named lobby connection failure"));
	}

	DisconnectDuringSearch->SearchState = EOnlineAsyncTaskState::Done;
	Instance->HandleFindSessionsComplete(true);
	TestTrue(TEXT("The late refresh preserves the disconnect state and its player-facing error"),
		Instance->SessionFlowState == EPSessionFlowState::Idle && Instance->GetLastSessionError() == EPSessionFlowError::NetworkFailure);
	TestNull(TEXT("A failed connection leaves the stale named session"), Sessions->GetNamedSession(SessionName));
	TestFalse(TEXT("Retry is available after the stale session is removed"), Instance->IsSessionFlowBusy());
	TestEqual(TEXT("Session cleanup retains the original failure reason"), Instance->GetLastSessionErrorMessage(), FString(TEXT("Synthetic named lobby connection failure")));
	if (Sessions->GetNamedSession(SessionName))
	{
		Sessions->DestroySession(SessionName);
	}
	// Simulate a lost provider callback without waiting on a wall clock.
	for (EPSessionFlowState Operation : {EPSessionFlowState::Creating, EPSessionFlowState::Joining,
		EPSessionFlowState::Destroying, EPSessionFlowState::Finding})
	{
		Instance->StateBeforeSearch = EPSessionFlowState::Idle;
		Instance->SetFlowState(Operation);
		TestTrue(TEXT("Provider operation arms a deadline"), Instance->RequestDeadline.IsValid());
		FTSTicker::GetCoreTicker().RemoveTicker(Instance->RequestDeadline);
		Instance->ExpireSessionRequest(0.f);
		TestFalse(TEXT("A missing provider callback permits retry"), Instance->IsSessionFlowBusy());
		TestFalse(TEXT("The deadline only fires once"), Instance->RequestDeadline.IsValid());
		TestTrue(TEXT("Timeout has player feedback"), !Instance->LastSessionErrorMessage.IsEmpty());
	}
	Instance->ClearSessionError();
	return true;
}

#endif
