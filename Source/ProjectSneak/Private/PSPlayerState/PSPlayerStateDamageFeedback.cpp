#include "PSPlayerState/PSPlayerState.h"

#include "GameFramework/PlayerController.h"
#include "UI/DamageVignette.h"

void APSPlayerState::NotifyDamageFeedback()
{
	if (HasAuthority() && GetPlayerController())
	{
		ClientShowDamageFeedback();
	}
}

void APSPlayerState::ClientShowDamageFeedback_Implementation()
{
	APlayerController* Controller = GetPlayerController();
	if (!Controller || !Controller->GetLocalPlayer())
	{
		return;
	}

	if (!DamageVignette)
	{
		DamageVignette = CreateWidget<UDamageVignette>(Controller);
	}

	if (DamageVignette && (DamageVignette->IsInViewport() || DamageVignette->AddToPlayerScreen(15)))
	{
		DamageVignette->Flash();
	}
}

void APSPlayerState::ClearDamageFeedback()
{
	if (DamageVignette)
	{
		DamageVignette->RemoveFromParent();
		DamageVignette = nullptr;
	}
}
