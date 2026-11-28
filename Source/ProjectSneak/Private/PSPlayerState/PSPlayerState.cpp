#include "PSPlayerState/PSPlayerState.h"
#include "ProjectSneakCharacter.h"
#include "Data/PSSaveGame.h"
#include "Card/CardHolder.h"
#include "Card/Card.h"
#include "Engine/DataTable.h"
#include "Kismet/GameplayStatics.h"
#include "SubSystems/GameManager.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
	bool IsDeckEditingHub(const UObject* WorldContext)
	{
		return UGameplayStatics::GetCurrentLevelName(WorldContext) == TEXT("Lvl_TutoHub");
	}

	TArray<FGuid> GetDeckCardIds(const UCardHolder& CardHolder)
	{
		TArray<FGuid> CardIds;
		CardIds.Reserve(CardHolder.deckCards.Num());
		for (const UCard* Card : CardHolder.deckCards)
		{
			if (IsValid(Card))
			{
				CardIds.Add(Card->cardId);
			}
		}
		return CardIds;
	}

	TArray<FGuid> GetStarterDeck(EPlayerClass PlayerClass)
	{
		static const FName StarterRows[] = {
			TEXT("Starter_Strange"), TEXT("Starter_Strength"), TEXT("Starter_Sneak"), TEXT("Starter_Support")
		};
		const int32 ClassIndex = static_cast<int32>(PlayerClass);
		if (ClassIndex >= UE_ARRAY_COUNT(StarterRows))
		{
			return {};
		}

		const UDataTable* Table = LoadObject<UDataTable>(nullptr,
			TEXT("/Game/ProjectSneak/Blueprints/Cards/StoredDecks.StoredDecks"));
		const UScriptStruct* RowStruct = Table ? Table->GetRowStruct() : nullptr;
		const uint8* Row = Table ? Table->FindRowUnchecked(StarterRows[ClassIndex]) : nullptr;
		if (!RowStruct || !Row)
		{
			return {};
		}

		// The Blueprint row stores card classes. Use the field's authored name in editor and cooked builds.
		for (TFieldIterator<FArrayProperty> It(RowStruct); It; ++It)
		{
			const FClassProperty* CardClassProperty = CastField<FClassProperty>(It->Inner);
			if (RowStruct->GetAuthoredNameForField(*It) != TEXT("Deck") || !CardClassProperty)
			{
				continue;
			}

			FScriptArrayHelper Deck(*It, It->ContainerPtrToValuePtr<void>(Row));
			TArray<FGuid> CardIds;
			CardIds.Reserve(Deck.Num());
			for (int32 Index = 0; Index < Deck.Num(); ++Index)
			{
				UClass* CardClass = Cast<UClass>(CardClassProperty->GetObjectPropertyValue(Deck.GetRawPtr(Index)));
				if (const UCard* Card = CardClass ? CardClass->GetDefaultObject<UCard>() : nullptr; Card && Card->cardId.IsValid())
				{
					CardIds.Add(Card->cardId);
				}
			}
			return CardIds;
		}
		return {};
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerAuthoredStarterDeckTest,
	"MulliganKeep.Multiplayer.PlayerSave.AuthoredStarterDeck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FPlayerAuthoredStarterDeckTest::RunTest(const FString& Parameters)
{
	const TArray<FGuid> StrangeDeck = GetStarterDeck(EPlayerClass::Default);
	for (const EPlayerClass PlayerClass : {EPlayerClass::Default, EPlayerClass::Scout, EPlayerClass::Hacker, EPlayerClass::Enforcer})
	{
		const TArray<FGuid> Deck = GetStarterDeck(PlayerClass);
		if (!TestEqual(TEXT("The authored starter deck includes all ten entries"), Deck.Num(), 10))
		{
			continue;
		}
		TestTrue(TEXT("Starter card copies are kept in order"), Deck[0] == Deck[1] && Deck[6] == Deck[7] && Deck[7] == Deck[8]);
		if (PlayerClass != EPlayerClass::Default && StrangeDeck.IsValidIndex(6))
		{
			TestTrue(TEXT("Every character uses their own authored class card"), Deck[6] != StrangeDeck[6]);
		}
	}
	return true;
}
#endif

void APSPlayerState::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	PendingPlayerRestore.Reset();
	if (GetWorld())
	{
		GetWorldTimerManager().ClearTimer(RestoreTimerHandle);
	}
	OnPawnSet.RemoveDynamic(this, &APSPlayerState::HandleRestorePawnSet);

	const UGameInstance* GameInstance = GetGameInstance();
	if (UGameManager* GameManager = GameInstance ? GameInstance->GetSubsystem<UGameManager>() : nullptr)
	{
		GameManager->onGameReady.RemoveDynamic(this, &APSPlayerState::SchedulePendingRestore);
	}

	Super::EndPlay(EndPlayReason);
}

