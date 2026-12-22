#include "Migration/HostMigrationSubsystem.h"

#include "Common/UdpSocketBuilder.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "GameFramework/PlayerController.h"
#include "IPAddress.h"
#include "Kismet/GameplayStatics.h"
#include "Migration/RunCheckpoint.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "PSPlayerState/PSPlayerState.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogHostMigration, Log, All);

namespace
{
    constexpr double CaptureLifetime = 8.0;
    constexpr double PlanLifetime = 12.0;
    constexpr int32 MaxCheckpointSize = 32 * 1024;
    constexpr TCHAR DungeonMap[] = TEXT("/Game/ProjectSneak/Levels/Lvl_DungeonFloor_Master");
    constexpr TCHAR HubMap[] = TEXT("/Game/ProjectSneak/Levels/Lvl_TutoHub");
    constexpr TCHAR MenuMap[] = TEXT("/Game/ProjectSneak/Levels/Lvl_StartUpMenu");

    bool IsLocalEndpoint(const FString& Address)
    {
        FIPv4Address IP;
        return FIPv4Address::Parse(Address, IP) && (IP.IsLoopbackAddress() || IP.A == 10 ||
            (IP.A == 172 && IP.B >= 16 && IP.B <= 31) || (IP.A == 192 && IP.B == 168));
    }

    bool IsPlaying(UWorld* World)
    {
        const AProjectSneakGameStateBase* State = World->GetGameState<AProjectSneakGameStateBase>();
        return !State || (State->RunFlowPhase == ERunFlowPhase::Running && !State->IsRunRewardFinalized());
    }

    bool IsSteam(const UNetDriver* Driver)
    {
        return Driver && Driver->GetClass()->GetName() == TEXT("SteamSocketsNetDriver");
    }
}

void APSPlayerState::ServerRegisterMigrationPort_Implementation(int32 Port)
{
    if (Port >= 1024 && Port <= 65535 && MigrationListenPort == 0)
    {
        MigrationListenPort = Port;
    }
}

AMigrationRelay::AMigrationRelay()
{
    bReplicates = true;
    bOnlyRelevantToOwner = true;
    SetReplicateMovement(false);
}

void AMigrationRelay::ClientPrepareMigration_Implementation(FGuid Election, bool bSuccessor, const FString& Endpoint,
    int32 Port, bool bSteam, int32 PeerCount, const TArray<uint8>& Checkpoint)
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() != NM_Client || !World->GetGameInstance())
    {
        return;
    }
    UHostMigrationSubsystem* Migration = World->GetGameInstance()->GetSubsystem<UHostMigrationSubsystem>();
    if (!Migration || Migration->IsRecovering())
    {
        return;
    }
    Migration->Plan = {};
    UNetDriver* Driver = World->GetNetDriver();
    const FString Map = World->GetOutermost()->GetName();
    if (!Driver || !Driver->ServerConnection || !Election.IsValid() || !IsPlaying(World)
        || (Map != DungeonMap && Map != HubMap) || Checkpoint.Num() > MaxCheckpointSize
        || (Map == DungeonMap && bSuccessor && Checkpoint.IsEmpty())
        || bSteam != IsSteam(Driver) || PeerCount < 1 || PeerCount > 16
        || (!bSteam && (!IsLocalEndpoint(Endpoint) || Port < 1024 || Port > 65535
            || !IsLocalEndpoint(Driver->ServerConnection->LowLevelGetRemoteAddress(false)))))
    {
        return;
    }
    Migration->SourceWorld = World;
    Migration->SourceDriver = Driver;
    Migration->Plan = {Election, Endpoint, Map, Port, PeerCount, bSteam, bSuccessor, Checkpoint};
    Migration->Plan.ReceivedAt = FPlatformTime::Seconds();
    if (bSteam)
    {
        if (const auto* Sessions = World->GetGameInstance<UPSGameInstance_AdvSessions>())
        {
            Migration->Plan.bPublicRoom = Sessions->ReadRecoverySettings(Migration->Plan.BuildId, Migration->Plan.Capacity, Migration->Plan.Mode,
                Migration->Plan.bAllowInvites);
        }
    }
    UE_LOG(LogHostMigration, Verbose, TEXT("Migration backup %d, checkpoint bytes %d"), bSuccessor, Checkpoint.Num());
}

void UHostMigrationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (GEngine && !IsRunningCommandlet() && !GetGameInstance()->IsDedicatedServerInstance())
    {
        GEngine->OnNetworkFailure().AddUObject(this, &ThisClass::OnFailure);
        TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &ThisClass::Tick), 0.2f);
    }
}

void UHostMigrationSubsystem::Deinitialize()
{
    FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
    if (GEngine)
    {
        GEngine->OnNetworkFailure().RemoveAll(this);
    }
    Hide();
    CloseRendezvous();
    Super::Deinitialize();
}

void UHostMigrationSubsystem::Display(const FText& Text)
{
    UGameViewportClient* View = GetGameInstance()->GetGameViewportClient();
    if (!View)
    {
        return;
    }
    if (!Notice || NoticeViewport.Get() != View)
    {
        Hide();
        NoticeViewport = View;
        SAssignNew(Notice, STextBlock)
            .Visibility(EVisibility::HitTestInvisible)
            .Justification(ETextJustify::Center)
            .Font(FCoreStyle::GetDefaultFontStyle("Bold", 20))
            .ShadowOffset(FVector2D(2, 2))
            .ShadowColorAndOpacity(FLinearColor::Black)
            .Margin(FMargin(8, 48, 8, 0));
        View->AddViewportWidgetContent(Notice.ToSharedRef(), 10000);
    }
    Notice->SetText(Text);
}

void UHostMigrationSubsystem::Hide()
{
    if (NoticeViewport.IsValid() && Notice)
    {
        NoticeViewport->RemoveViewportWidgetContent(Notice.ToSharedRef());
    }
    Notice.Reset();
    NoticeViewport.Reset();
    DismissAt = 0;
}

