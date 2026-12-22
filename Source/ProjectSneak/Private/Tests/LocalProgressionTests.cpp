#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING && !UE_BUILD_TEST

#include "Algo/Reverse.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Card/CardHolder.h"
#include "Card/CardSystem.h"
#include "Components/Button.h"
#include "Data/PSSaveGame.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Interactive/Interactive.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ProjectSneakCharacter.h"
#include "PSPlayerState/PSPlayerState.h"
#include "TimerManager.h"
#include "UI/LocalProfileWidget.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace
{
	bool ProgressionCheck(const TCHAR* Name, bool bPassed)
	{
		UE_LOG(LogTemp, Display, TEXT("[LocalProgressionQA] %s: %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"), Name);
		return bPassed;
	}

	struct FHubSeat
	{
		APSPlayerState* State;
		AProjectSneakCharacter* Pawn;
		UCardHolder* Holder;

		FHubSeat(UWorld* World, int32 Index)
		{
			APlayerController* Controller = UGameplayStatics::GetPlayerController(World, Index);
			State = Controller ? Controller->GetPlayerState<APSPlayerState>() : nullptr;
			Pawn = Controller ? Cast<AProjectSneakCharacter>(Controller->GetPawn()) : nullptr;
			Holder = Pawn ? Pawn->GetComponentByClass<UCardHolder>() : nullptr;
		}

		bool IsReady() const
		{
			return State && Holder && Pawn->GetClass()->GetName() == TEXT("BP_Player_C") && State->CanSwitchLocalProfile();
		}

		UUserWidget* GetCrosshair() const
		{
			const FObjectPropertyBase* Property = Pawn ? FindFProperty<FObjectPropertyBase>(Pawn->GetClass(), TEXT("Crosshair")) : nullptr;
			return Property ? Cast<UUserWidget>(Property->GetObjectPropertyValue_InContainer(Pawn)) : nullptr;
		}

		ULocalProfileWidget* FindPicker() const
		{
			TArray<UUserWidget*> Widgets;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(Pawn, Widgets, ULocalProfileWidget::StaticClass());
			for (UUserWidget* Widget : Widgets)
			{
				if (Widget->GetOwningPlayer() == Pawn->GetController())
				{
					return Cast<ULocalProfileWidget>(Widget);
				}
			}
			return nullptr;
		}

		bool HasDeck(const TArray<FGuid>& Expected) const
		{
			if (!Holder->handCards.IsEmpty() || Holder->deckCards.Num() != Expected.Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < Expected.Num(); ++Index)
			{
				const UCard* Card = Holder->deckCards[Index];
				if (!IsValid(Card) || Card->cardId != Expected[Index])
				{
					return false;
				}
			}
			return true;
		}
	};

	struct FProgressionDecks
	{
		TMap<FGuid, int32> Inventory;
		TArray<FGuid> First;
		TArray<FGuid> Second;

		bool Initialize(UCardSystem& System)
		{
			TArray<TSubclassOf<UCard>> Classes;
			System.GetAllCards(Classes);
			TArray<FGuid> Pool;
			for (const TSubclassOf<UCard>& Class : Classes)
			{
				const UCard* Card = Class.GetDefaultObject();
				if (Card && Card->classType == FCardClassType::NoClass && Card->type != FCardType::Temporary)
				{
					const int32 Copies = FMath::Min(System.GetMaxInventoryAmount(Card->rarity), System.GetMaxDeckAmount(Card->rarity));
					if (Copies > 0)
					{
						Inventory.Add(Card->cardId, Copies);
						for (int32 Copy = 0; Copy < Copies; ++Copy)
						{
							Pool.Add(Card->cardId);
						}
					}
				}
			}
			const int32 Size = System.GetDeckSize();
			if (Size < 1 || Pool.Num() < Size)
			{
				return false;
			}
			Pool.Sort();
			First.Append(Pool.GetData(), Size);
			Algo::Reverse(Pool);
			Second.Append(Pool.GetData(), Size);
			return First != Second;
		}

		FPlayerSave MakePlayer(int32 Coins, const TArray<FGuid>& Deck) const
		{
			FPlayerSave Save;
			Save.coins = Coins;
			Save.gems = Coins / 10;
			for (const FGuid& Id : Deck)
			{
				Save.cardInventory.FindOrAdd(Id)++;
			}
			FCharacterSave& Preset = Save.characterSet.FindOrAdd(EPlayerClass::Default);
			Preset.deckPreset = Deck;
			Preset.bHasDeckPreset = true;
			Save.characterSet.FindOrAdd(EPlayerClass::Scout).bHasDeckPreset = true;
			return Save;
		}
	};

	const UPSSaveGame* ReadProgressionSlot(const TCHAR* Name)
	{
		return Cast<UPSSaveGame>(UGameplayStatics::LoadGameFromSlot(Name, 0));
	}

	void ReportDeckMismatch(const FHubSeat& Seat, const TArray<FGuid>& Expected)
	{
		if (Seat.HasDeck(Expected))
		{
			return;
		}
		auto Report = [](const TCHAR* Label, const TArray<FGuid>& Ids)
		{
			const FString Values = FString::JoinBy(Ids, TEXT(","), [](const FGuid& Id) { return Id.ToString(); });
			UE_LOG(LogTemp, Display, TEXT("[LocalProgressionQA] %s (%d): %s"), Label, Ids.Num(), *Values);
		};
		TArray<FGuid> Live;
		for (const UCard* Card : Seat.Holder->deckCards)
		{
			Live.Add(IsValid(Card) ? Card->cardId : FGuid());
		}
		Report(TEXT("expected"), Expected);
		Report(TEXT("live"), Live);
		UE_LOG(LogTemp, Display, TEXT("[LocalProgressionQA] hand=%d class=%s"), Seat.Holder->handCards.Num(),
			*UEnum::GetValueAsString(Seat.Pawn->characterClass));
		if (const FCharacterSave* Preset = Seat.State->PlayerSave.characterSet.Find(Seat.Pawn->characterClass))
		{
			Report(TEXT("memory preset"), Preset->deckPreset);
		}
		if (const UPSSaveGame* Disk = ReadProgressionSlot(TEXT("save00")))
		{
			if (const FCharacterSave* Preset = Disk->playerSave.characterSet.Find(Seat.Pawn->characterClass))
			{
				Report(TEXT("save00 preset"), Preset->deckPreset);
			}
		}
	}

	bool HasSavedBalance(const TCHAR* Name, int32 Coins)
	{
		const UPSSaveGame* Save = ReadProgressionSlot(Name);
		return Save && Save->playerSave.coins == Coins;
	}

	bool UseClassChest(AProjectSneakCharacter& Player, EPlayerClass Target)
	{
		UClass* ChestType = LoadClass<AActor>(nullptr, TEXT("/Game/ProjectSneak/Blueprints/Environment/CharacterSelection/BP_CharSelectChest.BP_CharSelectChest_C"));
		TArray<AActor*> Chests;
		UGameplayStatics::GetAllActorsOfClass(&Player, ChestType, Chests);
		for (AActor* Chest : Chests)
		{
			const FProperty* Property = Chest->GetClass()->FindPropertyByName(TEXT("PlayerClass"));
			const FEnumProperty* Enum = CastField<FEnumProperty>(Property);
			const FNumericProperty* Value = Enum ? Enum->GetUnderlyingProperty() : CastField<FNumericProperty>(Property);
			if (Value && Value->IsInteger() && Value->GetUnsignedIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Chest)) == static_cast<uint8>(Target)
				&& Chest->GetClass()->ImplementsInterface(UInteractive::StaticClass()))
			{
				IInteractive::Execute_OnInteract(Chest, &Player);
				return true;
			}
		}
		return false;
	}

	bool SeedProgression(const FHubSeat& A, const FHubSeat& B, const FProgressionDecks& Decks)
	{
		const UPSSaveGame* Legacy = ReadProgressionSlot(TEXT("qa-legacy-input"));
		const FCharacterSave* Preset = Legacy ? Legacy->playerSave.characterSet.Find(Legacy->playerSave.selectedCharacter) : nullptr;
		if (!ProgressionCheck(TEXT("Seat one loads the pre-change save00 currency, class and exact deck"),
			Preset && !Preset->deckPreset.IsEmpty() && A.State->GetActiveLocalProfile() == 0
			&& A.Pawn->GetCoinCount() == Legacy->playerSave.coins && A.Pawn->GetGemCount() == Legacy->playerSave.gems
			&& A.Pawn->characterClass == Legacy->playerSave.selectedCharacter && A.HasDeck(Preset->deckPreset)))
		{
			return false;
		}

		FPlayerSave First = Decks.MakePlayer(137, Decks.First);
		First.cardInventory = Decks.Inventory;
		A.State->ReloadFromSave(First);
		B.State->ReloadFromSave(Decks.MakePlayer(864, Decks.Second));
		bool bOK = ProgressionCheck(TEXT("Both live holders equip separate full ordered decks"), A.HasDeck(Decks.First) && B.HasDeck(Decks.Second));
		FPlayerSetting PartialDrawPile;
		PartialDrawPile.deck = Decks.First;
		PartialDrawPile.deck.Pop();
		A.State->ReloadFromSave(First, &PartialDrawPile);
		bOK &= ProgressionCheck(TEXT("A cached dungeon draw pile leaves the full ordered hub preset equipped"), A.HasDeck(Decks.First));
		FPlayerSave LegacyPreset = First;
		LegacyPreset.characterSet.FindChecked(EPlayerClass::Default).bHasDeckPreset = false;
		A.State->ReloadFromSave(LegacyPreset, &PartialDrawPile);
		bOK &= ProgressionCheck(TEXT("An unmarked legacy hub preset also wins over a partial draw pile"), A.HasDeck(Decks.First));
		bOK &= ProgressionCheck(TEXT("The authored Strength chest receives the player's interaction"), UseClassChest(*A.Pawn, EPlayerClass::Scout));
		bOK &= ProgressionCheck(TEXT("The chest equips the saved empty class and keeps the balance"),
			A.Pawn->characterClass == EPlayerClass::Scout && A.HasDeck({}) && A.Pawn->GetCoinCount() == 137);
		A.Pawn->RequestSwitchCharacter(EPlayerClass::Default);
		bOK &= ProgressionCheck(TEXT("Returning from the empty class restores the first deck"), A.HasDeck(Decks.First));
		A.State->PlayerSave.characterSet.FindChecked(EPlayerClass::Scout).deckPreset = Decks.Second;
		A.Pawn->RequestSwitchCharacter(EPlayerClass::Scout);
		bOK &= ProgressionCheck(TEXT("The second full preset replaces the first in authored order"), A.HasDeck(Decks.Second));
		A.Pawn->RequestSwitchCharacter(EPlayerClass::Default);
		bOK &= ProgressionCheck(TEXT("Switching back restores the first full preset exactly"), A.HasDeck(Decks.First));

		A.State->SavePlayerData(0);
		B.State->SavePlayerData(0); // Existing Blueprints can pass the same index for each seat.
		bOK &= ProgressionCheck(TEXT("Both balances persist in first-to-second save order"),
			HasSavedBalance(TEXT("save00"), 137) && HasSavedBalance(TEXT("local_player_2_profile_1"), 864));
		A.Pawn->SetCoinCount(138);
		B.Pawn->SetCoinCount(865);
		B.State->SavePlayerData(0);
		A.State->SavePlayerData(0);
		bOK &= ProgressionCheck(TEXT("Both balances persist in reverse save order"),
			HasSavedBalance(TEXT("save00"), 138) && HasSavedBalance(TEXT("local_player_2_profile_1"), 865));

		B.Pawn->SetCoinCount(866);
		if (!ProgressionCheck(TEXT("Seat two can create its second profile from the hub"), B.State->SwitchLocalProfile(1)))
		{
			return false;
		}
		bOK &= ProgressionCheck(TEXT("Changing profiles writes the latest outgoing balance and equips a starter"),
			HasSavedBalance(TEXT("local_player_2_profile_1"), 866) && B.Pawn->GetCoinCount() != 866 && !B.Holder->deckCards.IsEmpty());
		B.Pawn->SetCoinCount(412);
		B.State->SavePlayerData(0);
		return bOK;
	}

	bool VerifyProgression(const FHubSeat& A, const FHubSeat& B, const FProgressionDecks& Decks)
	{
		bool bOK = ProgressionCheck(TEXT("Restart restores both seats' active profiles and balances"),
			A.State->GetActiveLocalProfile() == 0 && B.State->GetActiveLocalProfile() == 1
			&& A.Pawn->GetCoinCount() == 138 && B.Pawn->GetCoinCount() == 412);
		ReportDeckMismatch(A, Decks.First);
		bOK &= ProgressionCheck(TEXT("Seat one's live deck matches its committed profile"), A.HasDeck(Decks.First));
		A.Pawn->RequestSwitchCharacter(EPlayerClass::Scout);
		bOK &= ProgressionCheck(TEXT("The other full class preset survives restart"), A.HasDeck(Decks.Second));
		A.Pawn->RequestSwitchCharacter(EPlayerClass::Default);
		ReportDeckMismatch(A, Decks.First);
		bOK &= ProgressionCheck(TEXT("The original full class preset survives the round trip"), A.HasDeck(Decks.First));
		bOK &= ProgressionCheck(TEXT("Seat two can return to its first profile"), B.State->SwitchLocalProfile(0));
		bOK &= ProgressionCheck(TEXT("Returning restores seat two's balance, gems and exact deck"),
			B.Pawn->GetCoinCount() == 866 && B.Pawn->GetGemCount() == 86 && B.HasDeck(Decks.Second));
		const FPlayerSave Second = Decks.MakePlayer(864, Decks.Second);
		bool bInventoryMatches = true;
		for (const TPair<FGuid, int32>& Pair : Decks.Inventory)
		{
			bInventoryMatches &= A.Holder->GetInventoryAmount(Pair.Key) == Pair.Value
				&& B.Holder->GetInventoryAmount(Pair.Key) == Second.cardInventory.FindRef(Pair.Key);
		}
		bOK &= ProgressionCheck(TEXT("Each seat restores its own card inventory"), bInventoryMatches);
		return bOK;
	}

	void WaitForHubSeats(UWorld* World, bool bSeed, int32 AttemptsLeft)
	{
		FHubSeat First(World, 0);
		FHubSeat Second(World, 1);
		UCardSystem* System = World->GetGameInstance()->GetSubsystem<UCardSystem>();
		UUserWidget* FirstCrosshair = First.GetCrosshair();
		UUserWidget* SecondCrosshair = Second.GetCrosshair();
		if (System && System->IsReady() && First.IsReady() && Second.IsReady()
			&& ((FirstCrosshair && SecondCrosshair) || AttemptsLeft == 0))
		{
			FProgressionDecks Decks;
			bool bOK = ProgressionCheck(TEXT("Both local controllers own a profile picker on their viewport"),
				First.FindPicker() && Second.FindPicker())
				&& ProgressionCheck(TEXT("The card database supplies two different full neutral decks"), Decks.Initialize(*System))
				&& (bSeed ? SeedProgression(First, Second, Decks) : VerifyProgression(First, Second, Decks));
			TArray<UUserWidget*> Crosshairs;
			if (FirstCrosshair)
			{
				UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Crosshairs, FirstCrosshair->GetClass(), true);
			}
			bOK &= ProgressionCheck(TEXT("Each couch pawn keeps exactly one mounted crosshair owned by its local controller"),
				FirstCrosshair && SecondCrosshair && FirstCrosshair != SecondCrosshair
				&& First.GetCrosshair() == FirstCrosshair && Second.GetCrosshair() == SecondCrosshair
				&& FirstCrosshair->GetOwningPlayer() == First.Pawn->GetController()
				&& SecondCrosshair->GetOwningPlayer() == Second.Pawn->GetController()
				&& Crosshairs.Num() == 2 && Crosshairs.Contains(FirstCrosshair) && Crosshairs.Contains(SecondCrosshair));
			ProgressionCheck(bSeed ? TEXT("seed complete") : TEXT("verify complete"), bOK);
			FPlatformMisc::RequestExitWithStatus(false, bOK ? 0 : 1);
			return;
		}
		if (AttemptsLeft <= 0)
		{
			UE_LOG(LogTemp, Error, TEXT("[LocalProgressionQA] FAIL: timed out waiting for restored BP_Player seats (first=%s, second=%s)"),
				*GetNameSafe(First.Pawn), *GetNameSafe(Second.Pawn));
			FPlatformMisc::RequestExitWithStatus(false, 1);
			return;
		}
		FTimerHandle Timer;
		World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(World, [World, bSeed, AttemptsLeft]()
		{
			WaitForHubSeats(World, bSeed, AttemptsLeft - 1);
		}), 0.5f, false);
	}

	void CheckTitleJoin(UWorld* World, int32 Attempts, bool bClicked)
	{
		FHubSeat First(World, 0);
		FHubSeat Second(World, 1);
		if (!bClicked && First.IsReady())
		{
			if (ULocalProfileWidget* Picker = First.FindPicker())
			{
				Picker->Toggle();
				const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(Picker->GetClass(), TEXT("JoinButton"));
				UButton* Button = Property ? Cast<UButton>(Property->GetObjectPropertyValue_InContainer(Picker)) : nullptr;
				if (!ProgressionCheck(TEXT("Opening the host picker shows the bound Add local player button"),
					Picker->IsPickerOpen() && Button && Button->IsVisible() && Button->OnClicked.IsBound()))
				{
					FPlatformMisc::RequestExitWithStatus(false, 1);
					return;
				}
				Button->OnClicked.Broadcast();
				bClicked = true;
			}
		}
		if (bClicked && First.IsReady() && Second.IsReady() && First.FindPicker() && Second.FindPicker())
		{
			ProgressionCheck(TEXT("title complete"), true);
			FPlatformMisc::RequestExitWithStatus(false, 0);
			return;
		}
		if (!Attempts)
		{
			ProgressionCheck(TEXT("Add local player creates and equips a second seat with its own picker"), false);
			FPlatformMisc::RequestExitWithStatus(false, 1);
			return;
		}
		FTimerHandle Timer;
		World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(World, [World, Attempts, bClicked]()
		{
			CheckTitleJoin(World, Attempts - 1, bClicked);
		}), 0.5f, false);
	}

	void CheckTitleTravel(UWorld* World)
	{
		TArray<UUserWidget*> Menus;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Menus, ULocalPlayMenuWidget::StaticClass());
		if (!ProgressionCheck(TEXT("Title displays one local-play menu owned by the first controller"),
			Menus.Num() == 1 && Menus[0]->GetOwningPlayer() == World->GetFirstPlayerController()))
		{
			FPlatformMisc::RequestExitWithStatus(false, 1);
			return;
		}
		TArray<UWidget*> Widgets;
		Menus[0]->WidgetTree->GetAllWidgets(Widgets);
		for (UWidget* Widget : Widgets)
		{
			if (UButton* Button = Cast<UButton>(Widget); Button && Button->OnClicked.IsBound())
			{
				FCoreUObjectDelegates::PostLoadMapWithWorld.AddWeakLambda(World->GetGameInstance(), [](UWorld* Loaded)
				{
					const bool bOK = ProgressionCheck(TEXT("Title button opens the standalone tutorial hub"), Loaded && Loaded->GetNetMode() == NM_Standalone
						&& UGameplayStatics::GetCurrentLevelName(Loaded) == TEXT("Lvl_TutoHub"));
					if (bOK)
					{
						CheckTitleJoin(Loaded, 180, false);
					}
					else
					{
						FPlatformMisc::RequestExitWithStatus(false, 1);
					}
				});
				Button->OnClicked.Broadcast();
				return;
			}
		}
		ProgressionCheck(TEXT("Title local-play button has a bound click action"), false);
		FPlatformMisc::RequestExitWithStatus(false, 1);
	}

	void RunProgressionProbe(const TArray<FString>& Args, UWorld* World)
	{
		FString UserDir;
		FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
		FPaths::NormalizeDirectoryName(SavedDir);
		const bool bTitle = Args.Num() == 1 && Args[0] == TEXT("title");
		if (!World || World->GetNetMode() != NM_Standalone
			|| UGameplayStatics::GetCurrentLevelName(World) != (bTitle ? TEXT("Lvl_StartUpMenu") : TEXT("Lvl_TutoHub"))
			|| !FParse::Param(FCommandLine::Get(), TEXT("LocalProgressionQA"))
			|| !FParse::Value(FCommandLine::Get(), TEXT("UserDir="), UserDir)
			|| !FPaths::IsUnderDirectory(UserDir, FPaths::ProjectDir() / TEXT("Saved/LocalProgressionQA"))
			|| !FPaths::IsSamePath(SavedDir, UserDir / TEXT("Saved"))
			|| Args.Num() != 1 || (!bTitle && Args[0] != TEXT("seed") && Args[0] != TEXT("verify")))
		{
			UE_LOG(LogTemp, Error, TEXT("[LocalProgressionQA] Use title at startup, or seed/verify in the hub, with -LocalProgressionQA and a disposable -UserDir under Saved/LocalProgressionQA."));
			return;
		}
		if (bTitle)
		{
			CheckTitleTravel(World);
			return;
		}
		if (UGameplayStatics::GetNumLocalPlayerControllers(World) == 1 && !UGameplayStatics::CreatePlayer(World))
		{
			UE_LOG(LogTemp, Error, TEXT("[LocalProgressionQA] FAIL: could not create a second couch player"));
			FPlatformMisc::RequestExitWithStatus(false, 1);
			return;
		}
		WaitForHubSeats(World, Args[0] == TEXT("seed"), 180);
	}

	FAutoConsoleCommandWithWorldAndArgs LocalProgressionCommand(TEXT("MulliganKeep.LocalProgression.Check"),
		TEXT("Check title travel, seed a progression scenario, or verify it after restart in a disposable profile."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(RunProgressionProbe));
}

#endif
