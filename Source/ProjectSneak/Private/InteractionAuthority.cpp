#include "ProjectSneakCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GAS/SharedAttributeSet.h"
#include "Interactive/Interactive.h"
#include "Kismet/GameplayStatics.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "RunRoster.h"

bool AProjectSneakCharacter::CanStartServerInteraction(AActor* Target, float Reach) const
{
	if (!HasAuthority() || !IsPlayerControlled() || !IsValid(Target) || Target == this
		|| Target->GetWorld() != GetWorld() || !Target->Implements<UInteractive>()
		|| !FMath::IsFinite(Reach) || Reach <= 0.f || !FirstPersonCameraComponent
		|| bSwappingLifeState || FRunRosterCheckpoint::IsGhost(*this)
		|| (SharedAttributeSet && SharedAttributeSet->GetHealth() <= 0.f)
		|| (AbilitySystemComponent && MovementBlockedTag.IsValid() && AbilitySystemComponent->HasMatchingGameplayTag(MovementBlockedTag)))
	{
		return false;
	}
	const auto* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (UGameplayStatics::IsGamePaused(this) || (State && State->IsRunRewardFinalized()))
	{
		return false;
	}

	// Use the reachable collision surface, not a door or lever's potentially distant pivot.
	const FVector Eye = FirstPersonCameraComponent->GetComponentLocation();
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(ServerInteraction), false, this);
	auto Visible = [&](const FVector& Point)
	{
		if (FVector::DistSquared(Eye, Point) > FMath::Square(Reach))
		{
			return false;
		}
		FHitResult Hit;
		return !GetWorld()->LineTraceSingleByChannel(Hit, Eye, Point, ECC_Visibility, Params)
			|| Hit.GetActor() == Target;
	};
	// Preserve a valid off-centre hit even if the closest point is behind an obstacle.
	FHitResult Direct;
	if (GetWorld()->LineTraceSingleByChannel(Direct, Eye, Eye + GetBaseAimRotation().Vector() * Reach,
		ECC_Visibility, Params) && Direct.GetActor() == Target)
	{
		return true;
	}
	TInlineComponentArray<UPrimitiveComponent*> Components(Target);
	for (const UPrimitiveComponent* Shape : Components)
	{
		if (!Shape->IsQueryCollisionEnabled() || Shape->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block)
		{
			continue;
		}
		FVector Surface;
		const float Distance = Shape->GetClosestPointOnCollision(Eye, Surface);
		if (Visible(Distance > 0.f ? Surface : Shape->Bounds.Origin))
		{
			return true;
		}
	}
	return false;
}
