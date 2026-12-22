#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/Actor.h"
#include "LobbyReadyDoor.generated.h"

class UMaterialInterface;
class UPrimitiveComponent;
class UStaticMeshComponent;

USTRUCT(BlueprintType)
struct FLobbyReadyRoster
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	int32 OccupiedPlayers = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 ReadyPlayers = 0;

	bool operator==(const FLobbyReadyRoster& Other) const = default;
};

UCLASS(Abstract)
class PROJECTSNEAK_API ALobbyReadyDoor : public AActor
{
	GENERATED_BODY()

public:
	ALobbyReadyDoor();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Lobby|Readiness")
	void RefreshLobbyReadiness();

	UFUNCTION(BlueprintPure, Category = "Lobby|Readiness")
	bool AreAllLobbyPlayersReady() const;

	UFUNCTION(BlueprintImplementableEvent, Category = "Lobby|Readiness")
	void OnLobbyReadinessChanged(int32 ReadyPlayers, bool bEveryoneReady);

private:
	UFUNCTION()
	void OnRep_LobbyRoster();

	UPROPERTY(ReplicatedUsing = OnRep_LobbyRoster, BlueprintReadOnly, Category = "Lobby|Readiness", meta = (AllowPrivateAccess = true))
	FLobbyReadyRoster LobbyRoster;

	UPROPERTY(Transient)
	TObjectPtr<UPrimitiveComponent> ReadyVolume;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> GemSlots;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby|Readiness")
	TObjectPtr<UMaterialInterface> ReadyMaterial;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby|Readiness")
	TObjectPtr<UMaterialInterface> UnreadyMaterial;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby|Readiness")
	TObjectPtr<UMaterialInterface> EmptyMaterial;

	FTimerHandle RosterRefreshTimer;
};
