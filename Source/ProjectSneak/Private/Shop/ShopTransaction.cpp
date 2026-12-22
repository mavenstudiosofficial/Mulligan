#include "Shop/ShopSystem.h"

#include "Blueprint/UserWidget.h"
#include "Card/CardHolder.h"
#include "Card/CardSystem.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "ProjectSneakCharacter.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "PSPlayerState/PSPlayerState.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
	bool CanShop(AProjectSneakCharacter& Player)
	{
		const APSPlayerState* State = Player.GetPlayerState<APSPlayerState>();
		return Player.HasAuthority() && Player.IsPlayerControlled() && State && State->IsShopWalletReady()
			&& UGameplayStatics::GetCurrentLevelName(&Player) == TEXT("Lvl_TutoHub");
	}

	bool HasRoom(UCardHolder* Holder, UCardSystem* Library, UCard* Card)
	{
		if (!Holder || !Library || !Card)
		{
			return false;
		}
		const int32 Limit = Card->type == FCardType::Consumable ? 999999 : Library->GetMaxInventoryAmount(Card->rarity);
		return Holder->GetInventoryAmount(Card->cardId) < Limit;
	}

	void ShopEvent(UUserWidget* Widget, FName Event)
	{
		UFunction* Function = Widget ? Widget->FindFunction(Event) : nullptr;
		if (Function && Function->ParmsSize == 0)
		{
			Widget->ProcessEvent(Function, nullptr);
		}
	}
}

void UShopSystem::Reject(FLocalOffer& Offer, const FString& Message)
{
	const bool bHide = !Offer.Cards.IsEmpty();
	Offer.bWaiting = false;
	Offer.Chosen = INDEX_NONE;
	Offer.Cards.Reset();
	Offer.Fallbacks.Reset();
	ShowInsufficientFundsFeedback(Offer.Pack.Get(), nullptr, nullptr);
	if (bHide)
	{
		ShopEvent(Offer.Widget.Get(), TEXT("HideOptions"));
	}
	if (auto* Instance = Cast<UPSGameInstance_AdvSessions>(GetGameInstance()))
	{
		Instance->ShowSessionNotice(Message);
	}
}

