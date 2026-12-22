#include "ProjectSneakCharacter.h"

#include "Blueprint/UserWidget.h"
#include "Components/TimelineComponent.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"

namespace
{
    // WBP_PipeTransition starts its own fade on Construct and reverses at 1.3s.
    constexpr float PipeFadeSeconds = 1.3f;
    constexpr float PipeRecoverySeconds = 0.75f;
}

void AProjectSneakCharacter::StartPipeTravel(AActor* Traveler, FTransform Destination,
    TSubclassOf<UGameplayEffect> Stun, TSubclassOf<UUserWidget> Transition)
{
    AProjectSneakCharacter* Character = Cast<AProjectSneakCharacter>(Traveler);
    if (!IsValid(Character) || !Character->HasAuthority() || !Character->IsPlayerControlled()
        || Character->GetWorldTimerManager().IsTimerActive(Character->PipeTravelTimer))
    {
        return;
    }

    // Two players can use the same pipe during its fade. Keep both the latent
    // move and the exact effect to remove on the traveling character.
    if (UAbilitySystemComponent* ASC = Character->GetAbilitySystemComponent(); ASC && Stun)
    {
        Character->PipeStun = ASC->ApplyGameplayEffectToSelf(
            Stun.GetDefaultObject(), 0.f, ASC->MakeEffectContext());
    }
    Character->ClientShowPipeTransition(Transition);
    Character->GetWorldTimerManager().SetTimer(Character->PipeTravelTimer,
        FTimerDelegate::CreateWeakLambda(Character, [Character, Destination]()
        {
            if (Character->IsPlayerControlled())
            {
                Character->SetActorTransform(Destination);
            }
            Character->GetWorldTimerManager().SetTimer(Character->PipeTravelTimer,
                Character, &AProjectSneakCharacter::FinishPipeTravel, PipeRecoverySeconds);
        }), PipeFadeSeconds, false);
}

void AProjectSneakCharacter::FinishPipeTravel()
{
    GetWorldTimerManager().ClearTimer(PipeTravelTimer);
    if (PipeStun.IsValid())
    {
        if (UAbilitySystemComponent* ASC = GetAbilitySystemComponent(); IsValid(ASC))
        {
            ASC->RemoveActiveGameplayEffect(PipeStun);
        }
        PipeStun.Invalidate();
    }
}

void AProjectSneakCharacter::ClientShowPipeTransition_Implementation(TSubclassOf<UUserWidget> Transition)
{
    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->GetLocalPlayer() || !Transition)
    {
        return;
    }
    ClearPipeOverlay();
    PipeOverlay = CreateWidget<UUserWidget>(PC, Transition);
    if (PipeOverlay && PipeOverlay->AddToPlayerScreen())
    {
        GetWorldTimerManager().SetTimer(PipeOverlayTimer, this, &AProjectSneakCharacter::ClearPipeOverlay,
            PipeFadeSeconds + 2.f * PipeRecoverySeconds);
    }
}

void AProjectSneakCharacter::ClearPipeOverlay()
{
    GetWorldTimerManager().ClearTimer(PipeOverlayTimer);
    if (PipeOverlay)
    {
        PipeOverlay->RemoveFromParent();
        PipeOverlay = nullptr;
    }
}

void AProjectSneakCharacter::ShowLockedDoorFeedback(UTimelineComponent* Wiggle)
{
    if (HasAuthority() && IsValid(Wiggle))
    {
        // The placed door has a stable network identity. Its local timeline
        // need not replicate or be registered as a network subobject.
        ClientPlayLockWiggle(Wiggle->GetOwner(), Wiggle->GetFName());
    }
}

void AProjectSneakCharacter::ClientPlayLockWiggle_Implementation(AActor* Door, FName TimelineName)
{
    if (IsValid(Door) && IsLocallyControlled())
    {
        if (UTimelineComponent* Timeline = FindObjectFast<UTimelineComponent>(Door, TimelineName))
        {
            Timeline->PlayFromStart();
        }
    }
}
