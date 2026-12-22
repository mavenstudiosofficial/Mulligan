#if WITH_DEV_AUTOMATION_TESTS

#include "Card/CardHolder.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "ProjectSneakCharacter.h"
#include "PSPlayerState/PSPlayerState.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCardHolderBeforeInitializationTest,
	"MulliganKeep.Multiplayer.CardHolder.BeforeInitialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCardHolderBeforeInitializationTest::RunTest(const FString& Parameters)
{
	UCardHolder* CardHolder = NewObject<UCardHolder>();
	const FGuid CardId = FGuid::NewGuid();
	CardHolder->cardInventory.Add(CardId, 1);
	int32 DeckIndex = 0;

	TestFalse(TEXT("Deck restoration declines while the card system is unavailable"), CardHolder->AddCardToDeck(CardId, DeckIndex));
	TestEqual(TEXT("Failed restoration returns no deck index"), DeckIndex, INDEX_NONE);
	TestEqual(TEXT("Failed restoration leaves the deck empty"), CardHolder->deckCards.Num(), 0);
	TestEqual(TEXT("Inventory changes wait for the card system"), CardHolder->AddCardToInventory(CardId, 1), 0);
	TestEqual(TEXT("The saved inventory remains intact"), CardHolder->GetInventoryAmount(CardId), 1);
	TestEqual(TEXT("Cards are unavailable before initialization"), CardHolder->GetAvailableAmount(CardId), 0);
	TestEqual(TEXT("Discarding before initialization is harmless"), CardHolder->DiscardOverflow().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCardHolderRemoveCardTest,
	"MulliganKeep.Multiplayer.CardHolder.RemoveCard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCardHolderRemoveCardTest::RunTest(const FString& Parameters)
{
	UCardHolder* Holder = NewObject<UCardHolder>();
	UCard* DeckCard = NewObject<UCard>(Holder);
	UCard* HandCard = NewObject<UCard>(Holder);
	Holder->deckCards.Add(DeckCard);
	Holder->handCards.Add(HandCard);

	TestFalse(TEXT("Hand-only removal rejects a deck card"), Holder->RemoveCard(DeckCard, ERemoveType::FromHand));
	TestFalse(TEXT("Deck-only removal rejects a hand card"), Holder->RemoveCard(HandCard, ERemoveType::FromDeck));
	TestTrue(TEXT("The rejected removals preserve both cards"), Holder->deckCards.Contains(DeckCard) && Holder->handCards.Contains(HandCard));

	TestTrue(TEXT("Deck-only removal succeeds on a deck card"), Holder->RemoveCard(DeckCard, ERemoveType::FromDeck));
	TestTrue(TEXT("Deck-only removal leaves the hand alone"), Holder->deckCards.IsEmpty() && Holder->handCards.Contains(HandCard));
	TestTrue(TEXT("Hand-only removal succeeds on a hand card"), Holder->RemoveCard(HandCard, ERemoveType::FromHand));
	TestTrue(TEXT("Hand-only removal empties the hand"), Holder->handCards.IsEmpty());

	Holder->deckCards.Add(DeckCard);
	Holder->handCards.Add(HandCard);
	TestTrue(TEXT("Both can remove a hand card"), Holder->RemoveCard(HandCard, ERemoveType::Both));
	TestTrue(TEXT("The other deck card remains"), Holder->handCards.IsEmpty() && Holder->deckCards.Contains(DeckCard));
	TestTrue(TEXT("Both can remove a deck card"), Holder->RemoveCard(DeckCard, ERemoveType::Both));
	TestTrue(TEXT("The deck is empty after removal"), Holder->deckCards.IsEmpty());
	TestFalse(TEXT("A second removal of the same card fails"), Holder->RemoveCard(DeckCard));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPlayerSaveWithoutCardHolderTest,
	"MulliganKeep.Multiplayer.PlayerSave.WithoutCardHolder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FPlayerSaveWithoutCardHolderTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	APSPlayerState* PlayerState = World->SpawnActor<APSPlayerState>();
	AProjectSneakCharacter* Pawn = World->SpawnActor<AProjectSneakCharacter>();
	if (!TestNotNull(TEXT("Player state spawned"), PlayerState) || !TestNotNull(TEXT("Pawn spawned"), Pawn))
	{
		World->DestroyWorld(false);
		return false;
	}

	Pawn->SetPlayerState(PlayerState);
	FPlayerSave SavedPlayer;
	SavedPlayer.coins = 15;
	SavedPlayer.gems = 3;
	PlayerState->ReloadFromSave(SavedPlayer);
	PlayerState->ReloadFromSave(SavedPlayer);
	PlayerState->RefreshPlayerSave();

	TestEqual(TEXT("Restoring the same snapshot keeps its coin balance"), PlayerState->PlayerSave.coins, SavedPlayer.coins);
	TestEqual(TEXT("Restoring the same snapshot keeps its gem balance"), PlayerState->PlayerSave.gems, SavedPlayer.gems);
	World->DestroyWorld(false);
	return true;
}

#endif
