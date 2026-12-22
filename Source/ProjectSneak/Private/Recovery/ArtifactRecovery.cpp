#include "Recovery/ArtifactRecovery.h"

#include "Card/Card.h"
#include "DungeonCheckpoint.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GAS/SharedAttributeSet.h"
#include "ProjectSneakCharacter.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "PSPlayerState/PSPlayerState.h"
#include "TimerManager.h"

namespace
{
    // The pickup Blueprints live in the persistent level, even when their floor is unloaded.
    const TCHAR* const ObjectiveClasses[] = {
        TEXT("/Game/ProjectSneak/Blueprints/Items/BP_Pickup_Artiface.BP_Pickup_Artiface_C"),
        TEXT("/Game/ProjectSneak/Blueprints/Items/BP_Pickup_Artiface_Floor2.BP_Pickup_Artiface_Floor2_C"),
        TEXT("/Game/ProjectSneak/Blueprints/Items/BP_Pickup_Artiface_Floor3.BP_Pickup_Artiface_Floor3_C")
    };

    bool IsActiveDungeon(UWorld* World)
    {
        const AProjectSneakGameStateBase* State = World ? World->GetGameState<AProjectSneakGameStateBase>() : nullptr;
        return State && State->HasAuthority() && State->IsDungeonRun() && !State->IsRunRewardFinalized();
    }

    ULevel* VisibleFloor(UWorld& World)
    {
        for (ULevelStreaming* Stream : World.GetStreamingLevels())
        {
            if (!Stream || !Stream->IsLevelVisible() || !Stream->ShouldBeVisible())
            {
                continue;
            }
            const FString& Name = Stream->GetWorldAssetPackageName();
            if (Name.EndsWith(TEXT("Lvl_DungeonFloor_1")) || Name.EndsWith(TEXT("Lvl_DungeonFloor_2"))
                || Name.EndsWith(TEXT("Lvl_DungonFloor_3")))
            {
                return Stream->GetLoadedLevel();
            }
        }
        return nullptr;
    }
}

void UArtifactRecovery::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    if (!IsActiveDungeon(&World))
    {
        return;
    }
    // Track only the initial pedestal. Recovered drops no longer offer a choice.
    if (UClass* BellClass = FindObject<UClass>(nullptr, ObjectiveClasses[0]))
    {
        for (TActorIterator<AActor> It(&World, BellClass); It; ++It)
        {
            if (It->GetClass() == BellClass && It->GetLevel() == World.PersistentLevel)
            {
                MoonBell = *It;
                World.GetTimerManager().SetTimer(MoonBellTimer, this, &ThisClass::CheckMoonBellApproach, 0.2f, true);
                break;
            }
        }
    }
}

void UArtifactRecovery::CheckMoonBellApproach()
{
    if (!MoonBell.IsValid() || ObjectiveFloor || !IsActiveDungeon(GetWorld()))
    {
        GetWorld()->GetTimerManager().ClearTimer(MoonBellTimer);
        NearMoonBell.Reset();
        return;
    }
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        APlayerController* PC = It->Get();
        AProjectSneakCharacter* Pawn = PC ? PC->GetPawn<AProjectSneakCharacter>() : nullptr;
        if (!Pawn || FRunRosterCheckpoint::IsGhost(*Pawn) || Pawn->GetDistanceTo(MoonBell.Get()) > 850.f)
        {
            NearMoonBell.Remove(PC);
        }
        else if (!NearMoonBell.Contains(PC) && Pawn->GetDistanceTo(MoonBell.Get()) <= 650.f)
        {
            if (APSPlayerState* State = PC->GetPlayerState<APSPlayerState>())
            {
                NearMoonBell.Add(PC);
                State->ClientShowMoonBellObjective(false);
            }
        }
    }
}

