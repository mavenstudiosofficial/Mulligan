#include "PSGameState/ProjectSneakGameStateBase.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"

namespace
{
	AProjectSneakGameStateBase* WaterGameState(const AActor* Actor)
	{
		const UWorld* World = IsValid(Actor) ? Actor->GetWorld() : nullptr;
		return World ? World->GetGameState<AProjectSneakGameStateBase>() : nullptr;
	}
}

void AProjectSneakGameStateBase::InitializeDungeonWater(AActor* Basin, USceneComponent* Plane,
	USceneComponent* TargetLocation, FVector Empty, FVector Low, FVector Middle, FVector Full)
{
	AProjectSneakGameStateBase* State = WaterGameState(Basin);
	if (!State || !Plane || !TargetLocation)
	{
		return;
	}

	// ReceiveBeginPlay precedes initial overlaps. Move the surface and both attached
	// collision boxes before the lower gate can see the default, full basin.
	State->WaterBasin = Basin;
	State->WaterTarget = TargetLocation;
	State->WaterHeights[0] = Empty;
	State->WaterHeights[1] = Low;
	State->WaterHeights[2] = Middle;
	State->WaterHeights[3] = Full;
	if (State->HasAuthority())
	{
		Plane->SetRelativeLocation(State->WaterHeights[State->DungeonWater.Level]);
	}
	State->OnRep_DungeonWater();
}

void AProjectSneakGameStateBase::InitializeWaterLever(AActor* Lever, int32 LeverIndex,
	USceneComponent* HandleBase, double LeverAngle)
{
	AProjectSneakGameStateBase* State = WaterGameState(Lever);
	if (!State || !HandleBase || LeverIndex < 1 || LeverIndex > static_cast<int32>(UE_ARRAY_COUNT(State->WaterLevers)))
	{
		return;
	}

	const int32 Slot = LeverIndex - 1;
	State->WaterLevers[Slot] = Lever;
	if (State->HasAuthority())
	{
		FRotator Rotation = HandleBase->GetRelativeRotation();
		Rotation.Yaw = (State->DungeonWater.LeversOn & (1 << Slot)) ? LeverAngle : -LeverAngle;
		HandleBase->SetRelativeRotation(Rotation);
	}
	State->OnRep_DungeonWater();
}

void AProjectSneakGameStateBase::RecordWaterLever(AActor* Lever, int32 LeverIndex, bool bIsOn, int32 WaterLevel)
{
	AProjectSneakGameStateBase* State = WaterGameState(Lever);
	if (!State || !State->HasAuthority() || LeverIndex < 1 || LeverIndex > static_cast<int32>(UE_ARRAY_COUNT(State->WaterLevers))
		|| State->WaterLevers[LeverIndex - 1].Get() != Lever || WaterLevel < 0 || WaterLevel > 3)
	{
		return;
	}

	FDungeonWaterSnapshot& Snapshot = State->DungeonWater;
	const uint8 Bit = 1 << (LeverIndex - 1);
	Snapshot.Level = static_cast<uint8>(WaterLevel);
	Snapshot.LeversOn = bIsOn ? (Snapshot.LeversOn | Bit) : (Snapshot.LeversOn & ~Bit);
	State->ForceNetUpdate();
}

bool AProjectSneakGameStateBase::CanProcessWaterOverlap(AActor* Basin)
{
	return IsValid(Basin) && Basin->HasAuthority() && Basin->HasActorBegunPlay();
}

void AProjectSneakGameStateBase::OnRep_DungeonWater()
{
	// The boiler audio follows this marker. Derive it from the same replicated
	// level and locally authored heights, including when a guest joins mid-run.
	if (USceneComponent* Target = WaterTarget.Get())
	{
		Target->SetRelativeLocation(WaterHeights[DungeonWater.Level]);
	}

	// The streamed Blueprints already replicate the moving surface and handles.
	// Keep their corresponding logical fields in sync without replaying a flip.
	if (AActor* Basin = WaterBasin.Get())
	{
		if (const FIntProperty* LevelProperty = FindFProperty<FIntProperty>(Basin->GetClass(), TEXT("CurrentWaterLevel")))
		{
			LevelProperty->SetPropertyValue_InContainer(Basin, DungeonWater.Level);
		}
	}
	for (int32 Slot = 0; Slot < static_cast<int32>(UE_ARRAY_COUNT(WaterLevers)); ++Slot)
	{
		if (AActor* Lever = WaterLevers[Slot].Get())
		{
			if (const FBoolProperty* IsOn = FindFProperty<FBoolProperty>(Lever->GetClass(), TEXT("IsOn")))
			{
				IsOn->SetPropertyValue_InContainer(Lever, (DungeonWater.LeversOn & (1 << Slot)) != 0);
			}
		}
	}
}
