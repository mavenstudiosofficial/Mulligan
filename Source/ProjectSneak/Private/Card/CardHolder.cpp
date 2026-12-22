// Fill out your copyright notice in the Description page of Project Settings.


#include "Card/CardHolder.h"
#include "Card/CardSystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ProjectSneakCharacter.h"
#include "SubSystems/GameManager.h"

UCardHolder::UCardHolder()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}


void UCardHolder::BeginPlay()
{
	Super::BeginPlay();
	if (!GetIsReplicated())
	{
		SetIsReplicated(true);
	}

	if (GetReadyCardSystem())
	{
		return;
	}

	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (UGameManager* GameManager = GameInstance ? GameInstance->GetSubsystem<UGameManager>() : nullptr)
	{
		GameManager->onGameReady.AddUniqueDynamic(this, &UCardHolder::_InitInventory);
	}
}

void UCardHolder::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (UGameManager* GameManager = GameInstance ? GameInstance->GetSubsystem<UGameManager>() : nullptr)
	{
		GameManager->onGameReady.RemoveDynamic(this, &UCardHolder::_InitInventory);
	}

	Super::EndPlay(EndPlayReason);
}

bool UCardHolder::HoldCard(FGuid cardId)
{
	for (auto& card : handCards)
	{
		if (card->cardId == cardId)
		{
			return true;
		}
	}

	for (auto& card : deckCards)
	{
		if (card->cardId == cardId)
		{
			return true;
		}
	}

	return false;
}

void UCardHolder::_InitInventory()
{
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UCardSystem* CardSystem = GameInstance ? GameInstance->GetSubsystem<UCardSystem>() : nullptr;
	if (m_cardSystem || !IsValid(CardSystem) || !CardSystem->IsReady())
	{
		return;
	}

	TArray<TSubclassOf<UCard>> AllCards;
	CardSystem->GetAllCards(AllCards);
	for (const TSubclassOf<UCard>& Card : AllCards)
	{
		if (const UCard* DefaultCard = Card.GetDefaultObject())
		{
			cardInventory.FindOrAdd(DefaultCard->cardId);
		}
	}
	m_cardSystem = CardSystem;
}

UCardSystem* UCardHolder::GetReadyCardSystem()
{
	if (!m_cardSystem)
	{
		_InitInventory();
	}
	return m_cardSystem.Get();
}

bool UCardHolder::PlayCardByIndex(int cardIndex)
{
	if (isLocked)
	{
		return false;
	}

	if (!handCards.IsValidIndex(cardIndex))
	{
		return false;
	}

	auto holder = GetOwner();

	auto card = handCards[cardIndex];
	if (!IsValid(card) || !card->usable)
	{
		return false;
	}

	AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(holder);
	if (Player && Player->ForgetRunArtifact(*card))
	{
		// Preserve hand UI removal. The normal play effect would also spawn
		// a client-only copy of the objective beside the replicated drop.
		card->OnCardRemoved(holder, cardIndex);
	}
	else if (IsGuestRun())
	{
		return RequestCardPlay(card, false);
	}
	else
	{
		card->OnCardPlayed(holder, cardIndex);
	}
	handCards.RemoveSingle(card);

	if (card->type == FCardType::Consumable)
	{
		RemoveCardFromInventory(card->cardId, 1);
	}

	return true;
}

bool UCardHolder::PlayCardByPtr(UCard* card)
{
	if (isLocked)
	{
		return false;
	}

	auto handSize = handCards.Num();
	int index = -1;

	for (int i = 0; i < handSize; i++)
	{
		if (handCards[i] == card)
		{
			index = i;
			break;
		}
	}

	if (index >= 0)
	{
		return PlayCardByIndex(index);
	}
	return false;
}