void APSPlayerState::UploadReadyState_Implementation(bool isReady)
{
	bIsReady = isReady;
	OnReadyStateChanged.Broadcast(bIsReady);
}

void APSPlayerState::UploadPlayerSetting_Implementation(const FPlayerSetting& setting)
{
	PlayerSetting = setting;
}

void APSPlayerState::RefreshPlayerSetting(APawn* playerPawn)
{
	if (bIsRestoringPlayer || PendingPlayerRestore.IsSet())
	{
		return;
	}
	if (!playerPawn)
	{
		playerPawn = GetPawn();
	}
	auto player = Cast<AProjectSneakCharacter>(playerPawn);

	if (!player)
	{
		return;
	}

	auto cardHolder = player->GetComponentByClass<UCardHolder>();
	if (!IsValid(cardHolder) || RestoredDeckHolder.Get() != cardHolder)
	{
		return;
	}

	PlayerSetting.character = player->characterClass;
	PlayerSetting.deck = GetDeckCardIds(*cardHolder);
	PlayerSetting.bIsRunDeck = !cardHolder->isLocked && !IsDeckEditingHub(this);
}

void APSPlayerState::RefreshPlayerSave(APawn* playerPawn)
{
	if (bIsRestoringPlayer || PendingPlayerRestore.IsSet())
	{
		return;
	}
	if (!playerPawn)
	{
		playerPawn = GetPawn();
	}
	auto player = Cast<AProjectSneakCharacter>(playerPawn);

	if (!player)
	{
		return;
	}

	auto cardHolder = player->GetComponentByClass<UCardHolder>();
	if (IsValid(cardHolder) && RestoredDeckHolder.Get() != cardHolder)
	{
		return;
	}
	PlayerSave.coins = player->GetCoinCount();
	PlayerSave.gems = player->GetGemCount();
	if (!IsValid(cardHolder))
	{
		return;
	}
	PlayerSave.cardInventory = cardHolder->cardInventory;

	// The hub can return with an unlocked holder after a run.
	if (!cardHolder->isLocked && !IsDeckEditingHub(this))
	{
		return;
	}

	TArray<FGuid> Deck = GetDeckCardIds(*cardHolder);
	if (Deck.IsEmpty() && !bCanSaveEmptyPreset)
	{
		return;
	}
	PlayerSave.selectedCharacter = player->characterClass;
	FCharacterSave& CharacterSave = PlayerSave.characterSet.FindOrAdd(player->characterClass);
	CharacterSave.deckPreset = MoveTemp(Deck);
	CharacterSave.bHasDeckPreset = true;
	bCanSaveEmptyPreset = true;
}

bool APSPlayerState::HasSaveData(int playerIndex)
{
	return UGameplayStatics::DoesSaveGameExist(TEXT("save00"), playerIndex);;
}

void APSPlayerState::SavePlayerData(int playerIndex)
{
	if (bIsRestoringPlayer || PendingPlayerRestore.IsSet())
	{
		return;
	}
	if (IsDeckEditingHub(this))
	{
		const APawn* Pawn = GetPawn();
		const UCardHolder* RestoredHolder = RestoredDeckHolder.Get();
		if (!Pawn || !RestoredHolder || Pawn->GetComponentByClass<UCardHolder>() != RestoredHolder)
		{
			return;
		}
	}
	RefreshPlayerSave();

	if (UPSSaveGame* save = Cast<UPSSaveGame>(UGameplayStatics::CreateSaveGameObject(UPSSaveGame::StaticClass())))
	{
		save->playerSave = PlayerSave;
		UGameplayStatics::AsyncSaveGameToSlot(save, TEXT("save00"), playerIndex);
	}
}

