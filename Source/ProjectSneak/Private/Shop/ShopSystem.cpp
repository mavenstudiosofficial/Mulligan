// Fill out your copyright notice in the Description page of Project Settings.
#include "Shop/ShopSystem.h"
#include "Shop/ShopDatabase.h"
#include "ProjectSneakCharacter.h"
#include "Blueprint/UserWidget.h"
#include "Card/Card.h"
#include "Card/CardHolder.h"
#include "Card/CardSystem.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Components/Widget.h"
#include "Data/PSAssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "SubSystems/GameManager.h"

namespace
{
	constexpr float RejectedPurchaseDuration = 0.40f;
	constexpr float PackRockDegrees = 5.5f;
	constexpr float PackScalePulse = 0.04f;
	constexpr float CurrencyRockDegrees = 4.f;
	constexpr float CurrencyScalePulse = 0.05f;
	const FName PackArtworkName(TEXT("Niagara_CardPack"));
	const FName PackCircleName(TEXT("Niagara_PackCircle"));
	const FName PackPriceName(TEXT("PriceText"));
}

void UShopSystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Collection.InitializeDependency(UGameManager::StaticClass());                                                                                                                                                                                                                                                                                                                                

	auto gameInstance = GetWorld()->GetGameInstance();
	auto gameManager = gameInstance->GetSubsystem<UGameManager>();

	gameManager->AddPendingSystem(*this);

	UPSAssetManager::LoadAssetAsync(SHOP_DB_ID, false, OnLoaded(_OnDatabaseLoaded));
}

void UShopSystem::GenerateShopItems(TArray<FShopItem>& result)
{
	if (m_shopData == nullptr)
	{
		return;
	}

	for (auto& sourceItem : m_shopData->consumableItems)
	{
		FShopItem item = FShopItem();

		item.texture = sourceItem.texture;
		item.rarity = sourceItem.rarity;

		item.cardAmount = sourceItem.cardAmount;
		item.goldPrice = sourceItem.goldPrice;
		item.isDefaultCard = false;

		item.gemFallback = sourceItem.gemFallback;
		item.powerDistribution = sourceItem.powerDistribution;

		result.Add(item);
	}

	for (auto& sourceItem : m_shopData->defaultItems)
	{
		FShopItem item = FShopItem();

		item.texture = sourceItem.texture;
		item.rarity = sourceItem.rarity;

		item.cardAmount = sourceItem.cardAmount;
		item.gemPrice = sourceItem.gemPrice;
		item.isDefaultCard = true;

		item.powerDistribution = sourceItem.powerDistribution;

		result.Add(item);
	}
}

void UShopSystem::Deinitialize()
{
	FTSTicker::RemoveTicker(RejectedPurchaseTicker);
	RejectedPurchaseTicker.Reset();
	for (const auto& Entry : RejectedPurchaseWidgets)
	{
		if (UWidget* Widget = Entry.Key.Get())
		{
			Entry.Value.Restore(*Widget);
		}
	}
	RejectedPurchaseWidgets.Reset();
	Super::Deinitialize();
}

void UShopSystem::ShowInsufficientFundsFeedback(UWidget* Pack, UWidget* CurrencyIcon, UWidget* CurrencyAmount)
{
	if (UUserWidget* PackEntry = Cast<UUserWidget>(Pack))
	{
		// Move the artwork and the price independently so the price never inherits the pack's pivot.
		AnimateRejectedPurchaseWidget(PackEntry->GetWidgetFromName(PackArtworkName), EFeedbackTarget::PackArtwork);
		AnimateRejectedPurchaseWidget(PackEntry->GetWidgetFromName(PackCircleName), EFeedbackTarget::PackArtwork);
		AnimateRejectedPurchaseWidget(PackEntry->GetWidgetFromName(PackPriceName), EFeedbackTarget::CurrencyText);
	}
	else
	{
		AnimateRejectedPurchaseWidget(Pack, EFeedbackTarget::PackArtwork);
	}
	AnimateRejectedPurchaseWidget(CurrencyIcon, EFeedbackTarget::CurrencyIcon);
	AnimateRejectedPurchaseWidget(CurrencyAmount, EFeedbackTarget::CurrencyText);
	if (!RejectedPurchaseWidgets.IsEmpty() && !RejectedPurchaseTicker.IsValid())
	{
		RejectedPurchaseTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::TickRejectedPurchaseFeedback));
	}
}

