#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ArtifactRecovery.generated.h"

class AController;
class AGameModeBase;
class AProjectSneakCharacter;
class UCard;

/** One party objective per dungeon run. Ownership stays on the server even when a pawn leaves. */
UCLASS()
class UArtifactRecovery final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    static uint8 Capture(const UWorld* World);
    static void Restore(UWorld* World, uint8 ArtifactFloor, uint8 HighestVisitedFloor = 0);

    void RecordPickup(AProjectSneakCharacter& Player, const UCard& Card);
    void ForgetPickup(AProjectSneakCharacter& Player, bool bLeaving = false);
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

private:
    void HandleLogout(AGameModeBase* Mode, AController* Exiting);
    void Recover();
    void PlacePickup();
    void CheckMoonBellApproach();

    TWeakObjectPtr<AActor> MoonBell;
    TSet<TWeakObjectPtr<APlayerController>> NearMoonBell;
    FTimerHandle MoonBellTimer;

    uint8 ObjectiveFloor = 0;
    TWeakObjectPtr<AController> Carrier;
    TWeakObjectPtr<AActor> DroppedPickup;
    TWeakObjectPtr<ULevel> DroppedLevel;
    FTimerHandle PlacementTimer;
};