bool UCardHolder::DrawSelectedCard(UCard* card)
{
	if (isLocked)
	{
		return false;
	}

	int deckCardIndex = deckCards.IndexOfByKey(card);
	if (deckCardIndex == INDEX_NONE)
	{
		return false;
	}

	auto holder = GetOwner();

	deckCards.RemoveAt(deckCardIndex);

	handCards.Add(card);
	TrackDraw(card);
	card->OnCardDrawed(holder);

	return true;
}

bool UCardHolder::DrawCardFromDeck()
{
	if (isLocked || bResolvingRemoteCard)
	{
		return false;
	}

	if (deckCards.Num() <= 0)
	{
		return false;
	}

	auto holder = GetOwner();

	auto randomIndex = FMath::RandRange(0, deckCards.Num() - 1);
	auto card = deckCards[randomIndex];
	deckCards.RemoveAt(randomIndex);

	handCards.Add(card);
	TrackDraw(card);
	card->OnCardDrawed(holder);

	return true;
}

TArray<int> UCardHolder::DiscardOverflow()
{
	TArray<int> discardedIDs;
	UCardSystem* CardSystem = GetReadyCardSystem();
	if (isLocked || !CardSystem)
	{
		return discardedIDs;
	}

	const int handSize = CardSystem->GetHandSize();
	if (handCards.Num() <= handSize)
	{
		return discardedIDs;
	}

	auto holder = GetOwner();

	int index = 0;
	while (handCards.Num() > handSize && index < handCards.Num())
	{ // While handcards is bigger than handsize and checked card isn't past the last card in hand
		auto card = handCards[index];
		const bool bGuest = IsGuestRun();
		if (card->couldDiscard && (!bGuest || RequestCardPlay(card, true)))
		{ // Check if card is discardable. If it is, discard it
			int handIndex = index + discardedIDs.Num();
			discardedIDs.Add(handIndex);

			handCards.RemoveAt(index);

			if (bGuest)
			{
				card->OnCardRemoved(holder, handIndex);
			}
			else
			{
				card->OnCardDiscarded(holder, handIndex);
			}
		}
		else
		{ // otherwise skip card
			index++;
		}
	}

	discardedIDs.Sort([](const int& A, const int& B) { return A > B; });

	return discardedIDs;
}

bool UCardHolder::ReserveShopCard(FGuid CardId)
{
	UCardSystem* Library = GetReadyCardSystem();
	const UCard* Card = Library ? Library->GetDefaultCard(CardId) : nullptr;
	if (!Card || !CardId.IsValid() || ReservedShopCard.IsValid() || Card->type == FCardType::Temporary)
	{
		return false;
	}
	const int32 Limit = Card->type == FCardType::Consumable ? 999999 : Library->GetMaxInventoryAmount(Card->rarity);
	if (GetInventoryAmount(CardId) >= Limit)
	{
		return false;
	}
	ReservedShopCard = CardId;
	return true;
}

int UCardHolder::AddCardToInventory(FGuid cardId, int amount)
{
	UCardSystem* CardSystem = GetReadyCardSystem();
	auto defaultCard = CardSystem ? CardSystem->GetDefaultCard(cardId) : nullptr;
	if (!defaultCard || defaultCard->type == FCardType::Temporary)
	{
		return 0;
	}

	auto cardAmountPtr = cardInventory.Find(cardId);

	auto cardAmount = cardAmountPtr ? *cardAmountPtr : 0;
	auto maxAmount = defaultCard->type == FCardType::Consumable ?
		999999 : CardSystem->GetMaxInventoryAmount(defaultCard->rarity);

	if (ReservedShopCard == cardId && ReservedShopCard.IsValid())
	{
		maxAmount = FMath::Max(cardAmount, maxAmount - 1);
	}
	auto newAmount = FMath::Clamp(cardAmount + amount, 0, maxAmount);

	if (cardInventory.Contains(cardId))
	{
		cardInventory[cardId] = newAmount;
	}
	else
	{
		cardInventory.Add(cardId, newAmount);
	}

	return newAmount - cardAmount;
}

