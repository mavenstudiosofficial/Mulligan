#include "Card/CardHolder.h"

#include "Card/CardSystem.h"
#include "Engine/World.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "ProjectSneakCharacter.h"
#include "RunRoster.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
	bool IsPlayingDungeon(const UCardHolder& Holder)
	{
		const UWorld* World = Holder.GetWorld();
		const auto* State = World ? World->GetGameState<AProjectSneakGameStateBase>() : nullptr;
		return State && State->IsDungeonRun() && State->RunFlowPhase == ERunFlowPhase::Running
			&& !State->IsRunRewardFinalized();
	}

	FGuid DefinitionId(const UCard& Card)
	{
		return Card.GetClass()->GetDefaultObject<UCard>()->cardId;
	}

	// Card_Base implements the effect graph in Blueprint. Invoke its existing
	// functions using reflected parameter storage, including any override.
	bool RunCardGraph(UCard& Card, FName Graph, AActor* Player, bool bWithIndex = false)
	{
		UFunction* Function = Card.FindFunction(Graph);
		if (!Function)
		{
			return false;
		}
		const auto* ActorParam = FindFProperty<FObjectProperty>(Function, bWithIndex ? TEXT("HolderActor") : TEXT("Player"));
		const auto* IndexParam = bWithIndex ? FindFProperty<FIntProperty>(Function, TEXT("CardIndex")) : nullptr;
		if (!ActorParam || !ActorParam->HasAnyPropertyFlags(CPF_Parm) || !Player->IsA(ActorParam->PropertyClass)
			|| (bWithIndex && (!IndexParam || !IndexParam->HasAnyPropertyFlags(CPF_Parm))))
		{
			return false;
		}
		FStructOnScope Params(Function);
		ActorParam->SetObjectPropertyValue_InContainer(Params.GetStructMemory(), Player);
		if (IndexParam)
		{
			IndexParam->SetPropertyValue_InContainer(Params.GetStructMemory(), INDEX_NONE);
		}
		Card.ProcessEvent(Function, Params.GetStructMemory());
		return true;
	}
}

bool UCardHolder::IsGuestRun() const
{
	const auto* Player = Cast<AProjectSneakCharacter>(GetOwner());
	return Player && !Player->HasAuthority() && Player->IsLocallyControlled() && IsPlayingDungeon(*this);
}

void UCardHolder::RegisterRunLoadout()
{
	if (bRegisteredRunLoadout || !IsGuestRun() || isLocked || !GetReadyCardSystem())
	{
		return;
	}

	TArray<FGuid> Cards;
	for (const TArray<UCard*>* Pile : { &deckCards, &handCards })
	{
		for (const UCard* Card : *Pile)
		{
			if (IsValid(Card) && Card->classType != FCardClassType::Artifact)
			{
				Cards.Add(DefinitionId(*Card));
			}
		}
	}
	bRegisteredRunLoadout = true;
	ServerRegisterRunLoadout(Cards);
	for (UCard* Card : handCards)
	{
		TrackDraw(Card);
	}
}

void UCardHolder::ServerRegisterRunLoadout_Implementation(const TArray<FGuid>& Cards)
{
	auto* Player = Cast<AProjectSneakCharacter>(GetOwner());
	const UCardSystem* System = GetReadyCardSystem();
	if (bRegisteredRunLoadout || !Player || !Player->GetController() || !IsPlayingDungeon(*this)
		|| !System || Cards.Num() > System->GetDeckSize() + System->GetHandSize())
	{
		return;
	}

	bRegisteredRunLoadout = true;
	Player->bDungeonClassChosen = true;
	m_playerClass = Player->characterClass;
	if (FRunRosterCheckpoint::IsGhost(*Player))
	{
		return;
	}
	// Local profiles are not a server inventory. Freeze legal copies at entry.
	// Neither future client inventory edits nor another registration refill them.
	for (const FGuid& Id : Cards)
	{
		const UCard* Card = m_cardSystem->GetDefaultCard(Id);
		if (!Card || !IsCardClassMatch(Card->classType) || Card->classType == FCardClassType::Artifact)
		{
			continue;
		}
		if (Card->type == FCardType::Temporary && !Card->GetClass()->GetName().StartsWith(TEXT("Card_Temp_")))
		{
			continue;
		}
		int32& Copies = RemainingCards.FindOrAdd(Id);
		Copies = FMath::Min(Copies + 1, System->GetMaxDeckAmount(Card->rarity));
	}
}

void UCardHolder::TrackDraw(UCard* Card)
{
	if (bRegisteredRunLoadout && IsGuestRun() && IsValid(Card) && Card->classType != FCardClassType::Artifact
		&& !DrawHandles.Contains(Card))
	{
		DrawHandles.Add(Card, ++LastDrawHandle);
		ServerDrawRunCard(LastDrawHandle, DefinitionId(*Card));
	}
}