void UHostMigrationSubsystem::Publish(UWorld* World, double Now)
{
    if (SourceWorld.Get() != World)
    {
        SourceWorld = World;
        Plan = {};
        Successor.Reset();
        Channels.Reset();
        NextCapture = 0;
        NextSnapshot = 0;
        LastGoodCapture = 0;
        bCaptureExpired = false;
    }
    if (Now < NextCapture)
    {
        return;
    }
    NextCapture = Now + 0.5;
    TArray<APlayerController*> Guests;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It)
    {
        APlayerController* PC = It->Get();
        if (!PC || PC->IsLocalController() || !PC->IsPrimaryPlayer() || !PC->GetNetConnection())
        {
            continue;
        }
        const APSPlayerState* State = PC->GetPlayerState<APSPlayerState>();
        if (State && !State->IsOnlyASpectator() && !State->IsInactive() && State->MigrationListenPort > 0)
        {
            Guests.Add(PC);
        }
    }
    for (auto It = Channels.CreateIterator(); It; ++It)
    {
        if (!Guests.Contains(It.Key().Get()))
        {
            if (It.Value().IsValid())
            {
                It.Value()->Destroy();
            }
            It.RemoveCurrent();
        }
    }
    const FString Map = World->GetOutermost()->GetName();
    const bool bSteamTransport = IsSteam(World->GetNetDriver());
    const UPSGameInstance_AdvSessions* Sessions = World->GetGameInstance<UPSGameInstance_AdvSessions>();
    // Never delegate a private Steam room, even if a guest has stale or incomplete session flags.
    const bool bRestrictedRoom = bSteamTransport && (!Sessions ||
        !Sessions->ReadRecoverySettings(Plan.BuildId, Plan.Capacity, Plan.Mode, Plan.bAllowInvites));
    if (Guests.IsEmpty() || !IsPlaying(World) || bRestrictedRoom)
    {
        if (Plan.Election.IsValid())
        {
            for (const auto& Pair : Channels)
            {
                if (Pair.Value.IsValid())
                {
                    Pair.Value->ClientPrepareMigration(FGuid(), false, FString(), 0, false, 0, {});
                }
            }
        }
        Plan = {};
        Successor.Reset();
        return;
    }

    // Sticky delegation, never a local guess based on an incomplete replicated roster.
    if (!Guests.Contains(Successor.Get()))
    {
        Guests.Sort([](const APlayerController& A, const APlayerController& B)
        {
            return A.GetPlayerState<APlayerState>()->GetPlayerId() < B.GetPlayerState<APlayerState>()->GetPlayerId();
        });
        Successor = Guests[0];
        Plan.Election = FGuid::NewGuid();
        Plan.bSteam = bSteamTransport;
        Plan.Map = Map;
        Plan.Port = Successor->GetPlayerState<APSPlayerState>()->MigrationListenPort;
        Plan.Endpoint = Plan.bSteam ? Successor->GetPlayerState<APSPlayerState>()->GetUniqueId().ToString()
            : Successor->GetNetConnection()->LowLevelGetRemoteAddress(false);
        UE_LOG(LogHostMigration, Log, TEXT("Designated backup player %d"), Successor->GetPlayerState<APlayerState>()->GetPlayerId());
    }
    if (Plan.PeerCount != Guests.Num())
    {
        Plan.PeerCount = Guests.Num();
        NextSnapshot = 0;
        Plan.Checkpoint.Reset();
        Plan.Election = FGuid::NewGuid();
    }

    if (Map == DungeonMap && Now >= NextSnapshot)
    {
        NextSnapshot = Now + 2;
        TArray<uint8> Bytes;
        if (RunCheckpoint::Capture(World, Bytes) && Bytes.Num() > 0 && Bytes.Num() <= MaxCheckpointSize)
        {
            LastGoodCapture = Now;
            bCaptureExpired = false;
            if (Bytes != Plan.Checkpoint)
            {
                Plan.Checkpoint = MoveTemp(Bytes);
                ++Revision;
            }
        }
        else if (!bCaptureExpired && (Plan.Checkpoint.IsEmpty() || Now - LastGoodCapture >= CaptureLifetime))
        {
            bCaptureExpired = true;
            Plan.Checkpoint.Reset();
            Plan.Election = FGuid::NewGuid();
            for (const auto& Pair : Channels)
            {
                if (Pair.Value.IsValid())
                {
                    Pair.Value->ClientPrepareMigration(FGuid(), false, FString(), 0, false, 0, {});
                }
            }
            UE_LOG(LogHostMigration, Log, TEXT("Checkpoint unavailable. Migration disabled until the next successful capture."));
            Display(NSLOCTEXT("MulliganRecovery", "Expired", "Host recovery unavailable until the next checkpoint."));
            DismissAt = Now + 5;
        }
    }
    if (Map == DungeonMap && Plan.Checkpoint.IsEmpty())
    {
        return;
    }
    for (APlayerController* Guest : Guests)
    {
        auto& Channel = Channels.FindOrAdd(Guest);
        if (!Channel.IsValid())
        {
            FActorSpawnParameters Params;
            Params.Owner = Guest;
            Channel = World->SpawnActor<AMigrationRelay>(Params);
        }
        const bool bBackup = Guest == Successor.Get();
        if (Channel.IsValid() && (Channel->LastElection != Plan.Election || (bBackup && Channel->LastRevision != Revision)
            || (Now - Channel->LastSentAt >= 4 && (Map == HubMap || LastGoodCapture > Channel->LastSentAt))))
        {
            static const TArray<uint8> Empty;
            Channel->ClientPrepareMigration(Plan.Election, bBackup, Plan.Endpoint, Plan.Port, Plan.bSteam,
                Plan.PeerCount, bBackup ? Plan.Checkpoint : Empty);
            Channel->LastElection = Plan.Election;
            Channel->LastRevision = Revision;
            Channel->LastSentAt = Now;
        }
    }
}

