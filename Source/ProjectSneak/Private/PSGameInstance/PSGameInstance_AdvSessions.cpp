#include "PSGameInstance/PSGameInstance_AdvSessions.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Migration/HostMigrationSubsystem.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetDriver.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "PlayerOptionSettings.h"
#include "UObject/UObjectGlobals.h"
#include <Online/OnlineSessionNames.h>

namespace PSSessionKeys
{
	static const FName SessionName(TEXT("GameSession"));

	static const FName KeyBuild(TEXT("BUILD"));
	static const FName KeySessionCode(TEXT("SESSION_CODE"));
	static const FName KeyRecovery(TEXT("RECOVERY_ID"));
	static const FName KeyHostName(TEXT("HOST_NAME"));
	static const FName KeyMode(TEXT("MODE"));
	static const FName KeyState(TEXT("STATE"));
	static const FName KeyMapPath(TEXT("MAP_PATH"));
}

namespace
{
	static IOnlineSubsystem* GetPSSessionSubsystem(const UObject* WorldContextObject, const FName& SubsystemName = NAME_None)
	{
		const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
		return Online::GetSubsystem(World, SubsystemName);
	}

	static FString GetOSSName(IOnlineSubsystem* OSS)
	{
		return OSS ? OSS->GetSubsystemName().ToString() : TEXT("NULL");
	}

	static FString GetOSSAppId(IOnlineSubsystem* OSS)
	{
		return OSS ? OSS->GetAppId() : TEXT("NONE");
	}

	static FString GetNetDriverName(const UObject* WorldContextObject)
	{
		const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
		const UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
		return NetDriver ? NetDriver->GetClass()->GetPathName() : TEXT("None");
	}

	static void LogPSSessionDiagnostics(const UObject* WorldContextObject, const TCHAR* Context)
	{
		IOnlineSubsystem* DefaultOSS = GetPSSessionSubsystem(WorldContextObject);
		IOnlineSubsystem* SteamOSS = GetPSSessionSubsystem(WorldContextObject, FName(TEXT("Steam")));
		const IOnlineSessionPtr SessionInterface = DefaultOSS ? DefaultOSS->GetSessionInterface() : nullptr;

		UE_LOG(LogTemp, Log,
			TEXT("[PSSessions] OSS diagnostics (%s): Default=%s AppId=%s SessionInterface=%d Steam=%s SteamAppId=%s NetDriver=%s"),
			Context,
			*GetOSSName(DefaultOSS),
			*GetOSSAppId(DefaultOSS),
			SessionInterface.IsValid() ? 1 : 0,
			*GetOSSName(SteamOSS),
			*GetOSSAppId(SteamOSS),
			*GetNetDriverName(WorldContextObject));
	}
}

void UPSGameInstance_AdvSessions::Init()
{
	if (!IsDedicatedServerInstance() && !IsRunningCommandlet())
	{
		// The Blueprint ReceiveInit can post menu music inside Super::Init().
		UPSOptionsSave::LoadOptions(0).ApplyAudioVolumes();
	}

	if (GEngine)
	{
		GEngine->OnNetworkFailure().AddUObject(this, &UPSGameInstance_AdvSessions::HandleNetworkFailure);
		GEngine->OnTravelFailure().AddUObject(this, &UPSGameInstance_AdvSessions::HandleTravelFailure);
	}
	FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &ThisClass::HandlePostLoadMap);

	Super::Init();

	// The plugin and the Blueprint event each join on their own and skip this flow's checks and errors.
	if (IOnlineSubsystem* OSS = GetPSSessionSubsystem(this))
	{
		if (const IOnlineSessionPtr Sessions = OSS->GetSessionInterface())
		{
			Sessions->ClearOnSessionUserInviteAcceptedDelegates(this);
			Sessions->AddOnSessionUserInviteAcceptedDelegate_Handle(
				FOnSessionUserInviteAcceptedDelegate::CreateUObject(this, &ThisClass::HandleInviteAccepted));
		}
	}

	LogPSSessionDiagnostics(this, TEXT("Init"));
}

void UPSGameInstance_AdvSessions::Shutdown()
{
	FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
	FTSTicker::GetCoreTicker().RemoveTicker(RequestDeadline);
	FTSTicker::GetCoreTicker().RemoveTicker(NoticeTicker);
	FTSTicker::RemoveTicker(InviteTicker);
	PendingInvite.Reset();
	DismissDisconnectNotice();
	ReleaseSessionCallbacks();
	if (IOnlineSubsystem* OSS = GetPSSessionSubsystem(this))
	{
		if (const IOnlineSessionPtr Sessions = OSS->GetSessionInterface())
		{
			Sessions->ClearOnSessionUserInviteAcceptedDelegates(this);
		}
	}
	ResetDestinationPublication();
	if (GEngine)
	{
		GEngine->OnNetworkFailure().RemoveAll(this);
		GEngine->OnTravelFailure().RemoveAll(this);
	}

	Super::Shutdown();
}

void UPSGameInstance_AdvSessions::LoadComplete(const float LoadTime, const FString& MapName)
{
	Super::LoadComplete(LoadTime, MapName);
	UpdateDestinationState(GetWorld(), MapName);
}

void UPSGameInstance_AdvSessions::HandlePostLoadMap(UWorld* World)
{
	// Seamless travel calls this for the final destination after BeginPlay.
	if (World && World->GetGameInstance() == this)
	{
		UpdateDestinationState(World, World->GetOutermost()->GetName());
	}
}

void UPSGameInstance_AdvSessions::UpdateDestinationState(UWorld* World, const FString& MapName)
{
	if (!IsTrackingSessionTravel() || !World || !World->GetNetDriver())
	{
		return;
	}

	FString LobbyMapName;
	if (IOnlineSubsystem* OSS = GetPSSessionSubsystem(this))
	{
		if (IOnlineSessionPtr Sessions = OSS->GetSessionInterface())
		{
			if (const FNamedOnlineSession* Session = Sessions->GetNamedSession(PSSessionKeys::SessionName))
			{
				Session->SessionSettings.Get(PSSessionKeys::KeyMapPath, LobbyMapName);
			}
		}
	}

	if (!LobbyMapName.IsEmpty() && !FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(LobbyMapName)).Equals(
		FPackageName::GetShortName(UWorld::RemovePIEPrefix(MapName)), ESearchCase::IgnoreCase))
	{
		NotifyEnteredMatch();
	}
	else
	{
		NotifyEnteredLobby();
	}
}

void UPSGameInstance_AdvSessions::SetPlayerSettings(int32 PlayerId, const FPlayerSetting& Settings)
{
	PlayerSettingsById.Add(PlayerId, Settings);
}

bool UPSGameInstance_AdvSessions::GetPlayerSettings(int32 PlayerId, FPlayerSetting& OutSettings) const
{
	if (const FPlayerSetting* Found = PlayerSettingsById.Find(PlayerId))
	{
		OutSettings = *Found;
		return true;
	}

	return false;
}

bool UPSGameInstance_AdvSessions::IsSessionFlowBusy() const
{
	switch (SessionFlowState)
	{
	case EPSessionFlowState::Finding:
	case EPSessionFlowState::Creating:
	case EPSessionFlowState::Joining:
	case EPSessionFlowState::Destroying:
	case EPSessionFlowState::Traveling:
		return true;
	default:
		return false;
	}
}

const FNamedOnlineSession* UPSGameInstance_AdvSessions::GetExistingNamedSession() const
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	const IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
	return Sessions ? Sessions->GetNamedSession(PSSessionKeys::SessionName) : nullptr;
}

