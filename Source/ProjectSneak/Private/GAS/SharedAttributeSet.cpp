// Fill out your copyright notice in the Description page of Project Settings.


#include "GAS/SharedAttributeSet.h"
#include "Net/UnrealNetwork.h"
#include "AbilitySystemComponent.h"
#include "GameplayEffect.h"
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
#include "GameplayEffectAggregator.h"
#include "GameplayEffectExtension.h"
#include "GameFramework/Pawn.h"
#include "ProjectSneakCharacter.h"
#include "PSPlayerState/PSPlayerState.h"

namespace
{
	void NotifyOwningPlayerOfHit(const UAbilitySystemComponent& Target)
	{
		if (const APawn* Pawn = Cast<APawn>(Target.GetAvatarActor()))
		{
			if (APSPlayerState* State = Pawn->GetPlayerState<APSPlayerState>())
			{
				State->NotifyDamageFeedback();
			}
		}
	}

	void NotifyShieldLost(const UAbilitySystemComponent& Target, float ShieldLost)
	{
		if (AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(Target.GetAvatarActor()); Player && ShieldLost > KINDA_SMALL_NUMBER)
		{
			Player->OnShieldLost(ShieldLost);
		}
	}
}

USharedAttributeSet::USharedAttributeSet()
{
	Health = 2.f;
	MaxHealth = 2.f;
	Stamina = 100.f;
	MaxStamina = 100.f;
	SpeedMultiplier = 1.0f;
	Shield = 0.0f;
	MaxShield = 10.0f;
}

void USharedAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, Health, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, MaxHealth, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, Stamina, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, MaxStamina, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, SpeedMultiplier, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, Shield, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(USharedAttributeSet, MaxShield, COND_None, REPNOTIFY_Always);
}

void USharedAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
	Super::PostGameplayEffectExecute(Data);

	if (Data.EvaluatedData.ModifierOp != EGameplayModOp::AddBase || Data.EvaluatedData.Magnitude >= 0.f
		|| !Data.Target.IsOwnerActorAuthoritative())
	{
		return;
	}

	if (Data.EvaluatedData.Attribute == GetHealthAttribute())
	{
		if (!bRoutingShieldDamageToHealth)
		{
			NotifyOwningPlayerOfHit(Data.Target);
		}
		return;
	}

	if (Data.EvaluatedData.Attribute != GetShieldAttribute())
	{
		return;
	}

	NotifyOwningPlayerOfHit(Data.Target);

	// Instant damage already debited the base. Only its deficit needs to be paid by active shields or health.
	const float IncomingDamage = -Data.EvaluatedData.Magnitude;
	float RemainingDamage = -Shield.GetBaseValue();
	if (RemainingDamage <= 0.f)
	{
		NotifyShieldLost(Data.Target, IncomingDamage);
		return;
	}

	const FGameplayTag ShieldTag = FGameplayTag::RequestGameplayTag(TEXT("Data.Shield"));
	const TArray<FActiveGameplayEffectHandle> ShieldHandles = Data.Target.GetActiveEffectsWithAllTags(FGameplayTagContainer(ShieldTag));
	{
		FScopedAggregatorOnDirtyBatch Batch;
		SetShield(0.f);
		for (const FActiveGameplayEffectHandle Handle : ShieldHandles)
		{
			const FActiveGameplayEffect* Effect = Data.Target.GetActiveGameplayEffect(Handle);
			if (!Effect || Effect->IsPendingRemove || Effect->bIsInhibited)
			{
				continue;
			}

			const int32 Stacks = Effect->Spec.GetStackCount();
			const float Capacity = Stacks * Effect->Spec.GetSetByCallerMagnitude(ShieldTag, false);
			if (Capacity <= 0.f)
			{
				continue;
			}

			if (RemainingDamage < Capacity)
			{
				SetRemainingShieldCapacity(Data.Target, *Effect, ShieldTag, Capacity - RemainingDamage);
				RemainingDamage = 0.f;
				break;
			}

			RemainingDamage -= Capacity;
			Data.Target.RemoveActiveGameplayEffect(Handle);
			if (RemainingDamage == 0.f)
			{
				break;
			}
		}
	}

	NotifyShieldLost(Data.Target, IncomingDamage - RemainingDamage);
	if (RemainingDamage > 0.f)
	{
		// The authored overflow applies a second, health-only effect for the same hit.
		TGuardValue<bool> RoutingDamage(bRoutingShieldDamageToHealth, true);
		OnHealthDamaged.Broadcast(-RemainingDamage);
	}
}

void USharedAttributeSet::SetRemainingShieldCapacity(UAbilitySystemComponent& Target, const FActiveGameplayEffect& Effect,
	FGameplayTag ShieldTag, float RemainingCapacity)
{
	const FActiveGameplayEffectHandle Handle = Effect.Handle;
	const float PerStack = RemainingCapacity / Effect.Spec.GetStackCount();
	if (Effect.Spec.Def->StackingType != EGameplayEffectStackingType::None)
	{
		// Reapplication replaces the entire spec. Carry the old stacks' actual durability
		// through that replacement, including duration-only refreshes at the stack limit.
		FOnActiveGameplayEffectStackChange* Changes = Target.OnGameplayEffectStackChangeDelegate(Handle);
		Changes->RemoveAll(this);
		Changes->AddWeakLambda(this, [this, ShieldTag, RetainedPerStack = PerStack]
			(FActiveGameplayEffectHandle ChangedHandle, int32 NewCount, int32 OldCount) mutable
		{
			UAbilitySystemComponent* ASC = GetOwningAbilitySystemComponent();
			const FActiveGameplayEffect* Active = ASC ? ASC->GetActiveGameplayEffect(ChangedHandle) : nullptr;
			if (!Active || NewCount <= 0 || NewCount < OldCount)
			{
				return;
			}

			const float Grant = Active->Spec.GetSetByCallerMagnitude(ShieldTag, false);
			RetainedPerStack = (RetainedPerStack * OldCount + Grant * (NewCount - OldCount)) / NewCount;
			ASC->UpdateActiveGameplayEffectSetByCallerMagnitude(ChangedHandle, ShieldTag, RetainedPerStack);
		});
	}
	Target.UpdateActiveGameplayEffectSetByCallerMagnitude(Handle, ShieldTag, PerStack);
}

void USharedAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
	Super::PreAttributeChange(Attribute, NewValue);

	if (Attribute == GetShieldAttribute())
	{
		NewValue = FMath::Clamp(NewValue, 0.0f, GetMaxShield());
	}

	if (Attribute == GetHealthAttribute()) {
		NewValue = FMath::Clamp(NewValue, 0.0f, GetMaxHealth());
	}
}