void UShopSystem::AnimateRejectedPurchaseWidget(UWidget* Widget, EFeedbackTarget Target)
{
	if (!IsValid(Widget))
	{
		return;
	}

	const TWeakObjectPtr<UWidget> Key(Widget);
	if (FRejectedPurchaseFeedback* Existing = RejectedPurchaseWidgets.Find(Key))
	{
		Existing->Elapsed = 0.f;
		return;
	}

	FRejectedPurchaseFeedback Feedback;
	Feedback.Target = Target;
	if (Target == EFeedbackTarget::CurrencyIcon)
	{
		const UImage* Icon = Cast<UImage>(Widget);
		if (!Icon)
		{
			return;
		}
		Feedback.RestColor = FSlateColor(Icon->GetColorAndOpacity());
	}
	else if (Target == EFeedbackTarget::CurrencyText)
	{
		const UTextBlock* Amount = Cast<UTextBlock>(Widget);
		if (!Amount)
		{
			return;
		}
		Feedback.RestColor = Amount->GetColorAndOpacity();
	}
	if (Target != EFeedbackTarget::CurrencyIcon)
	{
		Feedback.RestAngle = Widget->GetRenderTransform().Angle;
		Feedback.RestScale = Widget->GetRenderTransform().Scale;
		Feedback.RestPivot = Widget->GetRenderTransformPivot();
		Widget->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
	}

	RejectedPurchaseWidgets.Add(Key, Feedback);
}

void UShopSystem::FRejectedPurchaseFeedback::SetTint(UWidget& Widget, const FSlateColor& Tint) const
{
	if (UImage* Icon = Cast<UImage>(&Widget))
	{
		Icon->SetColorAndOpacity(Tint.GetSpecifiedColor());
	}
	else if (UTextBlock* Amount = Cast<UTextBlock>(&Widget))
	{
		Amount->SetColorAndOpacity(Tint);
	}
}

void UShopSystem::FRejectedPurchaseFeedback::Restore(UWidget& Widget) const
{
	if (Target != EFeedbackTarget::CurrencyIcon)
	{
		Widget.SetRenderTransformAngle(RestAngle);
		Widget.SetRenderScale(RestScale);
		Widget.SetRenderTransformPivot(RestPivot);
	}
	if (Target != EFeedbackTarget::PackArtwork)
	{
		SetTint(Widget, RestColor);
	}
}

bool UShopSystem::TickRejectedPurchaseFeedback(float DeltaSeconds)
{
	for (auto Entry = RejectedPurchaseWidgets.CreateIterator(); Entry; ++Entry)
	{
		UWidget* Widget = Entry.Key().Get();
		if (!Widget)
		{
			Entry.RemoveCurrent();
			continue;
		}

		FRejectedPurchaseFeedback& Feedback = Entry.Value();
		Feedback.Elapsed += DeltaSeconds;
		const float Progress = FMath::Clamp(Feedback.Elapsed / RejectedPurchaseDuration, 0.f, 1.f);
		if (Progress >= 1.f)
		{
			Feedback.Restore(*Widget);
			Entry.RemoveCurrent();
			continue;
		}

		const float Envelope = FMath::Sin(Progress * PI);
		if (Feedback.Target != EFeedbackTarget::CurrencyIcon)
		{
			const bool bPackArtwork = Feedback.Target == EFeedbackTarget::PackArtwork;
			const float RockDegrees = bPackArtwork ? PackRockDegrees : CurrencyRockDegrees;
			const float ScalePulse = bPackArtwork ? PackScalePulse : CurrencyScalePulse;
			const float Rock = Envelope * FMath::Sin(Progress * 4.f * PI);
			Widget->SetRenderTransformAngle(Feedback.RestAngle + Rock * RockDegrees);
			Widget->SetRenderScale(Feedback.RestScale * (1.f + Rock * ScalePulse));
		}
		if (Feedback.Target != EFeedbackTarget::PackArtwork)
		{
			const FLinearColor Original = Feedback.RestColor.GetSpecifiedColor();
			const FLinearColor Red(1.f, 0.08f, 0.08f, Original.A);
			const FLinearColor Tint = FMath::Lerp(Original, Red, Envelope);
			Feedback.SetTint(*Widget, FSlateColor(Tint));
		}
	}

	if (RejectedPurchaseWidgets.IsEmpty())
	{
		RejectedPurchaseTicker.Reset();
		return false;
	}
	return true;
}