void UPSGameInstance_AdvSessions::SetFlowState(EPSessionFlowState NewState)
{
	if (SessionFlowState == NewState)
	{
		return;
	}

	const EPSessionFlowState OldState = SessionFlowState;
	SessionFlowState = NewState;
	if (NewState == EPSessionFlowState::Traveling)
	{
		bAnsweringInvite = false;
	}
	FTSTicker::GetCoreTicker().RemoveTicker(RequestDeadline);
	RequestDeadline.Reset();
	// Travel has its own network timeouts. This deadline covers missing online callbacks.
	if (IsSessionFlowBusy() && NewState != EPSessionFlowState::Traveling)
	{
		RequestDeadline = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::ExpireSessionRequest), 30.f);
	}
	OnSessionFlowStateChanged.Broadcast(OldState, NewState);
}

void UPSGameInstance_AdvSessions::ClearSessionError()
{
	LastSessionError = EPSessionFlowError::None;
	LastSessionErrorMessage.Empty();
}

void UPSGameInstance_AdvSessions::RaiseSessionError(EPSessionFlowError Error, const FString& Message)
{
	LastSessionError = Error;
	LastSessionErrorMessage = Message;
	OnSessionErrorRaised.Broadcast(Error, Message);
	if (bAnsweringInvite)
	{
		ShowInviteFailure(Message);
	}
}

void UPSGameInstance_AdvSessions::HandleInviteAccepted(const bool bWasSuccessful, const int32, FUniqueNetIdPtr, const FOnlineSessionSearchResult& InviteResult)
{
	if (!bWasSuccessful || !InviteResult.IsValid())
	{
		ShowInviteFailure(TEXT("This invite is no longer available."));
		return;
	}
	// The newest invite wins.
	PendingInvite = InviteResult;
	InviteDeadline = FPlatformTime::Seconds() + 60.0;
	if (AnswerPendingInvite(0.f) && !InviteTicker.IsValid())
	{
		InviteTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::AnswerPendingInvite), 0.25f);
	}
}

bool UPSGameInstance_AdvSessions::AnswerPendingInvite(float)
{
	if (PendingInvite.IsSet() && FPlatformTime::Seconds() >= InviteDeadline)
	{
		PendingInvite.Reset();
		ShowInviteFailure(TEXT("Could not join from the invite. Please try again."));
	}
	if (PendingInvite.IsSet() && (IsSessionFlowBusy() || !GetFirstLocalPlayerController()))
	{
		return true;
	}

	InviteTicker.Reset();
	if (PendingInvite.IsSet())
	{
		const FOnlineSessionSearchResult Invite = MoveTemp(PendingInvite.GetValue());
		PendingInvite.Reset();
		const FSessionBrowserEntry Entry = MakeBrowserEntry(Invite);
		CacheBrowserEntry(Entry, Invite);
		bAnsweringInvite = true;
		BeginJoinRequest(Entry.StableId, false);
	}
	return false;
}

void UPSGameInstance_AdvSessions::ShowInviteFailure(const FString& Message)
{
	bAnsweringInvite = false;
	if (GetWorld() && UGameplayStatics::GetCurrentLevelName(this) == TEXT("Lvl_StartUpMenu"))
	{
		QueueDisconnectNotice(Message);
	}
	else
	{
		ShowSessionNotice(Message);
	}
}

FString UPSGameInstance_AdvSessions::GenerateSessionCode() const
{
	static const FString Alphabet = TEXT("ABCDEFGHJKLMNPQRSTUVWXYZ23456789");
	FString Out;

	for (int32 i = 0; i < 5; ++i)
	{
		const int32 Index = FMath::RandRange(0, Alphabet.Len() - 1);
		Out.AppendChar(Alphabet[Index]);
	}

	return Out;
}

FString UPSGameInstance_AdvSessions::GetLocalHostName() const
{
	if (APlayerController* PC = GetFirstLocalPlayerController())
	{
		if (APlayerState* PS = PC->PlayerState)
		{
			const FString Name = PS->GetPlayerName();
			if (!Name.IsEmpty())
			{
				return Name;
			}
		}
	}

	if (const ULocalPlayer* LP = GetFirstGamePlayer())
	{
		const FString Nick = LP->GetNickname();
		if (!Nick.IsEmpty())
		{
			return Nick;
		}
	}

	return TEXT("Host");
}

bool UPSGameInstance_AdvSessions::IsSearchResultFresh(const FString& StableId) const
{
	const double* FoundAt = SearchResultFoundAtById.Find(StableId);
	if (!FoundAt)
	{
		return false;
	}

	const double Now = FPlatformTime::Seconds();
	return (Now - *FoundAt) <= static_cast<double>(LastSearchRequest.MaxEntryAgeSeconds);
}

bool UPSGameInstance_AdvSessions::ReadRecoverySettings(int32& BuildId, int32& Capacity, FString& Mode, bool& bAllowInvites) const
{
	const FNamedOnlineSession* Room = GetExistingNamedSession();
	if (!Room || !Room->SessionInfo.IsValid())
	{
		return false;
	}
	const FOnlineSessionSettings& Settings = Room->SessionSettings;
	// Recovery discovery requires a public room. Never broaden access to a restricted or unknown room.
	if (!Settings.bShouldAdvertise || !Settings.bAllowJoinViaPresence || Settings.bAllowJoinViaPresenceFriendsOnly
		|| !Settings.bAllowJoinInProgress || Settings.NumPrivateConnections != 0
		|| Settings.NumPublicConnections < 1 || Settings.NumPublicConnections > 4
		|| !Settings.Get(PSSessionKeys::KeyBuild, BuildId) || !Settings.Get(PSSessionKeys::KeyMode, Mode))
	{
		return false;
	}
	Capacity = Settings.NumPublicConnections;
	bAllowInvites = Settings.bAllowInvites;
	return true;
}

bool UPSGameInstance_AdvSessions::IsRestoredRoom(const FString& Id, const FString& Owner, const FString& Election) const
{
	const FOnlineSessionSearchResult* Result = CachedSearchResultsById.Find(Id);
	FString RoomElection;
	return Result && Result->Session.OwningUserId.IsValid()
		&& Result->Session.OwningUserId->ToString() == Owner
		&& Result->Session.SessionSettings.Get(PSSessionKeys::KeyRecovery, RoomElection)
		&& RoomElection == Election;
}

bool UPSGameInstance_AdvSessions::RequestRefreshSessions(const FSessionSearchRequest& Request)
{
	return RequestRoomSearch(Request, FString());
}

bool UPSGameInstance_AdvSessions::RequestRoomSearch(const FSessionSearchRequest& Request, const FString& Election)
{
	if (IsSessionFlowBusy())
	{
		RaiseSessionError(EPSessionFlowError::Busy, TEXT("Session system is busy."));
		return false;
	}

	ClearSessionError();
	LastSearchRequest = Request;
	CachedBrowserEntries.Reset();
	CachedSearchResultsById.Reset();
	SearchResultFoundAtById.Reset();

	const TSharedRef<FOnlineSessionSearch> Search = MakeShared<FOnlineSessionSearch>();
	Search->bIsLanQuery = Request.bIsLAN;
	Search->MaxSearchResults = Request.MaxResults;
	if (!Election.IsEmpty())
	{
		Search->QuerySettings.Set(PSSessionKeys::KeyRecovery, Election, EOnlineComparisonOp::Equals);
	}
	if (Request.bUsePresence)
	{
		Search->QuerySettings.Set(SEARCH_LOBBIES, true, EOnlineComparisonOp::Equals);
	}

	RequestedSearch = Search;
	StateBeforeSearch = SessionFlowState;
	SetFlowState(EPSessionFlowState::Finding);
	// A state-change listener may have left the browser. A previous search can still be draining.
	return RequestedSearch == Search && (BackendSearch.IsValid() || StartFindSessions());
}

