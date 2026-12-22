#include "Library/HazardNavigationLibrary.h"

#include "GameFramework/Actor.h"
#include "NavAreas/NavArea_Null.h"
#include "NavLinkComponent.h"
#include "NavModifierComponent.h"

void UHazardNavigationLibrary::SetRubbleTraversalBlocked(AActor* Rubble, bool bBlocked)
{
	if (!IsValid(Rubble) || !Rubble->HasAuthority())
	{
		return;
	}

	if (UNavLinkComponent* Link = Rubble->FindComponentByClass<UNavLinkComponent>())
	{
		// The authored off-mesh shortcut bypasses area restrictions on the floor.
		Link->SetCanEverAffectNavigation(!bBlocked);
	}

	if (UNavModifierComponent* Modifier = Rubble->FindComponentByClass<UNavModifierComponent>())
	{
		if (bBlocked)
		{
			// Physical collision has just been enabled. Rebuild from its current bounds.
			Modifier->UpdateNavigationBounds();
			Modifier->SetAreaClass(UNavArea_Null::StaticClass());
			Modifier->SetNavigationRelevancy(true);
			Modifier->RefreshNavigationModifiers();
		}
		else
		{
			Modifier->SetNavigationRelevancy(false);
		}
	}
}