void APSPlayerState::ClientShowMoonBellObjective_Implementation(bool bCollected)
{
    if (auto* Sessions = Cast<UPSGameInstance_AdvSessions>(GetGameInstance()))
    {
        const FText Message = bCollected
            ? NSLOCTEXT("Dungeon", "MoonBellTaken", "Moon Bell taken. The elevator is locked.\nBring the bell back to the entrance on Floor 1 to escape.")
            : NSLOCTEXT("Dungeon", "MoonBellChoice", "Taking the Moon Bell locks the elevator.\nTo descend, leave the bell and gather everyone at the lever.");
        Sessions->ShowSessionNotice(Message.ToString());
        UE_LOG(LogTemp, Log, TEXT("Moon Bell objective: %s"), bCollected ? TEXT("extract") : TEXT("choose"));
    }
}

void UArtifactRecovery::RecordPickup(AProjectSneakCharacter& Player, const UCard& Card)
{
    // BP_PickupBase grants the card before destroying the placed pickup.
    for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(ObjectiveClasses)); ++Index)
    {
        const UClass* PickupClass = FindObject<UClass>(nullptr, ObjectiveClasses[Index]);
        const FClassProperty* CardRef = PickupClass ? FindFProperty<FClassProperty>(PickupClass, TEXT("CardRef")) : nullptr;
        if (CardRef && CardRef->GetObjectPropertyValue_InContainer(PickupClass->GetDefaultObject()) == Card.GetClass())
        {
            if (Index == 0 && !ObjectiveFloor)
            {
                for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
                {
                    if (APSPlayerState* State = It->IsValid() ? It->Get()->GetPlayerState<APSPlayerState>() : nullptr)
                    {
                        State->ClientShowMoonBellObjective(true);
                    }
                }
            }
            ObjectiveFloor = Index + 1;
            Carrier = Player.GetController();
            DroppedPickup.Reset();
            DroppedLevel.Reset();
            GetWorld()->GetTimerManager().ClearTimer(PlacementTimer);
            if (!FGameModeEvents::OnGameModeLogoutEvent().IsBoundToObject(this))
            {
                FGameModeEvents::OnGameModeLogoutEvent().AddUObject(this, &UArtifactRecovery::HandleLogout);
            }
            return;
        }
    }
}

void UArtifactRecovery::ForgetPickup(AProjectSneakCharacter& Player, bool bLeaving)
{
    if (Carrier.IsValid() && Carrier.Get() == Player.GetController() && IsActiveDungeon(GetWorld()))
    {
        // Prefer the releasing player for a deliberate handoff. When dead or
        // leaving, defer placement until a surviving player is on stable ground.
        if (!bLeaving)
        {
            PlacePickup();
        }
        Recover();
    }
}

void UArtifactRecovery::HandleLogout(AGameModeBase* Mode, AController* Exiting)
{
    // UE destroys the pawn before broadcasting logout. Compare object identity even
    // if the exiting controller is already marked for destruction.
    if (Mode && Mode->GetWorld() == GetWorld() && ObjectiveFloor && Exiting
        && Carrier.HasSameIndexAndSerialNumber(TWeakObjectPtr<AController>(Exiting)) && IsActiveDungeon(GetWorld()))
    {
        Recover();
    }
}

uint8 UArtifactRecovery::Capture(const UWorld* World)
{
    const UArtifactRecovery* Recovery = World ? World->GetSubsystem<UArtifactRecovery>() : nullptr;
    return Recovery ? Recovery->ObjectiveFloor : 0;
}

void UArtifactRecovery::Restore(UWorld* World, uint8 ArtifactFloor, uint8 HighestVisitedFloor)
{
    if (!IsActiveDungeon(World) || ArtifactFloor > UE_ARRAY_COUNT(ObjectiveClasses)
        || HighestVisitedFloor > UE_ARRAY_COUNT(ObjectiveClasses))
    {
        return;
    }

    UArtifactRecovery* Recovery = World->GetSubsystem<UArtifactRecovery>();
    if (!Recovery || Recovery->ObjectiveFloor)
    {
        return;
    }
    // A migrated world starts with fresh pedestals. Earlier floors were already
    // passed and the carried item must not also be available at its pedestal.
    const int32 HighestFloor = HighestVisitedFloor ? HighestVisitedFloor
        : FDungeonCheckpoint::CurrentFloor(*World->GetGameState<AProjectSneakGameStateBase>());
    const int32 Consumed = FMath::Max<int32>(ArtifactFloor, HighestFloor - 1);
    for (int32 Index = 0; Index < Consumed; ++Index)
    {
        if (UClass* Original = FindObject<UClass>(nullptr, ObjectiveClasses[Index]))
        {
            for (TActorIterator<AActor> It(World, Original); It; ++It)
            {
                if (It->GetClass() == Original)
                {
                    It->Destroy();
                }
            }
        }
    }
    if (ArtifactFloor)
    {
        Recovery->ObjectiveFloor = ArtifactFloor;
        Recovery->Recover();
    }
}

