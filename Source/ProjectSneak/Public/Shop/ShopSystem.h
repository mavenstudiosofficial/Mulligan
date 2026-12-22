// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Card/Card.h"
#include "Containers/Ticker.h"
#include "Shop/ShopDatabase.h"
#include "Styling/SlateColor.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ShopSystem.generated.h"

class AProjectSneakCharacter;
class UUserWidget;
class UCardHolder;
class UShopDatabase;
class UWidget;

USTRUCT(BlueprintType)
struct PROJECTSNEAK_API FShopItem
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadOnly, Category = "ShopItem")
	int gemPrice = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ShopItem")
	int goldPrice = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ShopItem")
	UTexture2D* texture = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "ShopItem")
	FShopItemRarity rarity = FShopItemRarity::Basic;

	UPROPERTY(BlueprintReadOnly, Category = "ShopItem")
	bool isDefaultCard = false;

	int cardAmount = 0;
	TMap<FCardRarity, int> gemFallback;
	TMap<FCardRarity, int> powerDistribution;
};

USTRUCT(BlueprintType)
struct PROJECTSNEAK_API FShopOption
{
	GENERATED_BODY()
public:
	UPROPERTY(BlueprintReadOnly, Category = "ShopOption")
	int gemAmount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ShopOption")
	UCard* card = nullptr;
};


UCLASS()
class PROJECTSNEAK_API UShopSystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "ShopSystem")
	void GenerateShopItems(TArray<FShopItem>& result);

	UFUNCTION(BlueprintCallable, Category = "ShopSystem")
	void GetOptions(UCardHolder* cardHolder, const FShopItem& shopItem, TArray<FShopOption>& options);

	UFUNCTION(BlueprintCallable, Category = "ShopSystem")
	void ShowInsufficientFundsFeedback(UWidget* Pack, UWidget* CurrencyIcon, UWidget* CurrencyAmount);

	UFUNCTION(BlueprintCallable, Category = "ShopSystem")
	void RequestPurchase(UUserWidget* ShopWidget, UWidget* Pack, AProjectSneakCharacter* Player, const FShopItem& Item);

	UFUNCTION(BlueprintCallable, Category = "ShopSystem")
	void ChooseReward(AProjectSneakCharacter* Player, UCard* Card, int32 Gems);

	UFUNCTION(BlueprintCallable, Category = "ShopSystem")
	void CloseShop(AProjectSneakCharacter* Player);

private:
	friend class AProjectSneakCharacter;

	struct FOffer
	{
		int32 Sequence = 0;
		int32 Price = 0;
		bool bPayGems = false;
		TArray<FGuid> Cards;
		TArray<int32> Fallbacks;
	};
	struct FLocalOffer : FOffer
	{
		TWeakObjectPtr<UUserWidget> Widget;
		TWeakObjectPtr<UWidget> Pack;
		FShopItem Item;
		bool bWaiting = false;
		int32 Chosen = INDEX_NONE;
	};
	TMap<TWeakObjectPtr<AProjectSneakCharacter>, FLocalOffer> LocalOffers;
	struct FServerOffers
	{
		int32 Latest = 0;
		int32 ActivePack = 0;
		TMap<int32, FOffer> Previews;
	};
	TMap<TWeakObjectPtr<AProjectSneakCharacter>, FServerOffers> ServerOffers;
	void Reject(FLocalOffer& Offer, const FString& Message);
	void RollOptions(UCardHolder* Holder, const FShopItem& Item, const TArray<FGuid>* Exhausted, TArray<FShopOption>& Options);

	enum class EFeedbackTarget : uint8
	{
		PackArtwork,
		CurrencyIcon,
		CurrencyText
	};

	struct FRejectedPurchaseFeedback
	{
		EFeedbackTarget Target = EFeedbackTarget::PackArtwork;
		float Elapsed = 0.f;
		float RestAngle = 0.f;
		FVector2D RestScale = FVector2D(1.f, 1.f);
		FVector2D RestPivot = FVector2D::ZeroVector;
		FSlateColor RestColor{FLinearColor::White};

		void SetTint(UWidget& Widget, const FSlateColor& Tint) const;
		void Restore(UWidget& Widget) const;
	};

	TMap<TWeakObjectPtr<UWidget>, FRejectedPurchaseFeedback> RejectedPurchaseWidgets;
	FTSTicker::FDelegateHandle RejectedPurchaseTicker;

	void AnimateRejectedPurchaseWidget(UWidget* Widget, EFeedbackTarget Target);
	bool TickRejectedPurchaseFeedback(float DeltaSeconds);

	UShopDatabase* m_shopData;

	const FGuid SHOP_DB_ID = FGuid("771D2A0F40BBB1973AC486994FBB35D3");

	void _OnDatabaseLoaded(FGuid guid);
};