bool UCardHolder::AddCardToDeck(FGuid cardId, int& outIndex)
{
	outIndex = INDEX_NONE;
	UCardSystem* CardSystem = GetReadyCardSystem();
	if (bResolvingRemoteCard)
	{
		// The authority's Durable graph chose this follow-up from its own
		// card definition. Only the owner should build the matching HUD card.
		const UCard* FollowUp = CardSystem ? CardSystem->GetDefaultCard(cardId) : nullptr;
		if (!FollowUp || FollowUp->classType == FCardClassType::Artifact)
		{
			return false;
		}
		int32& Copies = RemainingCards.FindOrAdd(cardId);
		Copies = FMath::Min(Copies + 1, CardSystem->GetMaxDeckAmount(FollowUp->rarity));
		return true;
	}
	if (!CardSystem || deckCards.Num() >= CardSystem->GetDeckSize())
	{
		return false;
	}

	auto defaultCard = CardSystem->GetDefaultCard(cardId);
	if (!defaultCard)
	{
		return false;
	}

	if (GetAvailableAmount(cardId) <= 0)
	{
		return false;
	}

	auto maxDeckAmount = CardSystem->GetMaxDeckAmount(defaultCard->rarity);

	if (GetDeckAmount(defaultCard->cardId) >= maxDeckAmount)
	{
		return false;
	}

	auto holder = GetOwner();

	auto newCard = NewObject<UCard>(this, defaultCard->GetClass());
	newCard->cardId = defaultCard->cardId;
	newCard->holder = this;

	deckCards.Add(newCard);

	if (!isLocked)
	{
		newCard->OnCardAdded(holder);
	}

	outIndex = deckCards.Num() - 1;

	return true;
}

void UCardHolder::RestoreDeck(const TArray<FGuid>& CardIds)
{
	if (!GetReadyCardSystem())
	{
		return;
	}

	while (!handCards.IsEmpty())
	{
		UCard* Card = handCards.Last();
		if (IsValid(Card))
		{
			RemoveCard(Card, ERemoveType::FromHand);
		}
		else
		{
			handCards.Pop(EAllowShrinking::No);
		}
	}
	while (!deckCards.IsEmpty())
	{
		RemoveCardFromDeck(deckCards.Num() - 1);
	}
	for (const FGuid& CardId : CardIds)
	{
		int32 Index;
		AddCardToDeck(CardId, Index);
	}
}

void UCardHolder::RestoreOwnedPermanentDeck()
{
	UCardSystem* CardSystem = GetReadyCardSystem();
	if (!CardSystem)
	{
		return;
	}

	TArray<FGuid> EligibleCards;
	for (const TPair<FGuid, int32>& Entry : cardInventory)
	{
		if (Entry.Value <= 0)
		{
			continue;
		}
		const UCard* Card = CardSystem->GetDefaultCard(Entry.Key);
		if (Card && (Card->type == FCardType::Default || Card->type == FCardType::Class)
			&& Card->classType != FCardClassType::Artifact && IsCardClassMatch(Card->classType))
		{
			EligibleCards.Add(Entry.Key);
		}
	}
	EligibleCards.Sort();

	const int32 DeckSize = CardSystem->GetDeckSize();
	for (const FGuid& CardId : EligibleCards)
	{
		const int32 Copies = FMath::Min(GetInventoryAmount(CardId), DeckSize - deckCards.Num());
		for (int32 Copy = 0; Copy < Copies; ++Copy)
		{
			int32 DeckIndex;
			if (!AddCardToDeck(CardId, DeckIndex))
			{
				break;
			}
		}
	}
}

bool UCardHolder::RemoveCardFromDeck(int cardIndex)
{
	if (!deckCards.IsValidIndex(cardIndex))
	{
		return false;
	}

	auto holder = GetOwner();

	auto card = deckCards[cardIndex];
	if (!isLocked && IsValid(card))
	{
		card->OnCardRemoved(holder, -1);
	}
	deckCards.RemoveAt(cardIndex);

	return true;
}

