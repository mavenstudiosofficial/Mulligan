#include "Data/LocalProfileSubsystem.h"
#include "Data/PSSaveGame.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "PSPlayerState/PSPlayerState.h"
#include "UI/LocalProfileWidget.h"
#include "UObject/UObjectGlobals.h"

void ULocalProfileSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	const ULocalPlayer* LocalPlayer = GetLocalPlayer();
	UGameInstance* GameInstance = LocalPlayer->GetGameInstance();
	TSet<int32> OccupiedSeats;
	for (const ULocalPlayer* Other : GameInstance->GetLocalPlayers())
	{
		if (Other && Other != LocalPlayer)
		{
			if (const ULocalProfileSubsystem* Profiles = Other->GetSubsystem<ULocalProfileSubsystem>())
			{
				OccupiedSeats.Add(Profiles->Seat);
			}
		}
	}

	// Hold the seat for the lifetime of this local player, including map travel.
	Seat = 0;
	while (OccupiedSeats.Contains(Seat))
	{
		++Seat;
	}

	const FString SelectionSlot = GetSelectionSlot();
	if (UGameplayStatics::DoesSaveGameExist(SelectionSlot, 0))
	{
		const UPSLocalProfileSelection* Selection =
			Cast<UPSLocalProfileSelection>(UGameplayStatics::LoadGameFromSlot(SelectionSlot, 0));
		if (Selection && !GetProfileSlot(Selection->ProfileIndex).IsEmpty())
		{
			ActiveProfile = Selection->ProfileIndex;
		}
	}
	MapLoadedHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &ThisClass::OnMapLoaded);
	PreClientTravelHandle = GameInstance->OnNotifyPreClientTravel().AddUObject(this, &ThisClass::OnPreClientTravel);
}

void ULocalProfileSubsystem::Deinitialize()
{
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(MapLoadedHandle);
	if (UGameInstance* GameInstance = GetLocalPlayer()->GetGameInstance())
	{
		GameInstance->OnNotifyPreClientTravel().Remove(PreClientTravelHandle);
	}
	if (LocalPlayMenu)
	{
		LocalPlayMenu->RemoveFromParent();
		LocalPlayMenu = nullptr;
	}
	Super::Deinitialize();
}

void ULocalProfileSubsystem::OnPreClientTravel(const FString& /*PendingURL*/, ETravelType /*TravelType*/, bool /*bIsSeamlessTravel*/)
{
	APlayerController* Controller = GetLocalPlayer()->PlayerController;
	if (Controller && Controller->GetNetMode() == NM_Client)
	{
		if (APSPlayerState* State = Controller->GetPlayerState<APSPlayerState>())
		{
			State->CacheOwningClientDeckBeforeTravel();
		}
	}
}

void ULocalProfileSubsystem::OnMapLoaded(UWorld* World)
{
	if (!World || World->GetGameInstance() != GetLocalPlayer()->GetGameInstance())
	{
		return;
	}
	if (LocalPlayMenu)
	{
		LocalPlayMenu->RemoveFromParent();
		LocalPlayMenu = nullptr;
	}
	if (UGameplayStatics::GetCurrentLevelName(World) != TEXT("Lvl_StartUpMenu"))
	{
		return;
	}

	TravelProgress.Reset();
	if (Seat == 0 && World->GetNetMode() == NM_Standalone)
	{
		if (APlayerController* Controller = GetLocalPlayer()->GetPlayerController(World))
		{
			LocalPlayMenu = CreateWidget<ULocalPlayMenuWidget>(Controller);
			if (LocalPlayMenu)
			{
				LocalPlayMenu->AddToViewport(90);
			}
		}
	}
}

void ULocalProfileSubsystem::CacheTravelProgress(const FPlayerSave& Save, const FPlayerSetting& Setting)
{
	TravelProgress = FLocalProfileProgress{Save, Setting};
}

bool ULocalProfileSubsystem::HasRestoredClientDeck(const UWorld* World) const
{
	return World && RestoredClientDeckWorld.Get() == World;
}

void ULocalProfileSubsystem::MarkClientDeckRestored(UWorld* World)
{
	RestoredClientDeckWorld = World;
}

FString ULocalProfileSubsystem::GetProfileSlot(int32 ProfileIndex) const
{
	if (Seat == INDEX_NONE || ProfileIndex < 0 || ProfileIndex >= ProfileCount)
	{
		return {};
	}
	if (Seat == 0 && ProfileIndex == 0)
	{
		return TEXT("save00");
	}
	return FString::Printf(TEXT("local_player_%d_profile_%d"), Seat + 1, ProfileIndex + 1);
}

FString ULocalProfileSubsystem::GetSelectionSlot() const
{
	return FString::Printf(TEXT("local_player_%d_selection"), Seat + 1);
}

bool ULocalProfileSubsystem::SetActiveProfile(int32 ProfileIndex)
{
	if (GetProfileSlot(ProfileIndex).IsEmpty())
	{
		return false;
	}
	UPSLocalProfileSelection* Selection = NewObject<UPSLocalProfileSelection>();
	Selection->ProfileIndex = ProfileIndex;
	if (!UGameplayStatics::SaveGameToSlot(Selection, GetSelectionSlot(), 0))
	{
		return false;
	}
	ActiveProfile = ProfileIndex;
	TravelProgress.Reset();
	return true;
}