void UCardHolder::ServerDrawRunCard_Implementation(int32 Handle, FGuid CardId)
{
	auto* Player = Cast<AProjectSneakCharacter>(GetOwner());
	UCardSystem* System = GetReadyCardSystem();
	if (!bRegisteredRunLoadout || !Player || !Player->GetController() || !IsPlayingDungeon(*this)
		|| !System || Handle <= LastDrawHandle || ServerHand.Num() >= System->GetDeckSize() + System->GetHandSize())
	{
		return;
	}
	LastDrawHandle = Handle;
	const UCard* Card = System->GetDefaultCard(CardId);
	if (!Card)
	{
		return;
	}

	const FName Type = Card->GetClass()->GetFName();
	if (Type == TEXT("Card_Item_Key_C") || Type == TEXT("Card_Temporary_DullRock_C"))
	{
		const bool bGhost = FRunRosterCheckpoint::IsGhost(*Player);
		const int32 Limit = Type == TEXT("Card_Item_Key_C") ? Player->GetKeyCount() : (bGhost ? 1 : 0);
		int32 Count = 0;
		for (const auto& Pair : ServerHand)
		{
			Count += Pair.Value == CardId;
		}
		if (Count >= Limit)
		{
			return;
		}
	}
	else
	{
		int32* Copies = RemainingCards.Find(CardId);
		if (!Copies || *Copies <= 0)
		{
			return;
		}
		--*Copies;
	}
	ServerHand.Add(Handle, CardId);
}

void UCardHolder::ForgetDraw(UCard* Card)
{
	int32 Handle;
	if (DrawHandles.RemoveAndCopyValue(Card, Handle) && !PendingPlays.Contains(Handle))
	{
		ServerResolveRunCard(Handle, false, true);
	}
}

bool UCardHolder::RequestCardPlay(UCard* Card, bool bDiscard)
{
	RegisterRunLoadout();
	TrackDraw(Card);
	const int32* Handle = DrawHandles.Find(Card);
	if (!Handle || PendingPlays.Contains(*Handle))
	{
		return false;
	}
	PendingPlays.Add(*Handle, Card);
	ServerResolveRunCard(*Handle, bDiscard, false);
	return true;
}

void UCardHolder::ServerResolveRunCard_Implementation(int32 Handle, bool bDiscard, bool bRemoveOnly)
{
	if (bRemoveOnly)
	{
		ServerHand.Remove(Handle);
		return;
	}
	auto* Player = Cast<AProjectSneakCharacter>(GetOwner());
	UCardSystem* System = GetReadyCardSystem();
	const FGuid* Id = ServerHand.Find(Handle);
	UCard* Definition = Id && System ? System->GetDefaultCard(*Id) : nullptr;
	if (!Player || !Player->GetController() || !IsPlayingDungeon(*this) || !Definition || isLocked
		|| (bDiscard ? !Definition->couldDiscard || ServerHand.Num() <= System->GetHandSize() : !Definition->usable)
		|| (Definition->GetClass()->GetFName() == TEXT("Card_Item_Key_C") && Player->GetKeyCount() <= 0))
	{
		ClientResolveRunCard(Handle, false, false);
		return;
	}

	// Consume before Blueprint callbacks. Effects can immediately trigger further plays.
	ServerHand.Remove(Handle);
	const FBoolProperty* OnDiscard = FindFProperty<FBoolProperty>(Definition->GetClass(), TEXT("DoPlayOnDiscard"));
	const bool bApply = !bDiscard || (OnDiscard && OnDiscard->GetPropertyValue_InContainer(Definition));
	if (bApply)
	{
		UCard* Effect = NewObject<UCard>(this, Definition->GetClass());
		Effect->cardId = Definition->cardId;
		Effect->holder = this;
		TGuardValue<bool> Resolving(bResolvingRemoteCard, true);
		const UFunction* Played = Effect->FindFunction(GET_FUNCTION_NAME_CHECKED(UCard, OnCardPlayed));
		const bool bCustomPlay = Played && Played->GetOuter()->GetFName() != TEXT("Card_Base_C");
		if ((!bDiscard && bCustomPlay) || !RunCardGraph(*Effect, TEXT("ResolvePlayEffects"), Player, true))
		{
			Effect->OnCardPlayed(Player, INDEX_NONE);
		}
	}
	ClientResolveRunCard(Handle, true, bApply);
}

void UCardHolder::ClientResolveRunCard_Implementation(int32 Handle, bool bAccepted, bool bApplyEffects)
{
	TObjectPtr<UCard> Card;
	if (!PendingPlays.RemoveAndCopyValue(Handle, Card) || !IsValid(Card))
	{
		return;
	}

	const int32 Index = handCards.IndexOfByKey(Card.Get());
	if (!bAccepted)
	{
		if (Index == INDEX_NONE)
		{
			ForgetDraw(Card);
		}
		return;
	}
	DrawHandles.Remove(Card.Get());
	// Only hand management and HUD callbacks run on the owning client.
	// Overflow already removed the card synchronously for the caller.
	if (bApplyEffects)
	{
		RunCardGraph(*Card, TEXT("Draw"), GetOwner());
		RunCardGraph(*Card, TEXT("Durable"), GetOwner());
	}
	if (Index != INDEX_NONE && handCards.Contains(Card.Get()))
	{
		Card->OnCardRemoved(GetOwner(), handCards.IndexOfByKey(Card.Get()));
		handCards.RemoveSingle(Card.Get());
		if (Card->type == FCardType::Consumable)
		{
			RemoveCardFromInventory(Card->cardId, 1);
		}
	}
}
