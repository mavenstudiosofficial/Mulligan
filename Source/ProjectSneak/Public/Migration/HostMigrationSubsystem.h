#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "GameFramework/Actor.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "HostMigrationSubsystem.generated.h"

class APlayerState;
class UGameViewportClient;
class FSocket;
class STextBlock;
class UNetDriver;

// Owner-only channel. Only the elected backup receives the serialized run.
UCLASS(NotBlueprintable, Transient)
class AMigrationRelay : public AActor
{
    GENERATED_BODY()

public:
    AMigrationRelay();

    UFUNCTION(Client, Reliable)
    void ClientPrepareMigration(FGuid Election, bool bSuccessor, const FString& Endpoint,
        int32 Port, bool bSteam, int32 PeerCount, const TArray<uint8>& Checkpoint);

    FGuid LastElection;
    uint32 LastRevision = 0;
    double LastSentAt = 0;
};

UCLASS()
class PROJECTSNEAK_API UHostMigrationSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    void DisarmForMenu();
    void CancelRecovery();
    bool IsRecovering() const { return Phase != EPhase::Idle; }

private:
    friend class AMigrationRelay;
    friend class FSessionRetryTest;
    enum class EPhase : uint8 { Idle, WaitingForMenu, Electing, Starting, Restoring, Publishing, Joining };
    EPhase Phase = EPhase::Idle;

    struct FPlan
    {
        FGuid Election;
        FString Endpoint;
        FString Map;
        int32 Port = 0;
        int32 PeerCount = 0;
        bool bSteam = false;
        bool bSuccessor = false;
        TArray<uint8> Checkpoint;
        int32 BuildId = 1;
        int32 Capacity = 4;
        FString Mode = TEXT("Default");
        bool bPublicRoom = false;
        bool bAllowInvites = false;
        bool bHostClosed = false;
        double ReceivedAt = 0;
    };
    FPlan Plan;
    TWeakObjectPtr<UWorld> SourceWorld;
    TWeakObjectPtr<UNetDriver> SourceDriver;
    TWeakObjectPtr<APlayerState> RegisteredPlayer;
    TWeakObjectPtr<APlayerController> Successor;
    TMap<TWeakObjectPtr<APlayerController>, TWeakObjectPtr<AMigrationRelay>> Channels;
    uint32 Revision = 0;
    double NextCapture = 0;
    double NextPoll = 0;
    double Deadline = 0;
    bool bWitness = false;
    double NextSnapshot = 0;
    double LastGoodCapture = 0;
    bool bCaptureExpired = false;
    bool bSearching = false;
    FSocket* Rendezvous = nullptr;
    // The last election remains available for reconnects while the new host plays.
    FGuid AnswerElection;
    double AnswerUntil = 0;
    TWeakObjectPtr<UWorld> AnswerWorld;

    FTSTicker::FDelegateHandle TickHandle;
    TSharedPtr<STextBlock> Notice;
    TWeakObjectPtr<UGameViewportClient> NoticeViewport;
    double DismissAt = 0;

    bool Tick(float DeltaSeconds);
    void Publish(UWorld* World, double Now);
    void Recover(UWorld* World, double Now);
    void OnFailure(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type Failure, const FString& Reason);
    void Fail(const FText& Reason = FText::GetEmpty());
    void Display(const FText& Text);
    void Hide();
    bool OpenRendezvous();
    void CloseRendezvous();
    bool PumpRendezvous(double Now);
};