void APSPlayerState::LoadPlayerData(int playerIndex)
{
	UPSSaveGame* save = Cast<UPSSaveGame>(UGameplayStatics::LoadGameFromSlot(TEXT("save00"), playerIndex));
	if (!save)
	{
		return;
	}

	PendingPlayerRestore = FPendingPlayerRestore{save->playerSave, {}};
	ApplyPendingRestore();
}

void APSPlayerState::ReloadFromCache(const FPlayerSave& saveData, const FPlayerSetting& settingData)
{
	PendingPlayerRestore = FPendingPlayerRestore{saveData, settingData};
	SchedulePendingRestore();
}

void APSPlayerState::SchedulePendingRestore()
{
	if (PendingPlayerRestore.IsSet() && GetWorld() && !GetWorldTimerManager().TimerExists(RestoreTimerHandle))
	{
		// Possession and game-ready notifications can fire before their caller finishes initialization.
		RestoreTimerHandle = GetWorldTimerManager().SetTimerForNextTick(this, &APSPlayerState::ApplyPendingRestore);
	}
}

void APSPlayerState::HandleRestorePawnSet(APlayerState*, APawn* NewPawn, APawn*)
{
	if (IsValid(Cast<AProjectSneakCharacter>(NewPawn)))
	{
		SchedulePendingRestore();
	}
}

void APSPlayerState::ApplyPendingRestore()
{
	if (!PendingPlayerRestore.IsSet() || !GetWorld())
	{
		return;
	}
	GetWorldTimerManager().ClearTimer(RestoreTimerHandle);

	AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(GetPawn());
	if (!IsValid(Player))
	{
		OnPawnSet.AddUniqueDynamic(this, &APSPlayerState::HandleRestorePawnSet);
		return;
	}

	const UGameInstance* GameInstance = GetGameInstance();
	UGameManager* GameManager = GameInstance ? GameInstance->GetSubsystem<UGameManager>() : nullptr;
	if (GameManager && !GameManager->IsGameReady())
	{
		GameManager->onGameReady.AddUniqueDynamic(this, &APSPlayerState::SchedulePendingRestore);
		return;
	}

	OnPawnSet.RemoveDynamic(this, &APSPlayerState::HandleRestorePawnSet);
	if (GameManager)
	{
		GameManager->onGameReady.RemoveDynamic(this, &APSPlayerState::SchedulePendingRestore);
	}

	const FPendingPlayerRestore Restore = MoveTemp(PendingPlayerRestore.GetValue());
	PendingPlayerRestore.Reset();
	ReloadFromSave(Restore.Save, Restore.Settings.IsSet() ? &Restore.Settings.GetValue() : nullptr);
}