bool UCardHolder::RemoveCard(UCard* card, ERemoveType removeType)
{
	if (removeType == ERemoveType::Both || removeType == ERemoveType::FromHand)
	{
		auto handIndex = handCards.IndexOfByKey(card);
		if (handIndex != INDEX_NONE)
		{
			ForgetDraw(card);
			if (AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(GetOwner()); Player && IsValid(card))
			{
				Player->ForgetRunArtifact(*card);
			}
			if (!isLocked)
			{
				card->OnCardRemoved(GetOwner(), handIndex);
			}
			handCards.RemoveAt(handIndex);
			return true;
		}
	}

	if (removeType == ERemoveType::Both || removeType == ERemoveType::FromDeck)
	{
		return RemoveCardFromDeck(deckCards.IndexOfByKey(card));
	}

	return false;
}

int UCardHolder::RemoveCardFromInventory(FGuid cardId, int amount)
{
	auto inventoryPtr = cardInventory.Find(cardId);
	if (!inventoryPtr)
	{
		return 0;
	}

	int inventory = *inventoryPtr;
	int newInventory = FMath::Clamp(inventory - amount, 0, inventory);
	cardInventory[cardId] = newInventory;

	return newInventory - inventory;
}

int UCardHolder::GetDeckAmount(FGuid cardId)
{
	int result = 0;
	for (auto& card : deckCards)
	{
		if (card->cardId == cardId)
		{
			result++;
		}
	}
	return result;
}

int UCardHolder::GetInventoryAmount(FGuid cardId)
{
	auto amountPtr = cardInventory.Find(cardId);
	if (amountPtr)
	{
		return *amountPtr;
	}
	return 0;
}

int UCardHolder::GetAvailableAmount(FGuid cardId)
{
	UCardSystem* CardSystem = GetReadyCardSystem();
	auto defaultCard = CardSystem ? CardSystem->GetDefaultCard(cardId) : nullptr;

	if (!defaultCard || !IsCardClassMatch(defaultCard->classType))
	{
		return 0;
	}

	int cardAmount;
	if (defaultCard->type == FCardType::Temporary)
	{
		cardAmount = CardSystem->GetMaxDeckAmount(defaultCard->rarity);
	}
	else
	{
		cardAmount = GetInventoryAmount(cardId);
	}

	int usedAmount = 0;
	for (auto& card : deckCards)
	{
		if (card->cardId == cardId)
		{
			usedAmount++;
		}
	}

	for (auto& card : handCards)
	{
		if (card->cardId == cardId)
		{
			usedAmount++;
		}
	}

	return FMath::Clamp(cardAmount - usedAmount, 0, cardAmount);
}

void UCardHolder::SetLock_Implementation(bool locked)
{
	this->isLocked = locked;
}

bool UCardHolder::IsCardClassMatch(FCardClassType cardType) const
{
	if ((cardType == FCardClassType::Strange && m_playerClass != EPlayerClass::Default) ||
		(cardType == FCardClassType::Sneak && m_playerClass != EPlayerClass::Hacker) ||
		(cardType == FCardClassType::Strength && m_playerClass != EPlayerClass::Scout) ||
		(cardType == FCardClassType::Support && m_playerClass != EPlayerClass::Enforcer))
	{
		return false;
	}

	return true;
}

bool UCardHolder::FindCardInDeck(FGuid cardId, int& cardIndex)
{
	for (int i = 0; i < deckCards.Num(); i++)
	{
		if (deckCards[i]->cardId == cardId)
		{
			cardIndex = i;
			return true;
		}
	}

	return false;
}

void UCardHolder::OnSwitchCharacter(EPlayerClass playerClass)
{
	m_playerClass = playerClass;

	for (int i = deckCards.Num() - 1; i >= 0; i--)
	{
		auto card = deckCards[i];
		if (!IsValid(card) || !IsCardClassMatch(card->classType))
		{
			RemoveCardFromDeck(i);
		}
	}
}

