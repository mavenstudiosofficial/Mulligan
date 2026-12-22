#include "ProjectSneakCharacter.h"

#include "Card/Card.h"
#include "Recovery/ArtifactRecovery.h"
#include "Engine/World.h"
#include "PSGameState/ProjectSneakGameStateBase.h"

void AProjectSneakCharacter::RecordRunArtifactPickup(TSubclassOf<UCard> CardClass)
{
	const UCard* Card = CardClass.GetDefaultObject();
	if (!HasAuthority() || !Card || Card->classType != FCardClassType::Artifact || !GetWorld())
	{
		return;
	}

	const AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (State && State->IsDungeonRun() && !State->IsRunRewardFinalized())
	{
		++RunArtifactCards.FindOrAdd(Card->cardId);
		GetWorld()->GetSubsystem<UArtifactRecovery>()->RecordPickup(*this, *Card);
	}
}

bool AProjectSneakCharacter::CanExtractWithRunArtifact() const
{
	return HasAuthority() && !RunArtifactCards.IsEmpty();
}

bool AProjectSneakCharacter::ForgetRunArtifact(const UCard& Card)
{
	if (Card.classType != FCardClassType::Artifact || (!HasAuthority() && !IsLocallyControlled()) || !GetWorld())
	{
		return false;
	}

	const AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (State && State->IsDungeonRun() && !State->IsRunRewardFinalized())
	{
		// A temporary hand instance gets its own GUID. Resolve the same class
		// default on authority as when the original pickup was awarded.
		ServerForgetRunArtifact(Card.GetClass());
		return true;
	}
	return false;
}

void AProjectSneakCharacter::ServerForgetRunArtifact_Implementation(TSubclassOf<UCard> CardClass)
{
	const UCard* Card = CardClass.GetDefaultObject();
	if (!Card || Card->classType != FCardClassType::Artifact)
	{
		return;
	}
	// The owning deck can give up something the server awarded, but cannot mint an artifact.
	const FGuid CardId = Card->cardId;
	if (int32* Count = RunArtifactCards.Find(CardId); Count && --*Count == 0)
	{
		RunArtifactCards.Remove(CardId);
		if (RunArtifactCards.IsEmpty())
		{
			GetWorld()->GetSubsystem<UArtifactRecovery>()->ForgetPickup(*this);
		}
	}
}