void APSPlayerState::ReloadFromSave(const FPlayerSave& saveData, const FPlayerSetting* cachedSetting)
{
	AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(GetPawn());
	if (!IsValid(Player))
	{
		return;
	}

	TGuardValue<bool> RestoreGuard(bIsRestoringPlayer, true);
	PlayerSave = saveData;
	Player->SetCoinCount(saveData.coins);
	Player->SetGemCount(saveData.gems);

	const EPlayerClass PlayerClass = PlayerSave.selectedCharacter;
	UCardHolder* CardHolder = Player->GetComponentByClass<UCardHolder>();
	if (IsValid(CardHolder))
	{
		CardHolder->cardInventory = PlayerSave.cardInventory;
		CardHolder->OnSwitchCharacter(PlayerClass);
	}
	// The owning client needs the restored class immediately while its switch RPC makes the round trip.
	Player->characterClass = PlayerClass;
	Player->RequestSwitchCharacter(PlayerClass);
	if (!IsValid(CardHolder) || Player != GetPawn())
	{
		return;
	}

	FCharacterSave& CharacterSave = PlayerSave.characterSet.FindOrAdd(PlayerClass);
	const bool bInHub = IsDeckEditingHub(this);
	const bool bContinueRun = cachedSetting && cachedSetting->bIsRunDeck && !bInHub;
	const bool bUseCachedDeck = bContinueRun || (cachedSetting && !cachedSetting->bIsRunDeck && !cachedSetting->deck.IsEmpty());
	CardHolder->RestoreDeck(bUseCachedDeck ? cachedSetting->deck : CharacterSave.deckPreset);

	const bool bSavedEmptyPreset = CharacterSave.bHasDeckPreset && CharacterSave.deckPreset.IsEmpty();
	if (!bContinueRun && CardHolder->deckCards.IsEmpty() && !bSavedEmptyPreset)
	{
		if (bUseCachedDeck && !CharacterSave.deckPreset.IsEmpty())
		{
			CardHolder->RestoreDeck(CharacterSave.deckPreset);
		}
		if (CardHolder->deckCards.IsEmpty())
		{
			CardHolder->RestoreDeck(GetStarterDeck(PlayerClass));
		}
		if (CardHolder->deckCards.IsEmpty())
		{
			CardHolder->RestoreOwnedPermanentDeck();
		}
		if (!CardHolder->deckCards.IsEmpty())
		{
			CharacterSave.deckPreset = GetDeckCardIds(*CardHolder);
		}
	}

	PlayerSetting.character = PlayerClass;
	PlayerSetting.deck = GetDeckCardIds(*CardHolder);
	PlayerSetting.bIsRunDeck = bContinueRun;
	if (!bContinueRun && !PlayerSetting.deck.IsEmpty() && CharacterSave.deckPreset.IsEmpty())
	{
		CharacterSave.deckPreset = PlayerSetting.deck;
	}
	CharacterSave.bHasDeckPreset |= !CharacterSave.deckPreset.IsEmpty();
	RestoredDeckHolder = CardHolder;
	bCanSaveEmptyPreset = !PlayerSetting.deck.IsEmpty() || bSavedEmptyPreset;
}

void APSPlayerState::OnSwitchCharacter(EPlayerClass playerClass)
{
	if (PlayerSave.selectedCharacter == playerClass)
	{
		return;
	}
	auto playerPawn = GetPawn();
	auto player = Cast<AProjectSneakCharacter>(playerPawn);

	if (!player)
	{
		return;
	}

	auto cardHolder = player->GetComponentByClass<UCardHolder>();
	if (!cardHolder)
	{
		return;
	}

	PlayerSave.selectedCharacter = playerClass;

	FCharacterSave save = PlayerSave.characterSet.FindOrAdd(playerClass);
	for (auto& cardId: save.deckPreset)
	{
		int outIndex;
		cardHolder->AddCardToDeck(cardId, outIndex);
	}
	if (RestoredDeckHolder.Get() == cardHolder)
	{
		bCanSaveEmptyPreset = save.bHasDeckPreset || !cardHolder->deckCards.IsEmpty();
	}
}


void APSPlayerState::CopyProperties(APlayerState* NewPS)
{
	Super::CopyProperties(NewPS);

	//auto* newState = Cast<APSPlayerState>(NewPS);
	//if (newState)
	//{
	//	newState->bIsReady = bIsReady;
	//	newState->PlayerSave = PlayerSave;
	//	newState->PlayerSetting = PlayerSetting;
	//}
}

void APSPlayerState::OverrideWith(APlayerState* OldPS)
{
	Super::OverrideWith(OldPS);

	//auto* oldState = Cast<APSPlayerState>(OldPS);
	//if (oldState)
	//{
	//	bIsReady = oldState->bIsReady;
	//	PlayerSave = oldState->PlayerSave;
	//	PlayerSetting = oldState->PlayerSetting;
	//}
}

void APSPlayerState::SavePlayerOptionSettings(int playerIndex, FPlayerOptionSettings newOptions)
{
	ReloadFromOptionSettings(newOptions);
	UPSOptionsSave::SaveOptions(playerIndex, PlayerOptionSettings);
}

void APSPlayerState::LoadPlayerOptionSettings(int playerIndex)
{
	ReloadFromOptionSettings(UPSOptionsSave::LoadOptions(playerIndex));
}

void APSPlayerState::ReloadFromOptionSettings(FPlayerOptionSettings playerOptions)
{
	playerOptions.SanitizeAudioVolumes();
	PlayerOptionSettings = playerOptions;
	PlayerOptionSettings.ApplyAudioVolumes();
}