void UPSGameInstance_AdvSessions::CancelAutomaticRecovery()
{
	if (UHostMigrationSubsystem* Migration = GetSubsystem<UHostMigrationSubsystem>(); Migration && Migration->IsRecovering())
	{
		Migration->CancelRecovery();
	}
}

bool UPSGameInstance_AdvSessions::RequestHostSession(const FHostSessionRequest& Request)
{
	return BeginHostRequest(Request, false);
}

bool UPSGameInstance_AdvSessions::BeginHostRequest(const FHostSessionRequest& Request, bool bRecovery)
{
	if (IsSessionFlowBusy())
	{
		RaiseSessionError(EPSessionFlowError::Busy, TEXT("Session system is busy."));
		return false;
	}

	if (Request.LobbyMapName.IsEmpty())
	{
		RaiseSessionError(EPSessionFlowError::InvalidRequest, TEXT("LobbyMapName is empty."));
		return false;
	}

	if (!bRecovery)
	{
		CancelAutomaticRecovery();
	}
	if (GetExistingNamedSession())
	{
		PendingHostRequest = Request;
		DeferredAction = EDeferredSessionAction::Create;
		return BeginDestroyCurrentSession(EDestroySessionReason::ReplaceExistingSession);
	}

	return StartCreateSession(Request);
}

bool UPSGameInstance_AdvSessions::RequestJoinSessionById(const FString& StableId)
{
	return BeginJoinRequest(StableId, false);
}

bool UPSGameInstance_AdvSessions::BeginJoinRequest(const FString& StableId, bool bRecovery)
{
	if (IsSessionFlowBusy())
	{
		RaiseSessionError(EPSessionFlowError::Busy, TEXT("Session system is busy."));
		return false;
	}

	if (StableId.IsEmpty())
	{
		RaiseSessionError(EPSessionFlowError::InvalidRequest, TEXT("StableId is empty."));
		return false;
	}

	const FNamedOnlineSession* CurrentSession = GetExistingNamedSession();
	if (CurrentSession && CurrentSession->GetSessionIdStr() == StableId)
	{
		RaiseSessionError(EPSessionFlowError::JoinRejected, TEXT("Already in the selected session."));
		return false;
	}
	if (!GetJoinableResult(StableId))
	{
		return false;
	}
	if (!bRecovery)
	{
		CancelAutomaticRecovery();
	}
	if (CurrentSession)
	{
		PendingJoinStableId = StableId;
		DeferredAction = EDeferredSessionAction::Join;
		return BeginDestroyCurrentSession(EDestroySessionReason::ReplaceExistingSession);
	}

	return StartJoinSessionById(StableId);
}

bool UPSGameInstance_AdvSessions::RequestJoinSessionByCode(const FString& SessionCode)
{
	for (const FSessionBrowserEntry& Entry : CachedBrowserEntries)
	{
		if (Entry.SessionCode.Equals(SessionCode, ESearchCase::IgnoreCase))
		{
			return RequestJoinSessionById(Entry.StableId);
		}
	}

	RaiseSessionError(EPSessionFlowError::ResultNotFound, TEXT("No cached session matched that session code."));
	return false;
}

bool UPSGameInstance_AdvSessions::RequestDestroyCurrentSession()
{
	const bool bLeavingDuringRefresh = SessionFlowState == EPSessionFlowState::Finding && IsTrackingSessionTravel();
	if (IsSessionFlowBusy() && !bLeavingDuringRefresh)
	{
		RaiseSessionError(EPSessionFlowError::Busy, TEXT("Session system is busy."));
		return false;
	}

	DeferredAction = EDeferredSessionAction::None;
	PendingJoinStableId.Empty();
	if (bLeavingDuringRefresh)
	{
		RequestedSearch.Reset();
	}
	const bool bStarted = BeginDestroyCurrentSession(EDestroySessionReason::UserRequest);
	if (bLeavingDuringRefresh && !bStarted && SessionFlowState == EPSessionFlowState::Finding)
	{
		SetFlowState(GetExistingNamedSession() ? StateBeforeSearch : EPSessionFlowState::Idle);
	}
	return bStarted;
}

void UPSGameInstance_AdvSessions::NotifyEnteredLobby()
{
	EnterSessionDestination(EPSessionFlowState::InLobby);
}

void UPSGameInstance_AdvSessions::NotifyEnteredMatch()
{
	EnterSessionDestination(EPSessionFlowState::InMatch);
}

void UPSGameInstance_AdvSessions::NotifyReturnedToMenu()
{
	if (UHostMigrationSubsystem* Migration = GetSubsystem<UHostMigrationSubsystem>())
	{
		Migration->DisarmForMenu();
	}
	RequestedSearch.Reset();
	ResetDestinationPublication();
	// A Steam leave can finish after the title loads. Keep its actions busy until then.
	if (!DestroySessionCompleteHandle.IsValid())
	{
		SetFlowState(EPSessionFlowState::Idle);
	}
}

void UPSGameInstance_AdvSessions::EnterSessionDestination(EPSessionFlowState Destination)
{
	if (SessionFlowState == EPSessionFlowState::Finding)
	{
		StateBeforeSearch = Destination;
	}
	else
	{
		SetFlowState(Destination);
	}

	UWorld* World = GetWorld();
	if (World && World->GetNetDriver() && World->GetNetMode() != NM_Client)
	{
		if (!DestinationToPublish.IsSet() || DestinationToPublish.GetValue() != Destination)
		{
			bPublicationFailed = false;
			PublicationFailures = 0;
		}
		DestinationToPublish = Destination;
		const auto* Migration = GetSubsystem<UHostMigrationSubsystem>();
		if (!Migration || !Migration->IsRecovering() || !RestoredElection.IsEmpty())
		{
			PublishSessionDestination();
		}
	}
}

void UPSGameInstance_AdvSessions::PublishRecoveredRoom(const FString& Election, bool bDungeon)
{
	RestoredElection = Election;
	PublishedDestination.Reset();
	EnterSessionDestination(bDungeon ? EPSessionFlowState::InMatch : EPSessionFlowState::InLobby);
}

bool UPSGameInstance_AdvSessions::IsRecoveredRoomPublished(const FString& Election) const
{
	return !Election.IsEmpty() && Election == RestoredElection && PublishedDestination.IsSet()
		&& PublishedDestination == DestinationToPublish && !bPublicationFailed && !UpdateSessionCompleteHandle.IsValid();
}

