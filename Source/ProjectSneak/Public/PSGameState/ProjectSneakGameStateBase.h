// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "GameFramework/GameStateBase.h"
#include "RunRoster.h"
#include "ProjectSneakGameStateBase.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRiskFloatChanged, float, NewValue);

UENUM(BlueprintType)
enum class EProjectSneakRunEndReason : uint8
{
	None,
	Extraction,
	PartyWipe,
	ReturnToLobby
};

UENUM(BlueprintType)
enum class ERunFlowPhase : uint8
{
	Running,
	Summary,
	Returning
};

class APSPlayerState;
class USceneComponent;

// Persist independently switched levers while the master dungeon streams floors in and out.
USTRUCT()
struct FDungeonWaterSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	uint8 Level = 3;

	UPROPERTY()
	uint8 LeversOn = 7;
};

/**
 * 
 */
UCLASS()
class PROJECTSNEAK_API AProjectSneakGameStateBase : public AGameStateBase
{
	GENERATED_BODY()
	friend struct FDungeonCheckpoint;
	bool bAppliedDungeonCheckpoint = false;
	bool bInvalidDungeonCheckpoint = false;
	
public:
	AProjectSneakGameStateBase();

	UPROPERTY(ReplicatedUsing = OnRep_RunFlowPhase, BlueprintReadOnly, Category = "Run")
	ERunFlowPhase RunFlowPhase = ERunFlowPhase::Running;

	bool IsLocalRunHost(const APlayerController* Player) const;
	void PresentFinalizedRun();
	void PrepareLocalRunSummary(APlayerController& Player);

	UFUNCTION(BlueprintCallable, Category = "Run")
	bool RequestRunReturnToLobby(APlayerController* Requester);

	UPROPERTY(ReplicatedUsing = OnRep_RunEndReason, BlueprintReadOnly, Category = "Run")
	EProjectSneakRunEndReason RunEndReason = EProjectSneakRunEndReason::None;

	FSimpleMulticastDelegate OnRunEndReasonChanged;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Run")
	bool FinalizeRun(EProjectSneakRunEndReason Reason);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Run")
	void CheckForPartyWipe();

	virtual void RemovePlayerState(APlayerState* PlayerState) override;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Run", meta = (DefaultToSelf = "Source"))
	static void FinishRunFromExtraction(const AActor* Source);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Run", meta = (DefaultToSelf = "Source"))
	static void CheckRunAfterPlayerDeath(const AActor* Source);

	UFUNCTION(BlueprintPure, Category = "Run")
	bool IsRunRewardFinalized() const { return RunEndReason != EProjectSneakRunEndReason::None; }

	int32 CollectRunCoins(APSPlayerState& PlayerState, int32 CollectedCoins);
	bool IsDungeonRun() const;
	void SerializeRunRoster(FArchive& Ar);

	UFUNCTION(BlueprintCallable, Category = "Dungeon|Water")
	static void InitializeDungeonWater(AActor* Basin, USceneComponent* Plane, USceneComponent* TargetLocation,
		FVector Empty, FVector Low, FVector Middle, FVector Full);

	UFUNCTION(BlueprintCallable, Category = "Dungeon|Water")
	static void InitializeWaterLever(AActor* Lever, int32 LeverIndex, USceneComponent* HandleBase, double LeverAngle);

	UFUNCTION(BlueprintCallable, Category = "Dungeon|Water")
	static void RecordWaterLever(AActor* Lever, int32 LeverIndex, bool bIsOn, int32 WaterLevel);

	UFUNCTION(BlueprintPure, Category = "Dungeon|Water")
	static bool CanProcessWaterOverlap(AActor* Basin);

	UPROPERTY(ReplicatedUsing = OnRep_Alert, BlueprintReadOnly, Category = "Risk")
	float Alert = 0.0f;

	UPROPERTY(ReplicatedUsing = OnRep_Disturbance, BlueprintReadOnly, Category = "Risk")
	float Disturbance = 0.0f;

	UPROPERTY(BlueprintAssignable, Category = "Global Values")
	FOnRiskFloatChanged OnAlertChanged;

	UPROPERTY(BlueprintAssignable, Category = "Global Values")
	FOnRiskFloatChanged OnDisturbanceChanged;

	UPROPERTY(BlueprintAssignable, Category = "Global Values")
	FOnRiskFloatChanged OnDisturbanceBlockChanged;

	UPROPERTY(BlueprintAssignable, Category = "Global Values")
	FOnRiskFloatChanged OnNoiseChanged;

