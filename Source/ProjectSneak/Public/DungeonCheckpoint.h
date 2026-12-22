#pragma once

#include "CoreMinimal.h"
#include "DungeonCheckpoint.generated.h"

class AProjectSneakGameStateBase;

USTRUCT()
struct FMigratingChest
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform;

	UPROPERTY()
	bool bOpened = false;

	UPROPERTY()
	bool bHasKey = false;
};

// Data only. The new host resolves placed actors in its own dungeon world.
USTRUCT()
struct FDungeonCheckpoint
{
	GENERATED_BODY()

	UPROPERTY()
	uint8 Floor = 0;

	UPROPERTY()
	uint8 HighestVisitedFloor = 0;

	UPROPERTY()
	uint8 WaterLevel = 3;

	UPROPERTY()
	uint8 WaterLeversOn = 7;

	UPROPERTY()
	uint8 LockedGates = 0;

	UPROPERTY()
	float Disturbance = 0.f;

	UPROPERTY()
	int32 DisturbanceBlock = 0;

	UPROPERTY()
	float Alert = 0.f;

	UPROPERTY()
	float Noise = 0.f;

	UPROPERTY()
	float NoiseElapsed = 0.f;

	UPROPERTY()
	bool bNoiseAdded = false;

	UPROPERTY()
	int32 Instability = 0;

	UPROPERTY()
	TArray<FName> OpenDoors;

	UPROPERTY()
	TArray<FMigratingChest> Chests;

	UPROPERTY()
	TArray<FVector> DroppedKeys;

	UPROPERTY()
	TArray<uint8> SavedFloors;

	static int32 CurrentFloor(const AProjectSneakGameStateBase& State);
	static bool Capture(AProjectSneakGameStateBase& State, FDungeonCheckpoint& Out);
	// Called on the successor until the master finishes streaming the destination.
	static bool Restore(AProjectSneakGameStateBase& State, const FDungeonCheckpoint& Checkpoint);
};