void UPSGameInstance_AdvSessions::PublishSessionDestination()
{
	if (SessionFlowState == EPSessionFlowState::Destroying || !DestinationToPublish.IsSet() || PublishedDestination == DestinationToPublish
		|| bPublicationFailed || UpdateSessionCompleteHandle.IsValid() || PublicationRetry.IsValid())
	{
		return;
	}

	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	const IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
	const FNamedOnlineSession* Session = Sessions ? Sessions->GetNamedSession(PSSessionKeys::SessionName) : nullptr;
	if (!Session)
	{
		bPublicationFailed = !RestoredElection.IsEmpty();
		return;
	}

	const EPSessionFlowState Destination = DestinationToPublish.GetValue();
	FOnlineSessionSettings Settings = Session->SessionSettings;
	if (!RestoredElection.IsEmpty())
	{
		// During reconstruction the new room is invisible and has no recovery identifier.
		// Publish the real destination and identifier together only once the checkpoint is live.
		Settings.bShouldAdvertise = true;
		Settings.Set(SETTING_MAPNAME, FString(Destination == EPSessionFlowState::InLobby ? TEXT("Lobby") : TEXT("Dungeon")),
			EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
		Settings.Set(PSSessionKeys::KeyRecovery, RestoredElection, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
		Settings.Set(PSSessionKeys::KeyMapPath, FString(TEXT("/Game/ProjectSneak/Levels/Lvl_TutoHub")),
			EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	}
	Settings.Set(PSSessionKeys::KeyState, FString(Destination == EPSessionFlowState::InLobby ? TEXT("Lobby") : TEXT("Match")),
		EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	UpdateSessionCompleteHandle = Sessions->AddOnUpdateSessionCompleteDelegate_Handle(
		FOnUpdateSessionCompleteDelegate::CreateUObject(this, &ThisClass::HandleDestinationPublished, Destination));
	PublicationDeadline = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &ThisClass::ExpirePublication, Destination), 10.f);
	const FDelegateHandle StartedHandle = UpdateSessionCompleteHandle;
	if (!Sessions->UpdateSession(PSSessionKeys::SessionName, Settings, true) && UpdateSessionCompleteHandle == StartedHandle)
	{
		HandleDestinationPublished(PSSessionKeys::SessionName, false, Destination);
	}
}

bool UPSGameInstance_AdvSessions::ExpirePublication(float, EPSessionFlowState SentState)
{
	PublicationDeadline.Reset();
	// The provider broadcasts completion by name only. A late callback cannot safely confirm a different write.
	PublicationFailures = 2;
	HandleDestinationPublished(PSSessionKeys::SessionName, false, SentState);
	return false;
}

void UPSGameInstance_AdvSessions::HandleDestinationPublished(FName SessionName, bool bWasSuccessful, EPSessionFlowState SentState)
{
	if (SessionName != PSSessionKeys::SessionName)
	{
		return;
	}
	if (IOnlineSubsystem* OSS = GetPSSessionSubsystem(this))
	{
		if (IOnlineSessionPtr Sessions = OSS->GetSessionInterface())
		{
			Sessions->ClearOnUpdateSessionCompleteDelegate_Handle(UpdateSessionCompleteHandle);
		}
	}
	FTSTicker::RemoveTicker(PublicationDeadline);
	PublicationDeadline.Reset();
	UpdateSessionCompleteHandle.Reset();
	if (bWasSuccessful)
	{
		PublicationFailures = 0;
		PublishedDestination = SentState;
		// A second map may have loaded while the previous Steam update was in flight.
		PublishSessionDestination();
	}
	else
	{
		// Steam copies settings locally before attempting remote writes, so its local copy cannot confirm publication.
		PublishedDestination.Reset();
		if (++PublicationFailures >= 3)
		{
			bPublicationFailed = true;
			UE_LOG(LogTemp, Log, TEXT("[PSSessions] Could not confirm session publication."));
			if (RestoredElection.IsEmpty())
			{
				ShowSessionNotice(TEXT("Room listing could not be updated. Players may need an invite."));
			}
			return;
		}
		UE_LOG(LogTemp, Log, TEXT("[PSSessions] Failed to publish session destination. Retrying in 5 seconds."));
		PublicationRetry = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::RetryDestinationPublication), 5.0f);
	}
}

bool UPSGameInstance_AdvSessions::RetryDestinationPublication(float)
{
	PublicationRetry.Reset();
	PublishSessionDestination();
	return false;
}

void UPSGameInstance_AdvSessions::ResetDestinationPublication()
{
	RestoredElection.Reset();
	PublicationFailures = 0;
	bPublicationFailed = false;
	FTSTicker::RemoveTicker(PublicationDeadline);
	PublicationDeadline.Reset();
	FTSTicker::RemoveTicker(PublicationRetry);
	PublicationRetry.Reset();
	if (UpdateSessionCompleteHandle.IsValid())
	{
		if (IOnlineSubsystem* OSS = GetPSSessionSubsystem(this))
		{
			if (IOnlineSessionPtr Sessions = OSS->GetSessionInterface())
			{
				Sessions->ClearOnUpdateSessionCompleteDelegate_Handle(UpdateSessionCompleteHandle);
			}
		}
		UpdateSessionCompleteHandle.Reset();
	}
	DestinationToPublish.Reset();
	PublishedDestination.Reset();
}

bool UPSGameInstance_AdvSessions::StartFindSessions()
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	const IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
	if (!Sessions)
	{
		RequestedSearch.Reset();
		SetFlowState(StateBeforeSearch);
		RaiseSessionError(OSS ? EPSessionFlowError::NoSessionInterface : EPSessionFlowError::NoSubsystem,
			OSS ? TEXT("No online session interface found.") : TEXT("No online subsystem found."));
		OnSessionBrowserUpdated.Broadcast();
		return false;
	}

	const TSharedRef<FOnlineSessionSearch> Search = RequestedSearch.ToSharedRef();
	BackendSearch = Search;
	FindSessionsCompleteHandle = Sessions->AddOnFindSessionsCompleteDelegate_Handle(
		FOnFindSessionsCompleteDelegate::CreateUObject(this, &ThisClass::HandleFindSessionsComplete));

	const bool bStarted = Sessions->FindSessions(0, Search);
	if (BackendSearch == Search && (!bStarted || Search->SearchState == EOnlineAsyncTaskState::NotStarted))
	{
		// Some providers return true when another consumer already owns the search.
		Search->SearchState = EOnlineAsyncTaskState::Failed;
		HandleFindSessionsComplete(false);
		return false;
	}
	return bStarted;
}