void UArtifactRecovery::Recover()
{
    Carrier.Reset();
    GetWorld()->GetTimerManager().SetTimer(PlacementTimer, this, &UArtifactRecovery::PlacePickup, 0.35f, true);
}

void UArtifactRecovery::PlacePickup()
{
    UWorld* World = GetWorld();
    if (!ObjectiveFloor || !IsActiveDungeon(World))
    {
        World->GetTimerManager().ClearTimer(PlacementTimer);
        return;
    }

    ULevel* Level = VisibleFloor(*World);
    if (!Level || (DroppedPickup.IsValid() && DroppedLevel.Get() == Level))
    {
        return;
    }

    for (auto It = World->GetPlayerControllerIterator(); It; ++It)
    {
        const APlayerController* PC = It->Get();
        const AProjectSneakCharacter* Player = PC ? Cast<AProjectSneakCharacter>(PC->GetPawn()) : nullptr;
        if ((Carrier.IsValid() && PC != Carrier.Get()) || !IsValid(Player)
            || (Player->SharedAttributeSet && Player->SharedAttributeSet->GetHealth() <= 0.f)
            || !Player->GetCharacterMovement()->IsMovingOnGround()
            || Player->GetClass()->GetFName() != TEXT("BP_Player_C"))
        {
            continue;
        }

        const FVector Origin = Player->GetActorLocation();
        // The player can be facing the shut elevator. Try both sides and behind
        // before retrying later, never place the collectible inside their capsule.
        FCollisionQueryParams Params(SCENE_QUERY_STAT(ArtifactRecovery), false, Player);
        if (DroppedPickup.IsValid())
        {
            Params.AddIgnoredActor(DroppedPickup.Get());
        }
        const FVector Forward = Player->GetActorForwardVector();
        const FVector Right = Player->GetActorRightVector();
        FVector Position = Origin;
        for (const FVector& Direction : { Forward, Right, -Right, -Forward })
        {
            const FVector Candidate = Origin + Direction * 95.0;
            if (!World->SweepTestByChannel(Origin, Candidate, FQuat::Identity, ECC_Visibility,
                FCollisionShape::MakeSphere(18.f), Params))
            {
                Position = Candidate;
                break;
            }
        }
        if (Position == Origin)
        {
            continue;
        }
        AActor* Pickup = DroppedPickup.Get();
        if (Pickup)
        {
            Pickup->SetActorLocation(Position, false, nullptr, ETeleportType::TeleportPhysics);
            Pickup->ForceNetUpdate();
        }
        else
        {
            // Use the existing replicated pickup, card, art and escape feedback.
            // Its default lever list is empty. The original lever already locked.
            UClass* Class = LoadClass<AActor>(nullptr, ObjectiveClasses[ObjectiveFloor - 1]);
            if (!Class)
            {
                return;
            }
            FActorSpawnParameters Spawn;
            Spawn.OverrideLevel = World->PersistentLevel;
            Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Pickup = World->SpawnActor<AActor>(Class, Position, FRotator::ZeroRotator, Spawn);
            if (!Pickup)
            {
                return;
            }
            DroppedPickup = Pickup;
        }
        DroppedLevel = Level;
        return;
    }
}

void UArtifactRecovery::Deinitialize()
{
    GetWorld()->GetTimerManager().ClearTimer(MoonBellTimer);
    FGameModeEvents::OnGameModeLogoutEvent().RemoveAll(this);
    GetWorld()->GetTimerManager().ClearTimer(PlacementTimer);
    Super::Deinitialize();
}
