#include "Interactive/LobbyReadyDoor.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "PSPlayerState/PSPlayerState.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr float RosterRefreshInterval = 0.15f;
	const FName ReadyVolumeName(TEXT("LvLChangeCollider"));
	const FName GemSlotNames[] = {TEXT("Gem0"), TEXT("Gem1"), TEXT("Gem2"), TEXT("Gem3")};
}

ALobbyReadyDoor::ALobbyReadyDoor()
{
	bReplicates = true;
	bAlwaysRelevant = true;

	static const ConstructorHelpers::FObjectFinder<UMaterialInterface> Ready(
		TEXT("/Game/Art/Materials/Instances/Props/MI_SRS_BASE_Ready.MI_SRS_BASE_Ready"));
	static const ConstructorHelpers::FObjectFinder<UMaterialInterface> Unready(
		TEXT("/Game/Art/Materials/Instances/Props/MI_SRS_BASE_Ruby.MI_SRS_BASE_Ruby"));
	static const ConstructorHelpers::FObjectFinder<UMaterialInterface> Empty(
		TEXT("/Game/Art/Materials/Instances/Props/MI_SRS_BASE_Dead.MI_SRS_BASE_Dead"));
	ReadyMaterial = Ready.Object;
	UnreadyMaterial = Unready.Object;
	EmptyMaterial = Empty.Object;
}

void ALobbyReadyDoor::BeginPlay()
{
	ReadyVolume = FindObjectFast<UPrimitiveComponent>(this, ReadyVolumeName);
	for (const FName GemName : GemSlotNames)
	{
		GemSlots.Add(FindObjectFast<UStaticMeshComponent>(this, GemName));
	}

	Super::BeginPlay();
	OnRep_LobbyRoster();

	if (HasAuthority())
	{
		RefreshLobbyReadiness();
		// The GameState roster is restored over several ticks on seamless player arrival and departure.
		GetWorldTimerManager().SetTimer(RosterRefreshTimer, this, &ThisClass::RefreshLobbyReadiness,
			RosterRefreshInterval, true);
	}
}

void ALobbyReadyDoor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(RosterRefreshTimer);
	Super::EndPlay(EndPlayReason);
}

void ALobbyReadyDoor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ALobbyReadyDoor, LobbyRoster);
}

void ALobbyReadyDoor::RefreshLobbyReadiness()
{
	const UWorld* World = GetWorld();
	const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
	if (!HasAuthority() || !GameState)
	{
		return;
	}

	FLobbyReadyRoster CurrentRoster;
	for (const APlayerState* State : GameState->PlayerArray)
	{
		const APSPlayerState* Player = Cast<APSPlayerState>(State);
		if (!IsValid(Player) || Player->IsInactive() || Player->IsOnlyASpectator() || Player->IsABot())
		{
			continue;
		}

		++CurrentRoster.OccupiedPlayers;
		const APawn* Pawn = Player->GetPawn();
		if (Player->bIsReady && IsValid(Pawn) && ReadyVolume && ReadyVolume->IsOverlappingActor(Pawn))
		{
			++CurrentRoster.ReadyPlayers;
		}
	}

	if (LobbyRoster == CurrentRoster)
	{
		return;
	}

	LobbyRoster = CurrentRoster;
	OnRep_LobbyRoster();
	ForceNetUpdate();
}

bool ALobbyReadyDoor::AreAllLobbyPlayersReady() const
{
	return LobbyRoster.OccupiedPlayers > 0 && LobbyRoster.ReadyPlayers == LobbyRoster.OccupiedPlayers;
}

void ALobbyReadyDoor::OnRep_LobbyRoster()
{
	for (int32 Slot = 0; Slot < GemSlots.Num(); ++Slot)
	{
		UMaterialInterface* Material = Slot < LobbyRoster.OccupiedPlayers ? UnreadyMaterial : EmptyMaterial;
		if (Slot < LobbyRoster.ReadyPlayers)
		{
			Material = ReadyMaterial;
		}

		if (GemSlots[Slot] && Material)
		{
			GemSlots[Slot]->SetMaterial(0, Material);
		}
	}

	// An initial replication can arrive before Blueprint timelines are ready.
	if (HasActorBegunPlay())
	{
		OnLobbyReadinessChanged(LobbyRoster.ReadyPlayers, AreAllLobbyPlayersReady());
	}
}