// Only used during LAN recovery. Never send the new game address or a save over
// this socket. A random per-election challenge gates the one-byte ready response.
bool UHostMigrationSubsystem::OpenRendezvous()
{
    CloseRendezvous();
    const uint16 Port = Plan.bSuccessor ? static_cast<uint16>(30000 + Plan.Election.A % 16000) : 0;
    Rendezvous = FUdpSocketBuilder(TEXT("Mulligan recovery")).AsNonBlocking().BoundToPort(Port).Build();
    return Rendezvous != nullptr;
}

void UHostMigrationSubsystem::CloseRendezvous()
{
    AnswerElection.Invalidate();
    AnswerWorld.Reset();
    if (Rendezvous)
    {
        Rendezvous->Close();
        if (ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
        {
            Sockets->DestroySocket(Rendezvous);
        }
        Rendezvous = nullptr;
    }
}

bool UHostMigrationSubsystem::PumpRendezvous(double Now)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    if (!Rendezvous || !Sockets)
    {
        return false;
    }
    const bool bServing = AnswerElection.IsValid();
    const bool bListen = bServing || Plan.bSuccessor;
    const FGuid& Nonce = bServing ? AnswerElection : Plan.Election;
    const int32 Port = 30000 + Nonce.A % 16000;
    uint8 Message[sizeof(FGuid) + 1] = {};
    FMemory::Memcpy(Message, &Nonce, sizeof(FGuid));
    int32 Sent = 0;
    const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
    if (!bListen && Now >= NextPoll)
    {
        bool bValid = false;
        Address->SetIp(*Plan.Endpoint, bValid);
        Address->SetPort(Port);
        if (bValid)
        {
            Rendezvous->SendTo(Message, sizeof(Message), Sent, *Address);
        }
        NextPoll = Now + 0.5;
    }
    for (int32 Index = 0; Index < 16; ++Index)
    {
        uint8 Packet[sizeof(Message) + 1];
        int32 Received = 0;
        if (!Rendezvous->RecvFrom(Packet, sizeof(Packet), Received, *Address))
        {
            break;
        }
        if (Received != sizeof(Message) || FMemory::Memcmp(Packet, &Nonce, sizeof(FGuid)) != 0)
        {
            continue;
        }

        if (bListen && Packet[sizeof(FGuid)] == 0)
        {
            bWitness = true;
            if (bServing)
            {
                Message[sizeof(FGuid)] = 1;
                Rendezvous->SendTo(Message, sizeof(Message), Sent, *Address);
            }
        }
        else if (!bListen && Packet[sizeof(FGuid)] == 1 && Address->GetPort() == Port &&
            Address->ToString(false) == Plan.Endpoint)
        {
            return true;
        }
    }
    return false;
}

void UHostMigrationSubsystem::OnFailure(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type Failure, const FString& Reason)
{
    // UE 5.5 sends this exact NMT_Failure from UNetDriver::Shutdown. Other server messages
    // (including rejection and kick reasons) do not authorize a replacement.
    const bool bConfirmedClose = Failure == ENetworkFailure::FailureReceived &&
        (Reason == TEXT("Host closed the connection.") ||
            Reason == NSLOCTEXT("NetworkErrors", "HostClosedConnection", "Host closed the connection.").ToString());
    if (IsRecovering() || !World || SourceWorld.Get() != World || !Driver || SourceDriver.Get() != Driver ||
        !Plan.Election.IsValid() || !IsPlaying(World) ||
        (Failure != ENetworkFailure::ConnectionTimeout && Failure != ENetworkFailure::ConnectionLost &&
            !bConfirmedClose))
    {
        return;
    }

    // Silence, an empty Steam query and even several disconnected guests cannot fence a live host.
    Plan.bHostClosed = bConfirmedClose;
    if (FPlatformTime::Seconds() - Plan.ReceivedAt > PlanLifetime)
    {
        Plan.Election.Invalidate();
    }
    Phase = EPhase::WaitingForMenu;
    bWitness = false;
    bSearching = false;
    Deadline = FPlatformTime::Seconds() + 90;
    NextPoll = 0;
    Hide();
    CloseRendezvous();
    UE_LOG(LogHostMigration, Log, TEXT("Host lost. Checking recovery for %s as %s."), *Plan.Map,
        Plan.bSuccessor ? TEXT("designated backup") : TEXT("guest"));
}

