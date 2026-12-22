#pragma once

#include "Engine/EngineBaseTypes.h"
#include "PlayerSettingsTypes.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "LocalProfileSubsystem.generated.h"

class UCard;

// Local card instances are owned by the local player, not the server pawn.
// A server-issued run id keeps these snapshots separate from permanent presets.
struct FLocalRunCards
{
	FGuid RunId;
	TArray<TSoftClassPtr<UCard>> Deck;
	TArray<TSoftClassPtr<UCard>> Hand;
};

struct FLocalProfileProgress
{
	FPlayerSave Save;
	FPlayerSetting Setting;
};

UCLASS()
class ULocalProfileSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnProfileSaveCompleted, int32, bool);
	FOnProfileSaveCompleted OnProfileSaveCompleted;
	FLocalRunCards RunCards;
	// A replacement host initially opens a fresh world before its old floor is loaded.
	FLocalRunCards PreviousRunCards;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static constexpr int32 ProfileCount = 3;
	int32 GetActiveProfile() const { return ActiveProfile; }
	FString GetProfileSlot(int32 ProfileIndex) const;
	bool SetActiveProfile(int32 ProfileIndex);
	const TOptional<FLocalProfileProgress>& GetTravelProgress() const { return TravelProgress; }
	void CacheTravelProgress(const FPlayerSave& Save, const FPlayerSetting& Setting);
	bool HasRestoredClientDeck(const UWorld* World) const;
	void MarkClientDeckRestored(UWorld* World);

private:
	FString GetSelectionSlot() const;
	void OnMapLoaded(UWorld* World);
	void OnPreClientTravel(const FString& PendingURL, ETravelType TravelType, bool bIsSeamlessTravel);

	int32 Seat = INDEX_NONE;
	int32 ActiveProfile = 0;
	TOptional<FLocalProfileProgress> TravelProgress;
	FDelegateHandle MapLoadedHandle;
	FDelegateHandle PreClientTravelHandle;
	TWeakObjectPtr<UWorld> RestoredClientDeckWorld;

	UPROPERTY(Transient)
	TObjectPtr<class ULocalPlayMenuWidget> LocalPlayMenu;
};