	UPROPERTY(BlueprintAssignable, Category = "Global Values")
	FOnRiskFloatChanged OnInstabilityChanged;

	void AddAlert_ServerAuth(float AddAlert);
	void SetAlert_ServerAuth(float NewAlert);

	void AddDisturbance_ServerAuth(float AddDisturbance);
	void SetDisturbance_ServerAuth(float NewDisturbance);
	
	// =================
	// DISTURBANCE BLOCK
	// =================
	UPROPERTY(ReplicatedUsing = OnRep_DisturbanceBlock, BlueprintReadOnly, Category = "Risk")
	int32 DisturbanceBlock = 0;

	void AddDisturbanceBlock_ServerAuth(int32 DistrubanceBlock);
	void SetDisturbanceBlock_ServerAuth(int32 DistrubanceBlock);

	UFUNCTION(BlueprintCallable, Category = "Risk")
	void AddDisturbanceBlock(int32 AddDisturbanceBlock);


	// =================
	// INSTABILITY
	// =================
	UPROPERTY(ReplicatedUsing = OnRep_Instability, BlueprintReadOnly, Category = "Risk")
	int32 Instability = 0;

	void AddInstability_ServerAuth(int32 AddInstability);
	void SetInstability_ServerAuth(int32 NewInstability);

	UFUNCTION(BlueprintCallable, Category = "Global")
	void AddInstability(int32 AddInstability);


	// ==========================
	// NOISE (manual replication)
	// ==========================

	// Server authoritative; NOT replicated.
	UPROPERTY(BlueprintReadOnly, Category = "Risk")
	float Noise = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Risk|Noise")
	float NoiseMax = 1000.0f;

	// What clients should read (set via multicast).
	UPROPERTY(BlueprintReadOnly, Category = "Risk")
	float NoiseClient = 0.0f;

	// Flat decay rate when nobody has added noise since the last tick.
	// Units: Noise units per second.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Risk|Noise")
	float NoiseDecayPerSecond = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Risk|Noise", meta = (ClampMin = "0.0"))
	float NoiseDecayStartDelaySeconds = 0.0f;

	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_SetNoise(float NewNoise);

	void SetNoise_ServerAuth(float NewNoise);
	void AddNoise_ServerAuth(float NoiseDelta);

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UPROPERTY(ReplicatedUsing = OnRep_DungeonWater, Transient)
	FDungeonWaterSnapshot DungeonWater;

	TWeakObjectPtr<AActor> WaterBasin;
	TWeakObjectPtr<USceneComponent> WaterTarget;
	FVector WaterHeights[4] = {};
	TWeakObjectPtr<AActor> WaterLevers[3];

	UFUNCTION()
	void OnRep_DungeonWater();

	UFUNCTION()
	void OnRep_RunFlowPhase();

	UFUNCTION()
	void OnRep_RunEndReason();

	void PauseGameplayForRunSummary();
	void ReleaseRunSummary();
	bool TickRunLobbyReturn(float RealDeltaTime);
	void TravelToRunLobby();

	FTSTicker::FDelegateHandle RunLobbyReturnTicker;
	double RunSummaryStartedAt = 0.0;
	bool bHostRequestedRunReturn = false;
	bool bRunAudioMuted = false;

	FTimerHandle RunRosterTimer;
	FTimerHandle PendingSettlementTimer;
	FGuid RunRosterId;
	bool bRewardRosterLocked = false;
	TArray<FRunRosterCheckpoint> RunRoster;
	void RefreshRunRoster();
	void LockRunRoster();
	TMap<FString, int64> RunCoinContributions;
	int64 RunCoinPot = 0;
	FRunArtifactBonus RunArtifactBonus;

	static constexpr float NoiseBroadcastIntervalSeconds = 0.240f;

	FTimerHandle NoiseBroadcastTimerHandle;
	bool bNoiseAddedSinceLastBroadcast = false;
	float TimeSinceLastNoiseAddedSeconds = 0.0f;

	float ConsumeDisturbanceBlockForIncrease(float RequestedIncrease);

	void BroadcastNoiseToClients();

	UFUNCTION()
	void HandleNoiseChanged(float NewValue);

protected:
	UFUNCTION()
	void OnRep_Alert();

	UFUNCTION()
	void OnRep_Disturbance();

	UFUNCTION()
	void OnRep_DisturbanceBlock();

	UFUNCTION()
	void OnRep_Instability();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};