void UHostMigrationSubsystem::CancelRecovery()
{
    Phase = EPhase::Idle;
    Plan = {};
    SourceDriver.Reset();
    SourceWorld.Reset();
    CloseRendezvous();
    Hide();
}

void UHostMigrationSubsystem::Fail(const FText& Reason)
{
    const bool bDestroyReplacement = Plan.bSteam && Plan.bSuccessor &&
        (Phase == EPhase::Restoring || Phase == EPhase::Publishing);
    CancelRecovery();
    if (bDestroyReplacement)
    {
        if (auto* Sessions = Cast<UPSGameInstance_AdvSessions>(GetGameInstance()))
        {
            Sessions->ResetDestinationPublication();
            Sessions->RequestDestroyCurrentSession();
        }
    }
    if (GetWorld() && GetWorld()->GetOutermost()->GetName() != MenuMap)
    {
        UGameplayStatics::OpenLevel(this, FName(MenuMap), true);
    }
    Display(Reason.IsEmpty() ? NSLOCTEXT("MulliganRecovery", "Failed", "Could not recover the party. Please rejoin from the menu.") : Reason);
    DismissAt = FPlatformTime::Seconds() + 8;
    UE_LOG(LogHostMigration, Log, TEXT("Recovery ended without a usable checkpoint or reachable backup."));
}

