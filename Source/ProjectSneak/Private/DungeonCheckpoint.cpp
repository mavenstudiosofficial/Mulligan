#include "DungeonCheckpoint.h"

#include "Engine/LevelScriptActor.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace DungeonResume
{
	constexpr int32 MaxHistoryBytes = 160 * 1024;
	constexpr TCHAR ChestPath[] = TEXT("/Game/ProjectSneak/Blueprints/Interactables/BP_Chest.BP_Chest_C");
	constexpr TCHAR KeyPath[] = TEXT("/Game/ProjectSneak/Blueprints/Interactables/BP_KeyPilePickUp.BP_KeyPilePickUp_C");
	constexpr TCHAR DoorPath[] = TEXT("/Game/ProjectSneak/Blueprints/Environment/BP_LockedDoor.BP_LockedDoor_C");

	bool Flag(const UObject* Object, FName Key)
	{
		const FBoolProperty* Property = FindFProperty<FBoolProperty>(Object->GetClass(), Key);
		return Property && Property->GetPropertyValue_InContainer(Object);
	}

	void SetFlag(UObject* Object, FName Key, bool bEnabled)
	{
		if (const FBoolProperty* Property = FindFProperty<FBoolProperty>(Object->GetClass(), Key))
		{
			Property->SetPropertyValue_InContainer(Object, bEnabled);
		}
	}

	// The level script's door and floor references are authored in these events.
	// Reuse the real streaming path, without replaying a pickup, revival or lever cost.
	bool Call(AActor* Actor, FName Action)
	{
		UFunction* Function = Actor->FindFunction(Action);
		if (!Function)
		{
			return false;
		}
		FStructOnScope Params(Function);
		Actor->ProcessEvent(Function, Params.GetStructMemory());
		return true;
	}

	struct FRoom
	{
		AActor* Handler = nullptr;
		AActor* Gates[2] = {};
		FMapProperty* History = nullptr;

		bool Ready(UWorld* World)
		{
			ALevelScriptActor* Script = World->GetLevelScriptActor();
			if (!Script || !Script->HasActorBegunPlay() || !Flag(Script, TEXT("DidInitialize")))
			{
				return false;
			}
			// The master sets CurrentFloor before its initial LoadStreamLevel.
			// Do not save the empty room or race that latent load on a successor.
			const FSoftObjectProperty* Floor = FindFProperty<FSoftObjectProperty>(Script->GetClass(), TEXT("CurrentFloor"));
			if (!Floor) return false;
			const FName Package = Floor->GetPropertyValue_InContainer(Script).GetUniqueID().GetLongPackageFName();
			if (!World->GetStreamingLevels().ContainsByPredicate([Package](const ULevelStreaming* Level)
			{
				return Level && Level->GetWorldAssetPackageFName() == Package && Level->IsLevelVisible();
			}))
			{
				return false;
			}
			for (AActor* Actor : World->PersistentLevel->Actors)
			{
				if (!IsValid(Actor))
				{
					continue;
				}
				if (Actor->GetClass()->GetFName() == TEXT("BP_DungeonHandler_C"))
				{
					Handler = Actor;
				}
				else if (Actor->GetClass()->GetFName() == TEXT("BP_Lever_Transition_C"))
				{
					if (Flag(Actor, TEXT("TransitionInProgress")))
					{
						return false;
					}
					Gates[Gates[0] ? 1 : 0] = Actor;
				}
			}
			if (!Gates[1] || !Handler)
			{
				return false;
			}
			if (Gates[0]->GetActorLocation().Z < Gates[1]->GetActorLocation().Z)
			{
				Swap(Gates[0], Gates[1]);
			}
			History = FindFProperty<FMapProperty>(Handler->GetClass(), TEXT("SavedLevelData"));
			return History && History->KeyProp->IsA<FNameProperty>() && History->ValueProp->IsA<FStructProperty>();
		}

		// S_LevelSaveData holds names, thresholds, door flags and difficulty.
		// FNames have process-local indices and must cross hosts as strings.
		bool SerializeHistory(FArchive& Stream) const
		{
			FNameAsStringProxyArchive Archive(Stream);
			Archive.SetWantBinaryPropertySerialization(true);
			FStructuredArchiveFromArchive Adapter(Archive);
			History->SerializeItem(Adapter.GetSlot(), History->ContainerPtrToValuePtr<void>(Handler), nullptr);
			return !Archive.IsError() && !Stream.IsError();
		}

		uint8 FurthestFloor(uint8 Floor) const
		{
			FScriptMapHelper Map(History, History->ContainerPtrToValuePtr<void>(Handler));
			for (int32 I = 0; I < Map.GetMaxIndex(); ++I)
			{
				if (!Map.IsValidIndex(I)) continue;
				const FName Name = *reinterpret_cast<const FName*>(Map.GetKeyPtr(I));
				if (Name == TEXT("Lvl_DungonFloor_3")) return 3;
				if (Name == TEXT("Lvl_DungeonFloor_2") && Floor < 2) Floor = 2;
			}
			return Floor;
		}
	};

	void MoveParty(UWorld* World, AActor* Gate)
	{
		const FObjectPropertyBase* Volume = FindFProperty<FObjectPropertyBase>(Gate->GetClass(), TEXT("TransitionVolume"));
		AActor* Chamber = Volume ? Cast<AActor>(Volume->GetObjectPropertyValue_InContainer(Gate)) : nullptr;
		if (!IsValid(Chamber))
		{
			return;
		}
		FVector Center, Extent;
		Chamber->GetActorBounds(false, Center, Extent);
		int32 Index = 0;
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Controller = It->Get();
			if (APawn* Pawn = Controller ? Controller->GetPawn() : nullptr)
			{
				Pawn->SetActorLocation(Center + FVector(0., 110. * Index++, 0.), false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
	}

	void PlaceAtStarts(UWorld* World)
	{
		TArray<APlayerStart*> Starts;
		for (TActorIterator<APlayerStart> It(World); It; ++It)
		{
			Starts.Add(*It);
		}
		int32 Index = 0;
		for (auto It = World->GetPlayerControllerIterator(); It && Index < Starts.Num(); ++It)
		{
			APlayerController* Controller = It->Get();
			if (APawn* Pawn = Controller ? Controller->GetPawn() : nullptr)
			{
				APlayerStart* Start = Starts[Index++];
				Pawn->SetActorLocation(Start->GetActorLocation(), false, nullptr, ETeleportType::TeleportPhysics);
				Controller->SetControlRotation(Start->GetActorRotation());
			}
		}
	}
}

int32 FDungeonCheckpoint::CurrentFloor(const AProjectSneakGameStateBase& State)
{
	UWorld* World = State.GetWorld();
	const ALevelScriptActor* Master = World ? World->GetLevelScriptActor() : nullptr;
	if (!Master)
	{
		return 0;
	}
	const FSoftObjectProperty* Current = FindFProperty<FSoftObjectProperty>(Master->GetClass(), TEXT("CurrentFloor"));
	if (!Current)
	{
		return 0;
	}
	const FString Name = Current->GetPropertyValue_InContainer(Master).GetUniqueID().GetAssetName();
	if (Name == TEXT("Lvl_DungeonFloor_1")) return 1;
	if (Name == TEXT("Lvl_DungeonFloor_2")) return 2;
	if (Name == TEXT("Lvl_DungonFloor_3")) return 3;
	return 0;
}

bool FDungeonCheckpoint::Capture(AProjectSneakGameStateBase& State, FDungeonCheckpoint& Out)
{
	using namespace DungeonResume;
	UWorld* World = State.GetWorld();
	const int32 Current = CurrentFloor(State);
	FRoom Room;
	if (!State.HasAuthority() || State.IsRunRewardFinalized() || !Current || !Room.Ready(World))
	{
		return false;
	}

	FDungeonCheckpoint Snapshot;
	Snapshot.Floor = static_cast<uint8>(Current);
	Snapshot.HighestVisitedFloor = Room.FurthestFloor(Snapshot.Floor);
	Snapshot.WaterLevel = State.DungeonWater.Level;
	Snapshot.WaterLeversOn = State.DungeonWater.LeversOn;
	Snapshot.Disturbance = State.Disturbance;
	Snapshot.DisturbanceBlock = State.DisturbanceBlock;
	Snapshot.Alert = State.Alert;
	Snapshot.Noise = State.Noise;
	Snapshot.NoiseElapsed = FMath::Min(State.TimeSinceLastNoiseAddedSeconds, FMath::Max(0.f, State.NoiseDecayStartDelaySeconds));
	Snapshot.bNoiseAdded = State.bNoiseAddedSinceLastBroadcast;
	Snapshot.Instability = State.Instability;
	for (int32 I = 0; I < 2; ++I)
	{
		if (!Flag(Room.Gates[I], TEXT("CanFlip")))
		{
			Snapshot.LockedGates |= 1 << I;
		}
	}

	const UClass* Doors = FindObject<UClass>(nullptr, DoorPath);
	const UClass* ChestsClass = FindObject<UClass>(nullptr, ChestPath);
	const UClass* KeysClass = FindObject<UClass>(nullptr, KeyPath);
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (Doors && Actor->IsA(Doors) && Flag(Actor, TEXT("DoSave")) && Flag(Actor, TEXT("IsOpen")))
		{
			Snapshot.OpenDoors.Add(Actor->GetFName());
		}
		else if (Actor->GetClass() == ChestsClass)
		{
			FMigratingChest& Chest = Snapshot.Chests.AddDefaulted_GetRef();
			Chest.Transform = Actor->GetActorTransform();
			Chest.bOpened = Flag(Actor, TEXT("IsOpen"));
			Chest.bHasKey = Flag(Actor, TEXT("HasKey"));
		}
		else if (Actor->GetClass() == KeysClass)
		{
			Snapshot.DroppedKeys.Add(Actor->GetActorLocation());
		}
	}
	FMemoryWriter Writer(Snapshot.SavedFloors);
	if (!Room.SerializeHistory(Writer) || Snapshot.SavedFloors.Num() > MaxHistoryBytes)
	{
		return false;
	}
	Out = MoveTemp(Snapshot);
	return true;
}

bool FDungeonCheckpoint::Restore(AProjectSneakGameStateBase& State, const FDungeonCheckpoint& Checkpoint)
{
	using namespace DungeonResume;
	UWorld* World = State.GetWorld();
	if (!State.HasAuthority() || !World || State.bInvalidDungeonCheckpoint) return false;
	if (State.bAppliedDungeonCheckpoint) return true;
	const auto Reject = [&State]()
	{
		State.bInvalidDungeonCheckpoint = true;
		UE_LOG(LogTemp, Error, TEXT("Migration rejected an invalid dungeon checkpoint or missing room definition"));
		return false;
	};
	if (Checkpoint.Floor < 1 || Checkpoint.Floor > 3 || Checkpoint.HighestVisitedFloor < Checkpoint.Floor
		|| Checkpoint.HighestVisitedFloor > 3
		|| Checkpoint.WaterLevel > 3 || Checkpoint.WaterLeversOn > 7 || Checkpoint.LockedGates > 3
		|| Checkpoint.SavedFloors.IsEmpty() || Checkpoint.SavedFloors.Num() > MaxHistoryBytes
		|| Checkpoint.DisturbanceBlock < 0 || Checkpoint.Disturbance < 0.f || !FMath::IsFinite(Checkpoint.Alert)
		|| !FMath::IsFinite(Checkpoint.Noise) || Checkpoint.Noise < 0.f
		|| !FMath::IsFinite(Checkpoint.NoiseElapsed) || Checkpoint.NoiseElapsed < 0.f
		|| Checkpoint.Chests.Num() > 512 || Checkpoint.DroppedKeys.Num() > 512 || !FMath::IsFinite(Checkpoint.Disturbance))
	{
		return Reject();
	}
	for (const FMigratingChest& Chest : Checkpoint.Chests)
	{
		if (!Chest.Transform.IsValid()) return Reject();
	}
	for (const FVector& Position : Checkpoint.DroppedKeys)
	{
		if (Position.ContainsNaN()) return Reject();
	}
	const int32 Current = CurrentFloor(State);
	FRoom Room;
	if (!Current || Current > Checkpoint.Floor || !Room.Ready(World))
	{
		return false;
	}

	// Install before floor 2 BeginPlay, which initializes both the visible surface
	// and its rescue volumes from this snapshot.
	State.DungeonWater.Level = Checkpoint.WaterLevel;
	State.DungeonWater.LeversOn = Checkpoint.WaterLeversOn;
	State.ForceNetUpdate();
	if (Current < Checkpoint.Floor)
	{
		MoveParty(World, Room.Gates[Current - 1]);
		if (!Call(World->GetLevelScriptActor(), Current == 1 ? TEXT("TransitionOneToTwo") : TEXT("TransitionTwoToThree"))
			|| !Flag(Room.Gates[0], TEXT("TransitionInProgress")))
		{
			return Reject();
		}
		return false;
	}

	// The master generated fresh room data while streaming to our checkpoint.
	// Replace its revisit history only now so its initializers still spawn props.
	FMemoryReader Reader(Checkpoint.SavedFloors);
	Reader.ArMaxSerializeSize = MaxHistoryBytes;
	if (!Room.SerializeHistory(Reader) || !Reader.AtEnd())
	{
		return Reject();
	}
	for (int32 I = 0; I < 2; ++I)
	{
		AActor* Gate = Room.Gates[I];
		const bool bOn = Current <= I + 1;
		if (Flag(Gate, TEXT("IsOn")) != bOn)
		{
			SetFlag(Gate, TEXT("IsOn"), bOn);
			Call(Gate, TEXT("UpdateVisuals"));
		}
		if (Checkpoint.LockedGates & (1 << I))
		{
			Call(Gate, TEXT("Lock"));
		}
		Gate->ForceNetUpdate();
	}

	UClass* ChestClass = LoadClass<AActor>(nullptr, ChestPath);
	UClass* KeyClass = LoadClass<AActor>(nullptr, KeyPath);
	UClass* DoorClass = LoadClass<AActor>(nullptr, DoorPath);
	if (!ChestClass || !KeyClass || !DoorClass)
	{
		return Reject();
	}
	TArray<AActor*> Generated;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (Actor->GetClass() == ChestClass || Actor->GetClass() == KeyClass)
		{
			Generated.Add(Actor);
		}
		else if (Actor->IsA(DoorClass) && Flag(Actor, TEXT("DoSave")) &&
			Checkpoint.OpenDoors.Contains(Actor->GetFName()) && !Flag(Actor, TEXT("IsOpen")))
		{
			Call(Actor, TEXT("OpenDoor"));
		}
	}
	for (AActor* Actor : Generated)
	{
		Actor->Destroy();
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.OverrideLevel = World->PersistentLevel;
	for (const FMigratingChest& Chest : Checkpoint.Chests)
	{
		if (AActor* Actor = World->SpawnActor<AActor>(ChestClass, Chest.Transform, Params))
		{
			if (Chest.bOpened) Call(Actor, TEXT("ForceEmptyOpen"));
			else if (Chest.bHasKey) Call(Actor, TEXT("GrantKey"));
		}
	}
	for (const FVector& Location : Checkpoint.DroppedKeys)
	{
		World->SpawnActor<AActor>(KeyClass, Location, FRotator::ZeroRotator, Params);
	}
	// Restoring an existing risk level must not spend protection or cross a
	// noise threshold again. Install all fields before notifying listeners.
	State.Disturbance = Checkpoint.Disturbance;
	State.DisturbanceBlock = Checkpoint.DisturbanceBlock;
	State.Alert = Checkpoint.Alert;
	State.Noise = State.NoiseClient = Checkpoint.Noise;
	State.TimeSinceLastNoiseAddedSeconds = Checkpoint.NoiseElapsed;
	State.bNoiseAddedSinceLastBroadcast = Checkpoint.bNoiseAdded;
	State.Instability = Checkpoint.Instability;
	State.OnRep_Disturbance();
	State.OnRep_DisturbanceBlock();
	State.OnRep_Alert();
	State.OnRep_Instability();
	State.Multicast_SetNoise(State.Noise);
	State.ForceNetUpdate();
	PlaceAtStarts(World);
	State.bAppliedDungeonCheckpoint = true;
	return true;
}