void UShopSystem::RequestPurchase(UUserWidget* ShopWidget, UWidget* Pack, AProjectSneakCharacter* Player, const FShopItem& Item)
{
	if (!IsValid(ShopWidget) || !IsValid(Player) || !Player->IsLocallyControlled())
	{
		return;
	}
	for (auto It = LocalOffers.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	FLocalOffer& Offer = LocalOffers.FindOrAdd(Player);
	if (Offer.bWaiting || !Offer.Cards.IsEmpty() || Offer.Sequence == MAX_int32)
	{
		return;
	}
	Offer.Widget = ShopWidget;
	Offer.Pack = Pack;
	Offer.Item = Item;
	UCardHolder* Holder = Player->GetComponentByClass<UCardHolder>();
	UCardSystem* Library = GetGameInstance()->GetSubsystem<UCardSystem>();
	TArray<TSubclassOf<UCard>> Catalog;
	if (Library && Holder)
	{
		Library->GetAllCards(Catalog);
	}
	if (Catalog.IsEmpty() || !Player->GetPlayerState<APSPlayerState>())
	{
		Reject(Offer, TEXT("Shop unavailable. Try again in a moment."));
		return;
	}
	TArray<FGuid> Exhausted;
	for (const auto& Type : Catalog)
	{
		if (Type && !HasRoom(Holder, Library, Type.GetDefaultObject()))
		{
			Exhausted.Add(Type.GetDefaultObject()->cardId);
		}
	}
	Offer.bWaiting = true;
	++Offer.Sequence;
	Player->Server_RequestShopPack(Offer.Sequence, Item.isDefaultCard, Item.isDefaultCard ? Item.gemPrice : Item.goldPrice, Exhausted);
}

void AProjectSneakCharacter::Server_RequestShopPack_Implementation(int32 Sequence, bool bPayGems, int32 Price, const TArray<FGuid>& Exhausted)
{
	UShopSystem* Shop = GetGameInstance()->GetSubsystem<UShopSystem>();
	if (!Shop || !HasAuthority())
	{
		return;
	}
	for (auto It = Shop->ServerOffers.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	auto& Session = Shop->ServerOffers.FindOrAdd(this);
	if (Sequence <= Session.Latest)
	{
		return;
	}
	Session.Latest = Sequence;
	Session.ActivePack = 0;
	TArray<FShopItem> Catalog;
	Shop->GenerateShopItems(Catalog);
	const FShopItem* Item = Catalog.FindByPredicate([=](const FShopItem& Candidate)
	{
		return Candidate.isDefaultCard == bPayGems && (bPayGems ? Candidate.gemPrice : Candidate.goldPrice) == Price;
	});
	if (!CanShop(*this) || !Item || Price <= 0 || Exhausted.Num() > 512 || Price > (bPayGems ? GemCount : CoinCount))
	{
		Client_ShopOptions(Sequence, {}, {});
		return;
	}
	Session.ActivePack = bPayGems ? -Price : Price;
	auto& Offer = Session.Previews.FindOrAdd(Session.ActivePack);
	Offer.Sequence = Sequence;
	// Keep the preview on cancellation so reopening a pack cannot reroll it for free.
	if (Offer.Price != Price || Offer.bPayGems != bPayGems || Offer.Cards.IsEmpty() ||
		Offer.Cards.ContainsByPredicate([&Exhausted](FGuid Id) { return Exhausted.Contains(Id); }))
	{
		Offer.Price = Price;
		Offer.bPayGems = bPayGems;
		Offer.Cards.Reset();
		Offer.Fallbacks.Reset();
		TArray<FShopOption> Options;
		Shop->RollOptions(GetComponentByClass<UCardHolder>(), *Item, IsLocallyControlled() ? nullptr : &Exhausted, Options);
		for (const FShopOption& Option : Options)
		{
			Offer.Cards.Add(Option.card ? Option.card->cardId : FGuid());
			Offer.Fallbacks.Add(Option.gemAmount);
		}
	}
	Client_ShopOptions(Sequence, Offer.Cards, Offer.Fallbacks);
}

void AProjectSneakCharacter::Client_ShopOptions_Implementation(int32 Sequence, const TArray<FGuid>& Cards, const TArray<int32>& Fallbacks)
{
	UShopSystem* Shop = GetGameInstance()->GetSubsystem<UShopSystem>();
	auto* Offer = Shop ? Shop->LocalOffers.Find(this) : nullptr;
	if (!Offer || !Offer->bWaiting || Offer->Sequence != Sequence)
	{
		return;
	}
	Offer->bWaiting = false;
	UUserWidget* Widget = Offer->Widget.Get();
	UFunction* Show = Widget ? Widget->FindFunction(TEXT("ShowOptions")) : nullptr;
	FStructProperty* Item = Show ? FindFProperty<FStructProperty>(Show, TEXT("ShopItemData")) : nullptr;
	if (!Item || Item->Struct != FShopItem::StaticStruct() || Cards.IsEmpty() || Cards.Num() != Fallbacks.Num())
	{
		Shop->Reject(*Offer, TEXT("Pack unavailable. Check your balance and card limits. Nothing was spent."));
		return;
	}
	Offer->Cards = Cards;
	Offer->Fallbacks = Fallbacks;
	FStructOnScope Args(Show);
	*Item->ContainerPtrToValuePtr<FShopItem>(Args.GetStructMemory()) = Offer->Item;
	Widget->ProcessEvent(Show, Args.GetStructMemory());
}

void UShopSystem::ChooseReward(AProjectSneakCharacter* Player, UCard* Card, int32 Gems)
{
	FLocalOffer* Offer = LocalOffers.Find(Player);
	if (!Offer || Offer->Chosen != INDEX_NONE || !IsValid(Player) || !Player->IsLocallyControlled())
	{
		return;
	}
	const int32 Slot = Card ? Offer->Cards.Find(Card->cardId) : (Gems > 0 ? Offer->Fallbacks.Find(Gems) : INDEX_NONE);
	if (Slot == INDEX_NONE)
	{
		return;
	}
	UCardHolder* Holder = Player->GetComponentByClass<UCardHolder>();
	if (Card && !Player->HasAuthority() && (!Holder || !Holder->ReserveShopCard(Card->cardId)))
	{
		Reject(*Offer, TEXT("Card inventory full. Nothing was spent."));
		return;
	}
	Offer->Chosen = Slot;
	Player->Server_SelectShopReward(Offer->Sequence, Slot);
}

void AProjectSneakCharacter::Server_SelectShopReward_Implementation(int32 Sequence, int32 Slot)
{
	UShopSystem* Shop = GetGameInstance()->GetSubsystem<UShopSystem>();
	auto* Session = Shop ? Shop->ServerOffers.Find(this) : nullptr;
	auto* Offer = Session ? Session->Previews.Find(Session->ActivePack) : nullptr;
	if (!HasAuthority() || !Offer || Offer->Sequence != Sequence || Offer->Price <= 0)
	{
		return;
	}
	Session->ActivePack = 0;
	if (Slot == INDEX_NONE)
	{
		return;
	}
	const int32 Price = Offer->Price;
	Offer->Price = 0; // Consume before callbacks, including synchronous listen-server RPCs.
	if (!CanShop(*this) || !Offer->Cards.IsValidIndex(Slot) || Price > (Offer->bPayGems ? GemCount : CoinCount)
		|| Offer->Fallbacks[Slot] > MAX_int32 - GemCount)
	{
		Client_ShopReceipt(Sequence, INDEX_NONE, CoinCount, GemCount);
		return;
	}
	const FGuid Id = Offer->Cards[Slot];
	UCardHolder* Holder = GetComponentByClass<UCardHolder>();
	if (Id.IsValid() && IsLocallyControlled() && (!Holder || Holder->AddCardToInventory(Id, 1) != 1))
	{
		Client_ShopReceipt(Sequence, INDEX_NONE, CoinCount, GemCount);
		return;
	}
	const int32 RewardGems = Offer->Fallbacks[Slot];
	if (Offer->bPayGems)
	{
		SetGemCount(GemCount - Price);
	}
	else
	{
		SetCoinCount(CoinCount - Price);
		if (RewardGems > 0)
		{
			SetGemCount(GemCount + RewardGems);
		}
	}
	Client_ShopReceipt(Sequence, Slot, CoinCount, GemCount);
}

void AProjectSneakCharacter::Client_ShopReceipt_Implementation(int32 Sequence, int32 Slot, int32 Coins, int32 Gems)
{
	UShopSystem* Shop = GetGameInstance()->GetSubsystem<UShopSystem>();
	auto* Offer = Shop ? Shop->LocalOffers.Find(this) : nullptr;
	if (!Offer || Offer->Sequence != Sequence || Offer->Chosen == INDEX_NONE)
	{
		return;
	}
	APSPlayerState* State = GetPlayerState<APSPlayerState>();
	UCardHolder* Holder = GetComponentByClass<UCardHolder>();
	if (Holder && !HasAuthority())
	{
		Holder->ReleaseShopCard();
	}
	if (Slot != Offer->Chosen || !Offer->Cards.IsValidIndex(Slot) || !State)
	{
		Shop->Reject(*Offer, TEXT("Purchase declined. Nothing was spent."));
		return;
	}
	const FGuid Id = Offer->Cards[Slot];
	if (Id.IsValid() && !HasAuthority() && (!Holder || Holder->AddCardToInventory(Id, 1) != 1))
	{
		Shop->Reject(*Offer, TEXT("Could not deliver the card. Check your inventory."));
		return;
	}
	Offer->Chosen = INDEX_NONE;
	Offer->Cards.Reset();
	Offer->Fallbacks.Reset();
	State->ApplyShopWallet(Coins, Gems);
	State->SavePlayerData(0);
	ShopEvent(Offer->Widget.Get(), TEXT("HideOptions"));
	ShopEvent(Offer->Widget.Get(), TEXT("UpdateGemAndCoin"));
}

void UShopSystem::CloseShop(AProjectSneakCharacter* Player)
{
	if (FLocalOffer* Offer = LocalOffers.Find(Player))
	{
		ShopEvent(Offer->Widget.Get(), TEXT("HideOptions"));
		Offer->Widget.Reset();
		if (Offer->Chosen == INDEX_NONE)
		{
			if (Offer->bWaiting || !Offer->Cards.IsEmpty())
			{
				Player->Server_SelectShopReward(Offer->Sequence, INDEX_NONE);
			}
			Offer->bWaiting = false;
			Offer->Cards.Reset();
			Offer->Fallbacks.Reset();
		}
	}
}