void UHostMigrationSubsystem::Recover(UWorld* World, double Now)
{
    UPSGameInstance_AdvSessions* Sessions = Cast<UPSGameInstance_AdvSessions>(GetGameInstance());
    const FString Map = World->GetOutermost()->GetName();
    if (Map != MenuMap && (Map != Plan.Map || Phase == EPhase::Electing ||
        (Phase == EPhase::WaitingForMenu && World != SourceWorld.Get())))
    {
        CancelRecovery();
        return;
    }
    if (Now >= Deadline || !Sessions)
    {
        Fail();
        return;
    }

    if (Phase == EPhase::WaitingForMenu)
    {
        // Let the engine close the old driver first. Never travel from inside its failure callback.
        if (Map != MenuMap || !World->HasBegunPlay())
        {
            return;
        }
        Sessions->DismissDisconnectNotice();
        if (!Plan.bHostClosed)
        {
            UE_LOG(LogHostMigration, Log, TEXT("No confirmed host shutdown. Skipping takeover."));
            Fail(NSLOCTEXT("MulliganRecovery", "Unconfirmed", "Connection lost. The host may still be playing. Please rejoin from the menu."));
            return;
        }
        if (!Plan.Election.IsValid() || (Plan.bSteam && !Plan.bPublicRoom))
        {
            Fail(NSLOCTEXT("MulliganRecovery", "Unavailable", "The checkpoint or room permissions could not be verified. Please rejoin from the menu."));
            return;
        }
        if (!Plan.bSteam && Plan.PeerCount > 1 && !OpenRendezvous())
        {
            Fail();
            return;
        }
        Phase = EPhase::Electing;
        Display(NSLOCTEXT("MulliganRecovery", "Lost", "Host disconnected. Recovering your party..."));
    }

    if (Phase == EPhase::Electing)
    {
        const bool bReady = PumpRendezvous(Now);
        if (Sessions->IsSessionFlowBusy())
        {
            return;
        }
        const FString Code = Plan.Election.ToString(EGuidFormats::Digits);
        if (Plan.bSuccessor)
        {
            // With multiple survivors require a second lost peer on LAN.
            // A single dropped client must not fork the existing game.
            if (!Plan.bSteam && Plan.PeerCount > 1 && !bWitness)
            {
                return;
            }
            Phase = EPhase::Starting;
            Display(NSLOCTEXT("MulliganRecovery", "TakingOver", "Restoring the party on this computer..."));
            if (Plan.bSteam)
            {
                FHostSessionRequest Request;
                Request.bShouldAdvertise = false;
                Request.bAllowInvites = Plan.bAllowInvites;
                Request.BuildId = Plan.BuildId;
                Request.PublicConnections = Plan.Capacity;
                Request.ModeName = Plan.Mode;
                Request.LobbyMapName = Plan.Map;
                Request.DisplayMapName = Plan.Map == DungeonMap ? TEXT("Dungeon") : TEXT("Lobby");
                if (!Sessions->BeginHostRequest(Request, true))
                {
                    Fail();
                }
            }
            else
            {
                UGameplayStatics::OpenLevel(this, FName(*Plan.Map), true, TEXT("listen"));
            }
            return;
        }

        if (Plan.bSteam)
        {
            if (Now < NextPoll)
            {
                return;
            }
            if (bSearching)
            {
                for (const FSessionBrowserEntry& Entry : Sessions->GetCachedBrowserEntries())
                {
                    if (Entry.bIsJoinable && Sessions->IsRestoredRoom(Entry.StableId, Plan.Endpoint, Code) &&
                        (Plan.Map == HubMap || Entry.SessionState == TEXT("Match")))
                    {
                        Phase = EPhase::Joining;
                        if (!Sessions->BeginJoinRequest(Entry.StableId, true))
                        {
                            Fail();
                        }
                        return;
                    }
                }
            }
            FSessionSearchRequest Request;
            Request.bOnlyLobbyState = false;
            Request.RequiredBuildId = Plan.BuildId;
            bSearching = Sessions->RequestRoomSearch(Request, Code);
            NextPoll = Now + 3;
        }
        else if (bReady)
        {
            CloseRendezvous();
            Phase = EPhase::Joining;
            Display(NSLOCTEXT("MulliganRecovery", "Joining", "Party restored. Reconnecting..."));
            const FString URL = FString::Printf(TEXT("%s:%d"), *Plan.Endpoint, Plan.Port);
            GEngine->SetClientTravel(World, *URL, TRAVEL_Absolute);
        }
        return;
    }

    if (Plan.bSteam && Map == MenuMap && (Phase == EPhase::Starting || Phase == EPhase::Joining)
        && !Sessions->IsSessionFlowBusy() && Sessions->GetLastSessionError() != EPSessionFlowError::None)
    {
        Fail();
        return;
    }
    if (Map != Plan.Map || !World->HasBegunPlay())
    {
        return;
    }
    if (Phase == EPhase::Joining && World->GetNetMode() == NM_Client)
    {
        const APlayerController* PC = World->GetFirstPlayerController();
        if (!PC || !PC->GetPawn())
        {
            return;
        }
        UE_LOG(LogHostMigration, Log, TEXT("Rejoined replacement host."));
    }
    else if (Plan.bSuccessor && World->GetNetMode() == NM_ListenServer)
    {
        if (Phase == EPhase::Starting)
        {
            Phase = EPhase::Restoring;
            Hide();
            Display(NSLOCTEXT("MulliganRecovery", "Restoring", "Restoring your checkpoint..."));
        }
        if (Phase == EPhase::Restoring && Plan.Map == DungeonMap && !RunCheckpoint::Restore(World, Plan.Checkpoint))
        {
            return;
        }
        if (Plan.bSteam)
        {
            const FString Election = Plan.Election.ToString(EGuidFormats::Digits);
            if (Phase == EPhase::Restoring)
            {
                Phase = EPhase::Publishing;
                Sessions->PublishRecoveredRoom(Election, Plan.Map == DungeonMap);
            }
            if (Sessions->bPublicationFailed)
            {
                Fail(NSLOCTEXT("MulliganRecovery", "PublishFailed", "Could not publish the restored room. Please host again."));
                return;
            }
            if (!Sessions->IsRecoveredRoomPublished(Election))
            {
                return;
            }
        }
        if (Rendezvous)
        {
            AnswerElection = Plan.Election;
            AnswerWorld = World;
            AnswerUntil = Now + 90;
        }
        UE_LOG(LogHostMigration, Log, TEXT("Replacement host ready. Restored %d bytes."), Plan.Checkpoint.Num());
    }
    else
    {
        return;
    }
    Phase = EPhase::Idle;
    Plan = {};
    Hide();
    Display(NSLOCTEXT("MulliganRecovery", "Restored", "Party recovered."));
    DismissAt = Now + 4;
}