bool UPSGameInstance_AdvSessions::StartCreateSession(const FHostSessionRequest& Request)
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	if (!OSS)
	{
		LogPSSessionDiagnostics(this, TEXT("StartCreateSession.NoSubsystem"));
		RaiseSessionError(EPSessionFlowError::NoSubsystem, TEXT("No online subsystem found."));
		return false;
	}

	IOnlineSessionPtr SessionInterface = OSS->GetSessionInterface();
	if (!SessionInterface.IsValid())
	{
		LogPSSessionDiagnostics(this, TEXT("StartCreateSession.NoSessionInterface"));
		RaiseSessionError(EPSessionFlowError::NoSessionInterface, TEXT("No online session interface found."));
		return false;
	}

	ClearSessionError();
	ResetDestinationPublication();
	PendingHostRequest = Request;

	PendingHostRequest.bUsePresence = true;
	PendingHostRequest.bUseLobbiesIfAvailable = true;

	if (PendingHostRequest.SessionCode.IsEmpty())
	{
		PendingHostRequest.SessionCode = GenerateSessionCode();
	}

	FOnlineSessionSettings Settings;
	Settings.bIsLANMatch = PendingHostRequest.bIsLAN;
	Settings.NumPublicConnections = FMath::Clamp(PendingHostRequest.PublicConnections, 1, 4);
	Settings.bShouldAdvertise = PendingHostRequest.bShouldAdvertise;
	const bool bSteamLobby = !Settings.bIsLANMatch && PendingHostRequest.bUseLobbiesIfAvailable
		&& OSS->GetSubsystemName() == FName(TEXT("Steam"));
	// Steam uses this flag when any lobby member joins or leaves, including while the party is assembling.
	Settings.bAllowJoinInProgress = bSteamLobby || PendingHostRequest.bAllowJoinInProgress;
	Settings.bAllowInvites = PendingHostRequest.bAllowInvites;
	Settings.bUsesPresence = PendingHostRequest.bUsePresence;
	Settings.bUseLobbiesIfAvailable = PendingHostRequest.bUseLobbiesIfAvailable;
	Settings.bAllowJoinViaPresence = true;
	Settings.bAllowJoinViaPresenceFriendsOnly = false;
	// Searches drop rooms whose number differs from the local build.
	Settings.BuildUniqueId = GetBuildUniqueId();

	Settings.Set(PSSessionKeys::KeyBuild, PendingHostRequest.BuildId, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	Settings.Set(PSSessionKeys::KeySessionCode, PendingHostRequest.SessionCode, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	Settings.Set(PSSessionKeys::KeyHostName, GetLocalHostName(), EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	Settings.Set(PSSessionKeys::KeyMode, PendingHostRequest.ModeName, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	Settings.Set(PSSessionKeys::KeyState, FString(TEXT("Lobby")), EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	Settings.Set(PSSessionKeys::KeyMapPath, PendingHostRequest.LobbyMapName, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	Settings.Set(SETTING_MAPNAME, PendingHostRequest.DisplayMapName, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);

	CreateSessionCompleteHandle = SessionInterface->AddOnCreateSessionCompleteDelegate_Handle(
		FOnCreateSessionCompleteDelegate::CreateUObject(this, &UPSGameInstance_AdvSessions::HandleCreateSessionComplete)
	);

	SetFlowState(EPSessionFlowState::Creating);

	if (!SessionInterface->CreateSession(0, PSSessionKeys::SessionName, Settings))
	{
		SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
		CreateSessionCompleteHandle.Reset();

		SetFlowState(EPSessionFlowState::Idle);
		RaiseSessionError(EPSessionFlowError::CreateFailed, TEXT("CreateSession failed to start."));
		return false;
	}

	return true;
}

bool UPSGameInstance_AdvSessions::StartJoinSessionById(const FString& StableId)
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	if (!OSS)
	{
		LogPSSessionDiagnostics(this, TEXT("StartJoinSessionById.NoSubsystem"));
		RaiseSessionError(EPSessionFlowError::NoSubsystem, TEXT("No online subsystem found."));
		return false;
	}

	IOnlineSessionPtr SessionInterface = OSS->GetSessionInterface();
	if (!SessionInterface.IsValid())
	{
		LogPSSessionDiagnostics(this, TEXT("StartJoinSessionById.NoSessionInterface"));
		RaiseSessionError(EPSessionFlowError::NoSessionInterface, TEXT("No online session interface found."));
		return false;
	}

	const FOnlineSessionSearchResult* SearchResult = GetJoinableResult(StableId);
	if (!SearchResult)
	{
		return false;
	}
	FOnlineSessionSearchResult SearchResultToJoin = *SearchResult;

	ClearSessionError();
	PendingJoinStableId = StableId;

	JoinSessionCompleteHandle = SessionInterface->AddOnJoinSessionCompleteDelegate_Handle(
		FOnJoinSessionCompleteDelegate::CreateUObject(this, &UPSGameInstance_AdvSessions::HandleJoinSessionComplete)
	);

	SetFlowState(EPSessionFlowState::Joining);

	SearchResultToJoin.Session.SessionSettings.bUsesPresence = true;
	SearchResultToJoin.Session.SessionSettings.bUseLobbiesIfAvailable = true;

	UE_LOG(LogTemp, Log,
		TEXT("[PSSessions] Joining StableId=%s Presence=%d Lobbies=%d OpenPublic=%d"),
		*StableId,
		SearchResultToJoin.Session.SessionSettings.bUsesPresence ? 1 : 0,
		SearchResultToJoin.Session.SessionSettings.bUseLobbiesIfAvailable ? 1 : 0,
		SearchResultToJoin.Session.NumOpenPublicConnections
	);

	if (!SessionInterface->JoinSession(0, PSSessionKeys::SessionName, SearchResultToJoin))
	{
		SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
		JoinSessionCompleteHandle.Reset();

		SetFlowState(EPSessionFlowState::Idle);
		RaiseSessionError(EPSessionFlowError::JoinFailed, TEXT("JoinSession failed to start."));
		return false;
	}

	return true;
}

const FOnlineSessionSearchResult* UPSGameInstance_AdvSessions::GetJoinableResult(const FString& StableId)
{
	const FOnlineSessionSearchResult* Result = CachedSearchResultsById.Find(StableId);
	const FSessionBrowserEntry* Entry = CachedBrowserEntries.FindByPredicate(
		[&StableId](const FSessionBrowserEntry& Candidate) { return Candidate.StableId == StableId; });
	if (!Result || !Entry)
	{
		RaiseSessionError(EPSessionFlowError::ResultNotFound, TEXT("This lobby is no longer in the list. Refresh and try again."));
		return nullptr;
	}
	if (!IsSearchResultFresh(StableId))
	{
		RaiseSessionError(EPSessionFlowError::ResultStale, TEXT("This lobby listing expired. Refresh and try again."));
		return nullptr;
	}
	if (!Entry->bIsSameBuild)
	{
		RaiseSessionError(EPSessionFlowError::BuildMismatch, TEXT("Selected session is from a different build."));
		return nullptr;
	}
	if (!Entry->bIsJoinable || Result->Session.NumOpenPublicConnections <= 0 || !Result->IsSessionInfoValid())
	{
		RaiseSessionError(EPSessionFlowError::JoinRejected, TEXT("Selected session is no longer joinable."));
		return nullptr;
	}
	return Result;
}

bool UPSGameInstance_AdvSessions::BeginDestroyCurrentSession(EDestroySessionReason Reason)
{
	const bool bRecovering = Reason == EDestroySessionReason::FailedTravel;
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	if (!OSS)
	{
		if (!bRecovering)
		{
			LogPSSessionDiagnostics(this, TEXT("BeginDestroyCurrentSession.NoSubsystem"));
			RaiseSessionError(EPSessionFlowError::NoSubsystem, TEXT("No online subsystem found."));
		}
		return false;
	}

	IOnlineSessionPtr SessionInterface = OSS->GetSessionInterface();
	if (!SessionInterface.IsValid())
	{
		if (!bRecovering)
		{
			LogPSSessionDiagnostics(this, TEXT("BeginDestroyCurrentSession.NoSessionInterface"));
			RaiseSessionError(EPSessionFlowError::NoSessionInterface, TEXT("No online session interface found."));
		}
		return false;
	}

	const EOnlineSessionState::Type ExistingState = SessionInterface->GetSessionState(PSSessionKeys::SessionName);
	if (ExistingState == EOnlineSessionState::NoSession)
	{
		if (Reason == EDestroySessionReason::ReplaceExistingSession)
		{
			return ExecuteDeferredActionIfAny();
		}

		if (!bRecovering)
		{
			RaiseSessionError(EPSessionFlowError::DestroyFailed, TEXT("No existing named session to destroy."));
		}
		return false;
	}

	if (!bRecovering)
	{
		ClearSessionError();
	}

	DestroySessionCompleteHandle = SessionInterface->AddOnDestroySessionCompleteDelegate_Handle(
		FOnDestroySessionCompleteDelegate::CreateUObject(this, &UPSGameInstance_AdvSessions::HandleDestroySessionComplete, Reason)
	);

	const FDelegateHandle StartedHandle = DestroySessionCompleteHandle;
	SetFlowState(EPSessionFlowState::Destroying);

	if (ExistingState == EOnlineSessionState::Destroying || SessionInterface->DestroySession(PSSessionKeys::SessionName))
	{
		return true;
	}

	// Some subsystems broadcast completion inline even when DestroySession returns false.
	if (DestroySessionCompleteHandle == StartedHandle)
	{
		SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);
		DestroySessionCompleteHandle.Reset();
		DeferredAction = EDeferredSessionAction::None;

		SetFlowState(EPSessionFlowState::Idle);
		if (!bRecovering)
		{
			RaiseSessionError(EPSessionFlowError::DestroyFailed, TEXT("DestroySession failed to start."));
		}
	}

	return false;
}

bool UPSGameInstance_AdvSessions::ExecuteDeferredActionIfAny()
{
	const EDeferredSessionAction ActionToRun = DeferredAction;
	DeferredAction = EDeferredSessionAction::None;

	switch (ActionToRun)
	{
	case EDeferredSessionAction::Create:
		return StartCreateSession(PendingHostRequest);

	case EDeferredSessionAction::Join:
		return StartJoinSessionById(PendingJoinStableId);

	default:
		return false;
	}
}

FSessionBrowserEntry UPSGameInstance_AdvSessions::MakeBrowserEntry(const FOnlineSessionSearchResult& Result) const
{
	FSessionBrowserEntry Entry;
	const FOnlineSessionSettings& Settings = Result.Session.SessionSettings;
	Entry.StableId = Result.GetSessionIdStr();
	Entry.HostName = Result.Session.OwningUserName;
	Entry.PingMs = Result.PingInMs;
	Entry.MaxPlayers = Settings.NumPublicConnections;
	Entry.CurrentPlayers = Entry.MaxPlayers - Result.Session.NumOpenPublicConnections;
	Entry.BuildId = Settings.BuildUniqueId;
	Entry.FoundAtSeconds = static_cast<float>(FPlatformTime::Seconds());

	Settings.Get(PSSessionKeys::KeySessionCode, Entry.SessionCode);
	Settings.Get(PSSessionKeys::KeyHostName, Entry.HostName);
	Settings.Get(SETTING_MAPNAME, Entry.MapName);
	Settings.Get(PSSessionKeys::KeyMode, Entry.ModeName);
	Settings.Get(PSSessionKeys::KeyState, Entry.SessionState);
	Settings.Get(PSSessionKeys::KeyBuild, Entry.BuildId);

	Entry.bIsSameBuild = (Entry.BuildId == LastSearchRequest.RequiredBuildId);
	Entry.bIsJoinable = (Result.Session.NumOpenPublicConnections > 0);
	if (Entry.SessionState.IsEmpty())
	{
		Entry.SessionState = TEXT("Unknown");
	}
	return Entry;
}

void UPSGameInstance_AdvSessions::CacheBrowserEntry(const FSessionBrowserEntry& Entry, const FOnlineSessionSearchResult& Result)
{
	CachedBrowserEntries.RemoveAll([&Entry](const FSessionBrowserEntry& Existing) { return Existing.StableId == Entry.StableId; });
	CachedBrowserEntries.Add(Entry);

	FOnlineSessionSearchResult JoinableResult = Result;
	JoinableResult.Session.SessionSettings.bUsesPresence = true;
	JoinableResult.Session.SessionSettings.bUseLobbiesIfAvailable = true;
	JoinableResult.Session.SessionSettings.bAllowJoinViaPresence = true;
	JoinableResult.Session.SessionSettings.bAllowJoinViaPresenceFriendsOnly = false;
	CachedSearchResultsById.Add(Entry.StableId, JoinableResult);
	SearchResultFoundAtById.Add(Entry.StableId, FPlatformTime::Seconds());
}

void UPSGameInstance_AdvSessions::BuildBrowserEntriesFromSearch(const FOnlineSessionSearch& Search)
{
	CachedBrowserEntries.Empty();
	CachedSearchResultsById.Empty();
	SearchResultFoundAtById.Empty();

	TSet<FString> SeenIds;

	for (const FOnlineSessionSearchResult& Result : Search.SearchResults)
	{
		const FSessionBrowserEntry Entry = MakeBrowserEntry(Result);
		if (Entry.StableId.IsEmpty())
		{
			continue;
		}

		if (SeenIds.Contains(Entry.StableId))
		{
			continue;
		}
		SeenIds.Add(Entry.StableId);

		if (LastSearchRequest.bOnlySameBuild && !Entry.bIsSameBuild)
		{
			continue;
		}

		if (LastSearchRequest.bOnlyJoinable && !Entry.bIsJoinable)
		{
			continue;
		}

		if (LastSearchRequest.bOnlyLobbyState && !Entry.SessionState.Equals(TEXT("Lobby"), ESearchCase::IgnoreCase))
		{
			continue;
		}

		CacheBrowserEntry(Entry, Result);
	}

	CachedBrowserEntries.Sort([](const FSessionBrowserEntry& A, const FSessionBrowserEntry& B)
		{
			if (A.bIsSameBuild != B.bIsSameBuild)
			{
				return A.bIsSameBuild && !B.bIsSameBuild;
			}

			if (A.bIsJoinable != B.bIsJoinable)
			{
				return A.bIsJoinable && !B.bIsJoinable;
			}

			return A.PingMs < B.PingMs;
		});
}

void UPSGameInstance_AdvSessions::HandleCreateSessionComplete(FName SessionName, bool bWasSuccessful)
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);

	UE_CLOG(!bWasSuccessful, LogTemp, Warning, TEXT("[PSSessions] Create session request failed."));
	UE_LOG(LogTemp, Log, TEXT("[PSSessions] Create complete. Success=%d OSS=%s SessionName=%s"),
		bWasSuccessful ? 1 : 0,
		OSS ? *OSS->GetSubsystemName().ToString() : TEXT("NULL_OSS"),
		*SessionName.ToString());

	if (OSS)
	{
		if (IOnlineSessionPtr SessionInterface = OSS->GetSessionInterface())
		{
			if (FNamedOnlineSession* NamedSession = SessionInterface->GetNamedSession(PSSessionKeys::SessionName))
			{
				UE_LOG(LogTemp, Log,
					TEXT("[PSSessions] Named session exists. OwningUser=%s OpenPublic=%d NumPublic=%d LAN=%d Presence=%d Lobby=%d Advertise=%d"),
					*NamedSession->OwningUserName,
					NamedSession->NumOpenPublicConnections,
					NamedSession->SessionSettings.NumPublicConnections,
					NamedSession->SessionSettings.bIsLANMatch ? 1 : 0,
					NamedSession->SessionSettings.bUsesPresence ? 1 : 0,
					NamedSession->SessionSettings.bUseLobbiesIfAvailable ? 1 : 0,
					NamedSession->SessionSettings.bShouldAdvertise ? 1 : 0);
			}
			else if (bWasSuccessful)
			{
				UE_LOG(LogTemp, Error, TEXT("[PSSessions] Create succeeded but GetNamedSession returned null."));
			}

			SessionInterface->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
		}
	}

	CreateSessionCompleteHandle.Reset();

	if (!bWasSuccessful)
	{
		SetFlowState(EPSessionFlowState::Idle);
		RaiseSessionError(EPSessionFlowError::CreateFailed, TEXT("CreateSession completed with failure."));
		return;
	}

	// Creation already publishes the initial lobby metadata.
	PublishedDestination = EPSessionFlowState::InLobby;
	SetFlowState(EPSessionFlowState::Traveling);

	UGameplayStatics::OpenLevel(
		this,
		FName(*PendingHostRequest.LobbyMapName),
		true,
		TEXT("listen")
	);
}

void UPSGameInstance_AdvSessions::HandleFindSessionsComplete(bool /*bWasSuccessful*/)
{
	// This delegate is shared by all searches on the subsystem. Read our own request's result.
	if (!BackendSearch || (BackendSearch->SearchState != EOnlineAsyncTaskState::Done
		&& BackendSearch->SearchState != EOnlineAsyncTaskState::Failed))
	{
		return;
	}
	if (IOnlineSubsystem* OSS = GetPSSessionSubsystem(this))
	{
		if (const IOnlineSessionPtr Sessions = OSS->GetSessionInterface())
		{
			Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteHandle);
		}
	}
	FindSessionsCompleteHandle.Reset();
	const TSharedPtr<FOnlineSessionSearch> Finished = MoveTemp(BackendSearch);
	if (RequestedSearch != Finished)
	{
		if (RequestedSearch)
		{
			StartFindSessions();
		}
		return;
	}

	RequestedSearch.Reset();
	const bool bSucceeded = Finished->SearchState == EOnlineAsyncTaskState::Done;
	UE_LOG(LogTemp, Log, TEXT("[PSSessions] Find complete. Success=%d RawResults=%d"), bSucceeded, Finished->SearchResults.Num());
	if (bSucceeded)
	{
		ClearSessionError();
		BuildBrowserEntriesFromSearch(*Finished);
	}
	SetFlowState(StateBeforeSearch);
	if (!bSucceeded)
	{
		RaiseSessionError(EPSessionFlowError::FindFailed, TEXT("Could not refresh the lobby list. Try again."));
	}
	OnSessionBrowserUpdated.Broadcast();
}

