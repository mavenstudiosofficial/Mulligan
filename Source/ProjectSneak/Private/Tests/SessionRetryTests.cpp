#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "IpNetDriver.h"
#include "Misc/AutomationTest.h"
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
	Settings.Set(FName(TEXT("MAP_PATH")), FString(TEXT("/Game/Maps/TestLobby")), EOnlineDataAdvertisementType::ViaOnlineService);
	if (!TestTrue(TEXT("A test session can be created"), Sessions->CreateSession(0, SessionName, Settings)))
	{
		return false;
	}

	World->SetNetDriver(TestDriver);
	Instance->SessionFlowState = EPSessionFlowState::Traveling;
	Instance->LoadComplete(0.0f, TEXT("/Game/Maps/TestDungeon"));
	TestTrue(TEXT("Joining the active dungeon settles in the match state"), Instance->SessionFlowState == EPSessionFlowState::InMatch);
	Instance->LoadComplete(0.0f, TEXT("/Game/Maps/TestLobby"));
	TestTrue(TEXT("Loading the advertised lobby map settles in the lobby state"), Instance->SessionFlowState == EPSessionFlowState::InLobby);
	AddExpectedError(TEXT("ErrorString = Synthetic listen-server peer timeout"), EAutomationExpectedErrorFlags::Contains, 1);
	GEngine->BroadcastNetworkFailure(World, TestDriver, ENetworkFailure::ConnectionTimeout, TEXT("Synthetic listen-server peer timeout"));
	World->SetNetDriver(nullptr);
	TestTrue(TEXT("A peer timeout leaves the listen host in the lobby"), Instance->SessionFlowState == EPSessionFlowState::InLobby);
	TestNotNull(TEXT("A peer timeout leaves the host session available"), Sessions->GetNamedSession(SessionName));

	Instance->SessionFlowState = EPSessionFlowState::Traveling;
	{
		TGuardValue<TObjectPtr<UPendingNetGame>> PendingGame(Context->PendingNetGame, PendingNetGame);
		AddExpectedError(TEXT("ErrorString = Synthetic named lobby connection failure"), EAutomationExpectedErrorFlags::Contains, 1);
		GEngine->BroadcastNetworkFailure(nullptr, TestDriver, ENetworkFailure::PendingConnectionFailure,
			TEXT("Synthetic named lobby connection failure"));
	}

	TestNull(TEXT("A failed connection leaves the stale named session"), Sessions->GetNamedSession(SessionName));
	TestFalse(TEXT("Retry is available after the stale session is removed"), Instance->IsSessionFlowBusy());
	TestEqual(TEXT("Session cleanup retains the original failure reason"), Instance->GetLastSessionErrorMessage(), FString(TEXT("Synthetic named lobby connection failure")));
	if (Sessions->GetNamedSession(SessionName))
	{
		Sessions->DestroySession(SessionName);
	}
	return true;
}

#endif