void UHostMigrationSubsystem::DisarmForMenu()
{
    if (Phase == EPhase::Restoring || Phase == EPhase::Publishing)
    {
        CancelRecovery();
    }
    if (!IsRecovering())
    {
        Plan = {};
        SourceDriver.Reset();
        CloseRendezvous();
        if (DismissAt == 0)
        {
            Hide();
        }
    }
}

bool UHostMigrationSubsystem::Tick(float DeltaSeconds)
{
    UWorld* World = GetWorld();
    if (!World || !World->IsGameWorld() || World->bIsTearingDown)
    {
        return true;
    }
    const double Now = FPlatformTime::Seconds();
    if (DismissAt > 0 && Now >= DismissAt)
    {
        Hide();
    }
    if (IsRecovering())
    {
        Recover(World, Now);
        return true;
    }
    if (AnswerElection.IsValid())
    {
        if (AnswerWorld.Get() != World || Now >= AnswerUntil)
        {
            CloseRendezvous();
        }
        else
        {
            PumpRendezvous(Now);
        }
    }

    const FString Map = World->GetOutermost()->GetName();
    if (Map != DungeonMap && Map != HubMap)
    {
        Plan = {};
        SourceWorld.Reset();
        return true;
    }
    if (World->GetNetMode() == NM_ListenServer)
    {
        Publish(World, Now);
        return true;
    }
    if (World->GetNetMode() != NM_Client)
    {
        return true;
    }
    APlayerController* PC = GetGameInstance()->GetFirstLocalPlayerController(World);
    APSPlayerState* State = PC ? PC->GetPlayerState<APSPlayerState>() : nullptr;
    if (State && State != RegisteredPlayer.Get() && State->GetOwner() == PC)
    {
        State->ServerRegisterMigrationPort(FURL().Port);
        RegisteredPlayer = State;
    }
    UNetDriver* Driver = World->GetNetDriver();
    if (Driver && Driver->ServerConnection && Plan.Election.IsValid() && SourceWorld.Get() == World &&
        PC && PC->GetPawn() && IsPlaying(World))
    {
        const double Silence = Now - Driver->ServerConnection->LastReceiveRealtime;
        if (!Plan.bSteam && World->GetRealTimeSeconds() > 10 && !World->IsInSeamlessTravel())
        {
            Driver->ConnectionTimeout = FMath::Min(Driver->ConnectionTimeout, 15.f);
        }
        if (Silence > 4 && !Notice)
        {
            Display(NSLOCTEXT("MulliganRecovery", "Waiting", "Connection interrupted. Waiting for the host..."));
        }
        else if (Silence <= 4 && Notice && DismissAt == 0)
        {
            Hide();
        }
    }
    return true;
}