void UPSGameInstance_AdvSessions::HandleJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result)
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	IOnlineSessionPtr SessionInterface;
	if (OSS)
	{
		SessionInterface = OSS->GetSessionInterface();
		if (SessionInterface.IsValid())
		{
			SessionInterface->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
		}
	}
	JoinSessionCompleteHandle.Reset();

	if (!SessionInterface.IsValid())
	{
		SetFlowState(EPSessionFlowState::Idle);
		RaiseSessionError(EPSessionFlowError::NoSessionInterface, TEXT("Session interface missing after join."));
		return;
	}

	if (Result != EOnJoinSessionCompleteResult::Success)
	{
		SetFlowState(EPSessionFlowState::Idle);

		switch (Result)
		{
		case EOnJoinSessionCompleteResult::SessionIsFull:
			RaiseSessionError(EPSessionFlowError::JoinRejected, TEXT("Session is full."));
			break;
		case EOnJoinSessionCompleteResult::SessionDoesNotExist:
			RaiseSessionError(EPSessionFlowError::JoinRejected, TEXT("Session no longer exists."));
			break;
		case EOnJoinSessionCompleteResult::CouldNotRetrieveAddress:
			RaiseSessionError(EPSessionFlowError::NoConnectString, TEXT("Could not retrieve server address."));
			break;
		case EOnJoinSessionCompleteResult::AlreadyInSession:
			RaiseSessionError(EPSessionFlowError::JoinRejected, TEXT("Already in a session."));
			break;
		default:
			RaiseSessionError(EPSessionFlowError::JoinFailed, TEXT("JoinSession completed with failure."));
			break;
		}

		return;
	}

	FString ConnectString;
	if (!SessionInterface->GetResolvedConnectString(PSSessionKeys::SessionName, ConnectString) || ConnectString.IsEmpty())
	{
		RecoverFromSessionTravelFailure(EPSessionFlowError::NoConnectString, TEXT("Resolved connect string was empty."));
		return;
	}

	if (APlayerController* PC = GetFirstLocalPlayerController())
	{
		SetFlowState(EPSessionFlowState::Traveling);
		PC->ClientTravel(ConnectString, TRAVEL_Absolute);
		return;
	}

	RecoverFromSessionTravelFailure(EPSessionFlowError::TravelFailure, TEXT("No local player controller available for ClientTravel."));
}