void UShopSystem::GetOptions(UCardHolder* cardHolder, const FShopItem& shopItem, TArray<FShopOption>& options)
{
	options.Reset();
	if (!IsValid(cardHolder))
	{
		return;
	}
	// The authored ShowOptions event calls this synchronously. Never reroll an acknowledged offer.
	const FLocalOffer* Offer = LocalOffers.Find(Cast<AProjectSneakCharacter>(cardHolder->GetOwner()));
	if (Offer && !Offer->Cards.IsEmpty())
	{
		UCardSystem* Library = GetGameInstance()->GetSubsystem<UCardSystem>();
		for (int32 Slot = 0; Slot < Offer->Cards.Num(); ++Slot)
		{
			FShopOption& Option = options.AddDefaulted_GetRef();
			Option.card = Offer->Cards[Slot].IsValid() ? Library->GetDefaultCard(Offer->Cards[Slot]) : nullptr;
			Option.gemAmount = Offer->Fallbacks[Slot];
		}
		return;
	}
	RollOptions(cardHolder, shopItem, nullptr, options);
}

void UShopSystem::RollOptions(UCardHolder* Holder, const FShopItem& Item, const TArray<FGuid>* Exhausted, TArray<FShopOption>& Options)
{
	UCardSystem* Library = GetGameInstance()->GetSubsystem<UCardSystem>();
	if (!m_shopData || !Library || !IsValid(Holder))
	{
		return;
	}
	struct FTier
	{
		int32 Ceiling = 0;
		TArray<UCard*> Cards;
		int32 Gems = 0;
	};
	TArray<FTier> Tiers;
	int32 Weight = 0;
	for (const auto& Entry : Item.powerDistribution)
	{
		if (Entry.Value <= 0 || Entry.Value > MAX_int32 - Weight)
		{
			continue;
		}
		FTier Tier;
		TArray<TSubclassOf<UCard>> Classes;
		Library->GetAllCardsOfRarity(Entry.Key, Classes);
		bool bHasConsumables = false;
		for (const auto& Type : Classes)
		{
			UCard* Card = Type ? Type.GetDefaultObject() : nullptr;
			if (!Card || !Card->cardId.IsValid())
			{
				continue;
			}
			const bool bConsumable = Card->type == FCardType::Consumable;
			bHasConsumables |= bConsumable;
			const bool bPermanent = Card->type == FCardType::Default ||
				(Card->type == FCardType::Class && Holder->IsCardClassMatch(Card->classType));
			if (!(Item.isDefaultCard ? bPermanent : bConsumable))
			{
				continue;
			}
			// Remote inventories live in the owner's local profile. They can exclude cards, never add candidates.
			const int32 Limit = bConsumable ? 999999 : Library->GetMaxInventoryAmount(Entry.Key);
			if (Exhausted ? !Exhausted->Contains(Card->cardId) : Holder->GetInventoryAmount(Card->cardId) < Limit)
			{
				Tier.Cards.Add(Card);
			}
		}
		if (Tier.Cards.IsEmpty())
		{
			Tier.Gems = !Item.isDefaultCard && !bHasConsumables ? Item.gemFallback.FindRef(Entry.Key) : 0;
			if (Tier.Gems <= 0)
			{
				continue;
			}
		}
		Weight += Entry.Value;
		Tier.Ceiling = Weight;
		Tiers.Add(MoveTemp(Tier));
	}
	for (int32 Slot = 0; Weight > 0 && Slot < Item.cardAmount; ++Slot)
	{
		const int32 Roll = FMath::RandHelper(Weight);
		const FTier* Tier = Tiers.FindByPredicate([Roll](const FTier& Candidate) { return Roll < Candidate.Ceiling; });
		FShopOption& Option = Options.AddDefaulted_GetRef();
		Option.card = Tier->Cards.IsEmpty() ? nullptr : Tier->Cards[FMath::RandHelper(Tier->Cards.Num())];
		Option.gemAmount = Tier->Gems;
	}
}

void UShopSystem::_OnDatabaseLoaded(FGuid guid)
{
	UE_LOG(LogTemp, Display, TEXT("card database loaded:%s"), *guid.ToString());

	auto data = UPSAssetManager::GetLoadedAsset<UShopDatabase>(guid);

	m_shopData = data.assetPtr;

	auto gameInstance = GetWorld()->GetGameInstance();
	auto gameManager = gameInstance->GetSubsystem<UGameManager>();

	gameManager->MakeSystemReady(*this);
}
