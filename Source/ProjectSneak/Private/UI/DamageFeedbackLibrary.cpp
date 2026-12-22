#include "UI/DamageFeedbackLibrary.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/BoxComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "PSPlayerState/PSPlayerState.h"

void UDamageFeedbackLibrary::PlayRubbleImpactFeedback(UBoxComponent* ImpactVolume)
{
	const AActor* Rubble = ImpactVolume ? ImpactVolume->GetOwner() : nullptr;
	UWorld* World = Rubble ? Rubble->GetWorld() : nullptr;
	if (!World || !Rubble->HasAuthority())
	{
		return;
	}

	TArray<FOverlapResult> Touching;
	World->OverlapMultiByObjectType(Touching, ImpactVolume->GetComponentLocation(), ImpactVolume->GetComponentQuat(),
		FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeBox(ImpactVolume->GetScaledBoxExtent()),
		FCollisionQueryParams(SCENE_QUERY_STAT(RubbleImpactFeedback), false, Rubble));

	for (const FOverlapResult& Hit : Touching)
	{
		const APawn* Pawn = Cast<APawn>(Hit.GetActor());
		if (Pawn && Hit.GetComponent() == Pawn->GetRootComponent())
		{
			if (APSPlayerState* State = Pawn->GetPlayerState<APSPlayerState>())
			{
				State->NotifyDamageFeedback();
			}
		}
	}
}