void UPSGameInstance_AdvSessions::HandleDestroySessionComplete(FName SessionName, bool bWasSuccessful, EDestroySessionReason Reason)
{
	if (SessionName != PSSessionKeys::SessionName)
	{
		return;
	}

	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	if (OSS)
	{
		if (IOnlineSessionPtr SessionInterface = OSS->GetSessionInterface())
		{
			SessionInterface->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);
		}
	}
	DestroySessionCompleteHandle.Reset();

	if (bWasSuccessful)
	{
		ResetDestinationPublication();
	}
	if (Reason == EDestroySessionReason::FailedTravel)
	{
		SetFlowState(EPSessionFlowState::Idle);
		return;
	}

	if (!bWasSuccessful)
	{
		DeferredAction = EDeferredSessionAction::None;
		SetFlowState(EPSessionFlowState::Idle);
		RaiseSessionError(EPSessionFlowError::DestroyFailed, TEXT("DestroySession completed with failure."));
		return;
	}

	ClearSessionError();
	// Keep the request busy until its validated replacement has started.
	if (!ExecuteDeferredActionIfAny() && SessionFlowState == EPSessionFlowState::Destroying)
	{
		SetFlowState(EPSessionFlowState::Idle);
	}
}

bool UPSGameInstance_AdvSessions::IsTrackingSessionTravel() const
{
	const EPSessionFlowState Destination = SessionFlowState == EPSessionFlowState::Finding ? StateBeforeSearch : SessionFlowState;
	return Destination == EPSessionFlowState::Traveling || Destination == EPSessionFlowState::InLobby || Destination == EPSessionFlowState::InMatch;
}

void UPSGameInstance_AdvSessions::RecoverFromSessionTravelFailure(EPSessionFlowError Error, const FString& Message)
{
	RequestedSearch.Reset();
	// State-change listeners can read the original failure while Steam leaves the lobby.
	LastSessionError = Error;
	LastSessionErrorMessage = Message;
	const EPSessionFlowState FailedState = SessionFlowState;
	if (!BeginDestroyCurrentSession(EDestroySessionReason::FailedTravel) && SessionFlowState == FailedState)
	{
		SetFlowState(EPSessionFlowState::Idle);
	}

	if (LastSessionError == Error && LastSessionErrorMessage == Message)
	{
		OnSessionErrorRaised.Broadcast(Error, Message);
	}
	if (bAnsweringInvite)
	{
		ShowInviteFailure(TEXT("Could not connect to the room. Please try again."));
	}
}

void UPSGameInstance_AdvSessions::HandleNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString)
{
	// A direct connection can fail before a named online session exists.
	if (World && World == GetWorld() && NetDriver && NetDriver == World->GetNetDriver()
		&& NetDriver->GetNetMode() == NM_Client)
	{
		QueueDisconnectNotice(TEXT("Connection to the host was lost. You can join another room."));
	}
	if (NetDriver && GetWorldContext() && GetWorldContext()->PendingNetGame
		&& GetWorldContext()->PendingNetGame->NetDriver == NetDriver)
	{
		QueueDisconnectNotice(ErrorString.Contains(TEXT("full"))
			? TEXT("This room is full. Please choose another room.")
			: TEXT("Could not connect to the room. Please try again."));
	}
	if (!IsTrackingSessionTravel())
	{
		return;
	}

	const UWorld* CurrentWorld = GetWorld();
	const FWorldContext* Context = GetWorldContext();
	const UPendingNetGame* PendingNetGame = Context ? Context->PendingNetGame.Get() : nullptr;
	const bool bOwnPendingDriver = NetDriver && PendingNetGame && PendingNetGame->NetDriver == NetDriver;
	const bool bOwnGameDriver = NetDriver && CurrentWorld && CurrentWorld->GetNetDriver() == NetDriver;
	if ((World && World != CurrentWorld) || (!World && !bOwnPendingDriver)
		|| (NetDriver && !bOwnPendingDriver && !bOwnGameDriver))
	{
		return;
	}

	// Only a driver startup failure should end the listen server's session.
	if (bOwnGameDriver && NetDriver->GetNetMode() != NM_Client)
	{
		switch (FailureType)
		{
		case ENetworkFailure::NetDriverAlreadyExists:
		case ENetworkFailure::NetDriverCreateFailure:
		case ENetworkFailure::NetDriverListenFailure:
			break;
		default:
			return;
		}
	}

	if (World && !NetDriver && FailureType == ENetworkFailure::NetDriverCreateFailure)
	{
		// The engine's network failure handler cannot return to the menu without a driver.
		GEngine->HandleDisconnect(World, nullptr);
	}

	RecoverFromSessionTravelFailure(EPSessionFlowError::NetworkFailure, ErrorString.IsEmpty() ? ENetworkFailure::ToString(FailureType) : ErrorString);
}

void UPSGameInstance_AdvSessions::HandleTravelFailure(UWorld* World, ETravelFailure::Type FailureType, const FString& ErrorString)
{
	if (!IsTrackingSessionTravel() || !World || World != GetWorld())
	{
		return;
	}

	QueueDisconnectNotice(TEXT("Could not load the next level. Please rejoin the room."));
	RecoverFromSessionTravelFailure(EPSessionFlowError::TravelFailure, ErrorString.IsEmpty() ? ETravelFailure::ToString(FailureType) : ErrorString);
}

void UPSGameInstance_AdvSessions::ReleaseSessionCallbacks()
{
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	const IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
	if (Sessions)
	{
		Sessions->ClearOnCreateSessionCompleteDelegate_Handle(CreateSessionCompleteHandle);
		Sessions->ClearOnJoinSessionCompleteDelegate_Handle(JoinSessionCompleteHandle);
		Sessions->ClearOnDestroySessionCompleteDelegate_Handle(DestroySessionCompleteHandle);
		Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindSessionsCompleteHandle);
	}
	CreateSessionCompleteHandle.Reset();
	JoinSessionCompleteHandle.Reset();
	DestroySessionCompleteHandle.Reset();
	FindSessionsCompleteHandle.Reset();
	BackendSearch.Reset();
	RequestedSearch.Reset();
	DeferredAction = EDeferredSessionAction::None;
	PendingJoinStableId.Reset();
}

bool UPSGameInstance_AdvSessions::ExpireSessionRequest(float)
{
	RequestDeadline.Reset();
	if (!IsSessionFlowBusy() || SessionFlowState == EPSessionFlowState::Traveling)
	{
		return false;
	}
	const EPSessionFlowState Expired = SessionFlowState;
	const bool bSearch = Expired == EPSessionFlowState::Finding;
	const bool bHadSearch = BackendSearch.IsValid();
	ReleaseSessionCallbacks();
	IOnlineSubsystem* OSS = GetPSSessionSubsystem(this);
	const IOnlineSessionPtr Sessions = OSS ? OSS->GetSessionInterface() : nullptr;
	if (Sessions && bHadSearch)
	{
		Sessions->CancelFindSessions();
	}
	if (!bSearch && Sessions)
	{
		// A failed transition must not leave an unusable local named session.
		const EOnlineSessionState::Type State = Sessions->GetSessionState(PSSessionKeys::SessionName);
		if (State == EOnlineSessionState::Creating || State == EOnlineSessionState::Destroying)
		{
			Sessions->RemoveNamedSession(PSSessionKeys::SessionName);
		}
	}
	SetFlowState(bSearch ? StateBeforeSearch : EPSessionFlowState::Idle);
	const EPSessionFlowError Error = bSearch ? EPSessionFlowError::FindFailed
		: Expired == EPSessionFlowState::Destroying ? EPSessionFlowError::DestroyFailed
		: Expired == EPSessionFlowState::Creating ? EPSessionFlowError::CreateFailed : EPSessionFlowError::JoinFailed;
	RaiseSessionError(Error, TEXT("The online service took too long to respond. Please try again."));
	if (bSearch)
	{
		OnSessionBrowserUpdated.Broadcast();
	}
	return false;
}

void UPSGameInstance_AdvSessions::QueueDisconnectNotice(const FString& Message)
{
	if (IsDedicatedServerInstance() || IsRunningCommandlet())
	{
		return;
	}
	DismissDisconnectNotice();
	bNoticeRequiresMenu = true;
	PendingDisconnectNotice = Message;
	NoticeDeadline = FPlatformTime::Seconds() + 45.0;
	if (!NoticeTicker.IsValid())
	{
		NoticeTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::UpdateDisconnectNotice), 0.25f);
	}
}

void UPSGameInstance_AdvSessions::DismissDisconnectNotice()
{
	if (DisconnectNotice && NoticeViewport.IsValid())
	{
		NoticeViewport->RemoveViewportWidgetContent(DisconnectNotice.ToSharedRef());
	}
	DisconnectNotice.Reset();
	NoticeViewport.Reset();
	PendingDisconnectNotice.Reset();
}

void UPSGameInstance_AdvSessions::ShowSessionNotice(const FString& Message)
{
	QueueDisconnectNotice(Message);
	bNoticeRequiresMenu = false;
}

bool UPSGameInstance_AdvSessions::UpdateDisconnectNotice(float)
{
	const auto* Migration = GetSubsystem<UHostMigrationSubsystem>();
	const bool bMenu = GetWorld() && UGameplayStatics::GetCurrentLevelName(this) == TEXT("Lvl_StartUpMenu");
	if (PendingDisconnectNotice.IsEmpty() || (Migration && Migration->IsRecovering()) || FPlatformTime::Seconds() >= NoticeDeadline ||
		(DisconnectNotice && bMenu != bNoticeRequiresMenu))
	{
		DismissDisconnectNotice();
		NoticeTicker.Reset();
		return false;
	}
	if (!DisconnectNotice && bMenu == bNoticeRequiresMenu && GetGameViewportClient())
	{
		NoticeViewport = GetGameViewportClient();
		DisconnectNotice = SNew(SBox)
			.Visibility(EVisibility::HitTestInvisible)
			.HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(16.f, 32.f))
			[
				SNew(SBorder).Padding(FMargin(18.f, 10.f))
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor(0.04f, 0.025f, 0.02f, 0.96f))
				[
					SNew(STextBlock).Text(FText::FromString(PendingDisconnectNotice))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16)).AutoWrapText(true)
					.ColorAndOpacity(FLinearColor(1.f, 0.84f, 0.6f))
				]
			];
		NoticeViewport->AddViewportWidgetContent(DisconnectNotice.ToSharedRef(), 150);
		NoticeDeadline = FPlatformTime::Seconds() + 8.0;
	}
	return true;
}
