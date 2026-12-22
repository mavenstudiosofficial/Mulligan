#include "PSPlayerState/PSPlayerState.h"
#include "ProjectSneakCharacter.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "Data/LocalProfileSubsystem.h"
#include "Data/ProfileFile.h"
#include "Card/CardHolder.h"
#include "Card/Card.h"
#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/GameUserSettings.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "SubSystems/GameManager.h"
#include "TimerManager.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "OnlineSubsystemTypes.h"
#endif

namespace
{
	static_assert(APSPlayerState::LocalProfileCount == ULocalProfileSubsystem::ProfileCount);

	bool IsDeckEditingHub(const UObject* WorldContext)
	{
		return UGameplayStatics::GetCurrentLevelName(WorldContext) == TEXT("Lvl_TutoHub");
	}

	bool IsDeckGameplayMap(const UObject* WorldContext)
	{
		const FString Level = UGameplayStatics::GetCurrentLevelName(WorldContext);
		return Level == TEXT("Lvl_TutoHub") || Level.StartsWith(TEXT("Lvl_Dungeon"));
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

	/** Reads a profile and tells the player when it was damaged. */
	ProfileFile::EReadResult ReadProfile(const APSPlayerState& State, const FString& Slot, FPlayerSave& OutSave)
	{
		const ProfileFile::EReadResult Result = ProfileFile::Read(Slot, OutSave);
		if (Result != ProfileFile::EReadResult::Recovered && Result != ProfileFile::EReadResult::Damaged)
		{
			return Result;
		}
		if (Result == ProfileFile::EReadResult::Damaged)
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot load existing profile %s. Progression writes blocked."), *Slot);
		}
		if (UPSGameInstance_AdvSessions* Sessions = Cast<UPSGameInstance_AdvSessions>(State.GetGameInstance()))
		{
			const FText Message = Result == ProfileFile::EReadResult::Recovered
				? NSLOCTEXT("Profile", "Recovered", "Your save file was damaged, so your last backup was loaded.\nYour newest progress may be missing. The damaged file was kept.")
				: NSLOCTEXT("Profile", "Damaged", "Your save file is damaged and there is no backup.\nIt has not been changed, and new progress will not be saved to this profile.");
			Sessions->ShowSessionNotice(Message.ToString());
		}
		return Result;
	}

	bool MakeNewProfile(APSPlayerState& State, FPlayerSave& Save)
	{
		UClass* SaveLibrary = LoadClass<UBlueprintFunctionLibrary>(nullptr,
			TEXT("/Game/ProjectSneak/Blueprints/Player/BP_SaveLibrary.BP_SaveLibrary_C"));
		UObject* Library = SaveLibrary ? SaveLibrary->GetDefaultObject() : nullptr;
		UFunction* Function = Library ? Library->FindFunction(TEXT("GetDefaultSaveAndSetting")) : nullptr;
		if (!Function)
		{
			return false;
		}

		const FEnumProperty* ClassParameter = FindFProperty<FEnumProperty>(Function, TEXT("CharacterClassEnum"));
		const FNameProperty* DeckParameter = FindFProperty<FNameProperty>(Function, TEXT("CharacterDeckName"));
		const FObjectProperty* WorldParameter = FindFProperty<FObjectProperty>(Function, TEXT("__WorldContext"));
		const FStructProperty* SaveParameter = FindFProperty<FStructProperty>(Function, TEXT("Save"));
		const FStructProperty* SettingsParameter = FindFProperty<FStructProperty>(Function, TEXT("Setting"));
		if (!ClassParameter || ClassParameter->GetEnum() != StaticEnum<EPlayerClass>() || !DeckParameter || !WorldParameter
			|| !SaveParameter || SaveParameter->Struct != FPlayerSave::StaticStruct()
			|| !SettingsParameter || SettingsParameter->Struct != FPlayerSetting::StaticStruct())
		{
			return false;
		}

		FStructOnScope Parameters(Function);
		uint8* Values = Parameters.GetStructMemory();
		ClassParameter->GetUnderlyingProperty()->SetIntPropertyValue(
			ClassParameter->ContainerPtrToValuePtr<void>(Values), static_cast<uint64>(EPlayerClass::Default));
		DeckParameter->SetPropertyValue_InContainer(Values, FName(TEXT("Strange")));
		WorldParameter->SetObjectPropertyValue_InContainer(Values, &State);
		Library->ProcessEvent(Function, Values);

		Save = *SaveParameter->ContainerPtrToValuePtr<FPlayerSave>(Values);
		const FPlayerSetting& Setting = *SettingsParameter->ContainerPtrToValuePtr<FPlayerSetting>(Values);
		if (Save.cardInventory.IsEmpty())
		{
			return false;
		}
		if (!Setting.deck.IsEmpty())
		{
			FCharacterSave& CharacterSave = Save.characterSet.FindOrAdd(Save.selectedCharacter);
			CharacterSave.deckPreset = Setting.deck;
			CharacterSave.bHasDeckPreset = true;
		}
		return true;
	}

	void RestorePreset(UCardHolder& CardHolder, FCharacterSave& CharacterSave, EPlayerClass PlayerClass, bool bInHub,
		const TArray<FGuid>* PreferredDeck = nullptr, bool bContinueRun = false)
	{
		// Equipping a hub preset must never trigger live card effects or auto-draws.
		TGuardValue<bool> DeckLock(CardHolder.isLocked, CardHolder.isLocked || bInHub);
		const bool bExplicitlyEmpty = CharacterSave.bHasDeckPreset && CharacterSave.deckPreset.IsEmpty();
		CardHolder.RestoreDeck(PreferredDeck && (bContinueRun || !bExplicitlyEmpty) ? *PreferredDeck : CharacterSave.deckPreset);
		if (bContinueRun || !CardHolder.deckCards.IsEmpty() || bExplicitlyEmpty)
		{
			return;
		}
		if (PreferredDeck && !CharacterSave.deckPreset.IsEmpty())
		{
			CardHolder.RestoreDeck(CharacterSave.deckPreset);
		}
		if (CardHolder.deckCards.IsEmpty())
		{
			CardHolder.RestoreDeck(GetStarterDeck(PlayerClass));
		}
		if (CardHolder.deckCards.IsEmpty())
		{
			CardHolder.RestoreOwnedPermanentDeck();
		}
		if (!CardHolder.deckCards.IsEmpty())
		{
			CharacterSave.deckPreset = GetDeckCardIds(CardHolder);
			CharacterSave.bHasDeckPreset = true;
		}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerTravelCacheIdentityTest,
	"MulliganKeep.Multiplayer.PlayerSave.TravelCacheIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FPlayerTravelCacheIdentityTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	APSPlayerState* State = World->SpawnActor<APSPlayerState>();
	if (TestNotNull(TEXT("Player state spawned"), State))
	{
		TestTrue(TEXT("An unassigned player has no cache key"), State->GetTravelCacheKey().IsEmpty());
		State->SetPlayerId(257);
		TestEqual(TEXT("An unauthenticated network player uses the assigned session ID"),
			State->GetTravelCacheKey(), FString(TEXT("session:257")));
		const FString AccountString(TEXT("TestAccount-42"));
		const FUniqueNetIdRef Account = FUniqueNetIdString::Create(AccountString, TEXT("TestProvider"));
		State->SetUniqueId(FUniqueNetIdRepl(Account));
		TestEqual(TEXT("Authenticated accounts retain the exact existing cache key"),
			State->GetTravelCacheKey(), AccountString);
	}
	World->DestroyWorld(false);
	return true;
}
#endif

void APSPlayerState::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearDamageFeedback();
	PendingPlayerRestore.Reset();
	if (GetWorld())
	{
		GetWorldTimerManager().ClearTimer(RestoreTimerHandle);
		GetWorldTimerManager().ClearTimer(CardSnapshotTimer);
	}
	OnPawnSet.RemoveDynamic(this, &APSPlayerState::HandleRestorePawnSet);

	const UGameInstance* GameInstance = GetGameInstance();
	if (UGameManager* GameManager = GameInstance ? GameInstance->GetSubsystem<UGameManager>() : nullptr)
	{
		GameManager->onGameReady.RemoveDynamic(this, &APSPlayerState::SchedulePendingRestore);
	}

	Super::EndPlay(EndPlayReason);
}

void APSPlayerState::ClientInitialize(AController* Controller)
{
	Super::ClientInitialize(Controller);
	RestoreOwningClientDeck();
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
	PlayerSetting.bIsRunDeck = !IsDeckEditingHub(this);
	CacheLocalProgress();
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
	// The guest's replicated pawn can still have the host's zero/default wallet.
	// Dungeon gems and pending coins belong to the run until its receipt arrives.
	if (!GetLocalProfiles() || (HasAuthority() && IsDeckEditingHub(this)))
	{
		PlayerSave.coins = player->GetBankedCoinCount();
		PlayerSave.gems = player->GetGemCount();
	}
	if (!IsValid(cardHolder))
	{
		return;
	}
	PlayerSave.cardInventory = cardHolder->cardInventory;

	// Only the hub edits presets. Locking a run's draw pile at extraction does not make it a preset.
	if (!IsDeckEditingHub(this))
	{
		CacheLocalProgress();
		return;
	}

	RefreshHubDeckPreset(*player, *cardHolder);
	// Direct joins restore the travel deck before consulting the saved preset.
	RefreshPlayerSetting(player);
}

void APSPlayerState::RefreshHubDeckPreset(const AProjectSneakCharacter& Player, const UCardHolder& CardHolder)
{
	TArray<FGuid> Deck = GetDeckCardIds(CardHolder);
	if (Deck.IsEmpty() && !bCanSaveEmptyPreset)
	{
		return;
	}
	PlayerSave.selectedCharacter = Player.characterClass;
	FCharacterSave& CharacterSave = PlayerSave.characterSet.FindOrAdd(Player.characterClass);
	CharacterSave.deckPreset = MoveTemp(Deck);
	CharacterSave.bHasDeckPreset = true;
	bCanSaveEmptyPreset = true;
}

void APSPlayerState::CacheLocalProgress() const
{
	if (GetNetMode() == NM_Standalone)
	{
		if (ULocalProfileSubsystem* Profiles = GetLocalProfiles())
		{
			Profiles->CacheTravelProgress(PlayerSave, PlayerSetting);
		}
	}
}

void APSPlayerState::RestoreOwningClientDeck()
{
	const ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	if (GetNetMode() != NM_Client || !GetWorld() || !Profiles || Profiles->HasRestoredClientDeck(GetWorld())
		|| PendingPlayerRestore.IsSet() || !IsDeckGameplayMap(this))
	{
		return;
	}

	// The Blueprint startup cache runs on authority. The owning client's card holder needs its
	// own profile on the new map, including its permanent bank.
	PendingPlayerRestore.Emplace();
	PendingPlayerRestore->bDeckOnly = true;
	SchedulePendingRestore();
}

void APSPlayerState::CacheOwningClientDeckBeforeTravel()
{
	ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	if (GetNetMode() != NM_Client || !Profiles || !bLocalWalletResolved || !Profiles->HasRestoredClientDeck(GetWorld())
		|| bIsRestoringPlayer || PendingPlayerRestore.IsSet() || !IsDeckGameplayMap(this))
	{
		return;
	}

	const AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(GetPawn());
	const UCardHolder* CardHolder = Player ? Player->GetComponentByClass<UCardHolder>() : nullptr;
	const bool bInHub = IsDeckEditingHub(this);
	if (IsValid(CardHolder) && RestoredDeckHolder.Get() == CardHolder)
	{
		PlayerSave.cardInventory = CardHolder->cardInventory;
		if (bInHub)
		{
			RefreshHubDeckPreset(*Player, *CardHolder);
		}
		PlayerSetting.character = Player->characterClass;
		PlayerSetting.deck = GetDeckCardIds(*CardHolder);
	}
	PlayerSetting.bIsRunDeck = !bInHub;
	Profiles->CacheTravelProgress(PlayerSave, PlayerSetting);
}

ULocalProfileSubsystem* APSPlayerState::GetLocalProfiles() const
{
	const APlayerController* Controller = GetPlayerController();
	const ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
	return LocalPlayer ? LocalPlayer->GetSubsystem<ULocalProfileSubsystem>() : nullptr;
}

FString APSPlayerState::GetTravelCacheKey() const
{
	const FUniqueNetIdRepl& Account = GetUniqueId();
	const APlayerController* Controller = GetPlayerController();
	// NULL identities belong to the machine and may be shared by its split-screen guests.
	const bool bOfflineSeat = Account.IsV1() && Account.IsValid() && Account.GetType() == TEXT("NULL")
		&& (GetNetMode() == NM_Standalone || (Controller && !Controller->IsPrimaryPlayer()));
	if (Account.IsValid() && !bOfflineSeat)
	{
		return Account.ToString();
	}

	if (HasAuthority())
	{
		if (const ULocalProfileSubsystem* Profiles = GetLocalProfiles())
		{
			const FString Slot = Profiles->GetProfileSlot(Profiles->GetActiveProfile());
			if (!Slot.IsEmpty())
			{
				return TEXT("local:") + Slot;
			}
		}
	}

	const int32 AssignedId = GetPlayerId();
	return AssignedId > 0 ? FString::Printf(TEXT("session:%d"), AssignedId) : FString();
}

int32 APSPlayerState::GetActiveLocalProfile() const
{
	const ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	return Profiles ? Profiles->GetActiveProfile() : INDEX_NONE;
}

bool APSPlayerState::HasLocalProfile(int32 ProfileIndex) const
{
	const ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	const FString Slot = Profiles ? Profiles->GetProfileSlot(ProfileIndex) : FString();
	return !Slot.IsEmpty() && UGameplayStatics::DoesSaveGameExist(Slot, 0);
}

bool APSPlayerState::HasSaveData(int /*playerIndex*/)
{
	const ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	return (Profiles && GetNetMode() == NM_Standalone && Profiles->GetTravelProgress().IsSet())
		|| HasLocalProfile(GetActiveLocalProfile());
}

bool APSPlayerState::CanSavePlayerData() const
{
	if (!bLocalWalletResolved || bIsRestoringPlayer || PendingPlayerRestore.IsSet())
	{
		return false;
	}
	if (IsDeckEditingHub(this))
	{
		const APawn* Pawn = GetPawn();
		const UCardHolder* RestoredHolder = RestoredDeckHolder.Get();
		return Pawn && RestoredHolder && Pawn->GetComponentByClass<UCardHolder>() == RestoredHolder;
	}
	return true;
}

void APSPlayerState::SavePlayerData(int /*playerIndex*/)
{
	if (GetLocalProfiles() && CanSavePlayerData())
	{
		RefreshPlayerSave();
		WriteLocalProfile(PlayerSave);
	}
}

void APSPlayerState::WriteLocalProfile(const FPlayerSave& Save)
{
	if (ULocalProfileSubsystem* Profiles = GetLocalProfiles())
	{
		const int32 ProfileIndex = Profiles->GetActiveProfile();
		const bool bSaved = ProfileFile::Write(Profiles->GetProfileSlot(ProfileIndex), Save);
		Profiles->OnProfileSaveCompleted.Broadcast(ProfileIndex, bSaved);
	}
}

bool APSPlayerState::ReadLocalProfile(FPlayerSave& OutSave)
{
	const ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	const FString Slot = Profiles ? Profiles->GetProfileSlot(Profiles->GetActiveProfile()) : FString();
	if (Slot.IsEmpty())
	{
		return false;
	}
	const ProfileFile::EReadResult Result = ReadProfile(*this, Slot, OutSave);
	if (Result == ProfileFile::EReadResult::Missing)
	{
		return MakeNewProfile(*this, OutSave);
	}
	return Result != ProfileFile::EReadResult::Damaged;
}

void APSPlayerState::LoadPlayerData(int /*playerIndex*/)
{
	if (TryRestoreLocalProgress())
	{
		ApplyPendingRestore();
	}
}

bool APSPlayerState::TryRestoreLocalProgress()
{
	const ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	if (!Profiles)
	{
		return false;
	}
	if (GetNetMode() == NM_Standalone)
	{
		const TOptional<FLocalProfileProgress>& Progress = Profiles->GetTravelProgress();
		if (Progress.IsSet())
		{
			PendingPlayerRestore = FPendingPlayerRestore{Progress->Save, Progress->Setting};
			return true;
		}
	}

	const int32 Active = Profiles->GetActiveProfile();
	if (HasLocalProfile(Active))
	{
		const FString Slot = Profiles->GetProfileSlot(Active);
		FPlayerSave Save;
		if (ReadProfile(*this, Slot, Save) != ProfileFile::EReadResult::Damaged)
		{
			PendingPlayerRestore = FPendingPlayerRestore{MoveTemp(Save), {}};
			return true;
		}
	}
	return false;
}

bool APSPlayerState::CanSwitchLocalProfile() const
{
	return GetNetMode() == NM_Standalone && IsDeckEditingHub(this) && GetLocalProfiles() && CanSavePlayerData();
}

bool APSPlayerState::SwitchLocalProfile(int32 ProfileIndex)
{
	if (!CanSwitchLocalProfile())
	{
		return false;
	}

	ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	const FString DestinationSlot = Profiles->GetProfileSlot(ProfileIndex);
	if (DestinationSlot.IsEmpty())
	{
		return false;
	}
	if (ProfileIndex == Profiles->GetActiveProfile())
	{
		return true;
	}

	FPlayerSave TargetSave;
	const ProfileFile::EReadResult Destination = ReadProfile(*this, DestinationSlot, TargetSave);
	const bool bNewProfile = Destination == ProfileFile::EReadResult::Missing;
	if (Destination == ProfileFile::EReadResult::Damaged || (bNewProfile && !MakeNewProfile(*this, TargetSave)))
	{
		return false;
	}

	// Finish the outgoing write before persisting the selection.
	RefreshPlayerSave();
	if (!ProfileFile::Write(Profiles->GetProfileSlot(Profiles->GetActiveProfile()), PlayerSave)
		|| (bNewProfile && !ProfileFile::Write(DestinationSlot, TargetSave))
		|| !Profiles->SetActiveProfile(ProfileIndex))
	{
		return false;
	}

	ReloadFromSave(TargetSave);
	return true;
}

void APSPlayerState::ReloadFromCache(const FPlayerSave& saveData, const FPlayerSetting& settingData)
{
	AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(GetPawn());
	if (Player && RestoredDeckHolder.IsValid() && RestoredDeckHolder.Get() == Player->GetComponentByClass<UCardHolder>()
		&& IsDeckEditingHub(this))
	{
		// The hub class chest sends a starter snapshot after requesting a class.
		// Keep this profile's progress and equip its selected class preset.
		if (Player->characterClass != saveData.selectedCharacter)
		{
			Player->SwitchCharacter_Implementation(saveData.selectedCharacter);
		}
		return;
	}

	if (GetNetMode() == NM_Standalone && GetLocalProfiles())
	{
		// Startup templates and class resets also call this function. Restore the selected local profile.
		if (!TryRestoreLocalProgress())
		{
			FPlayerSave FreshSave;
			if (!ReadLocalProfile(FreshSave))
			{
				return;
			}
			PendingPlayerRestore = FPendingPlayerRestore{MoveTemp(FreshSave), {}};
		}
	}
	else
	{
		PendingPlayerRestore = FPendingPlayerRestore{saveData, settingData};
	}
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

	FPendingPlayerRestore Restore = MoveTemp(PendingPlayerRestore.GetValue());
	PendingPlayerRestore.Reset();
	bool bReadFromDisk = false;
	if (Restore.bDeckOnly)
	{
		ULocalProfileSubsystem* Profiles = GetLocalProfiles();
		if (!Profiles || Profiles->HasRestoredClientDeck(GetWorld()) || !IsValid(Player->GetComponentByClass<UCardHolder>()))
		{
			return;
		}
		if (const TOptional<FLocalProfileProgress>& Progress = Profiles->GetTravelProgress(); Progress.IsSet())
		{
			Restore.Save = Progress->Save;
			Restore.Settings = Progress->Setting;
		}
		else
		{
			if (!ReadLocalProfile(Restore.Save))
			{
				return;
			}
			bReadFromDisk = true;
		}
		Profiles->MarkClientDeckRestored(GetWorld());
	}
	// A promoted guest can inherit a remote pawn's empty wallet in the checkpoint.
	// An old travel cache may also predate the local settlement receipt.
	if (!bReadFromDisk && GetLocalProfiles() && GetNetMode() != NM_Standalone && HasLocalProfile(GetActiveLocalProfile()))
	{
		FPlayerSave Local;
		if (!ReadLocalProfile(Local))
		{
			bLocalWalletResolved = false;
			return;
		}
		Restore.Save.coins = Local.coins;
		Restore.Save.gems = Local.gems;
		Restore.Save.SettledRunIds = MoveTemp(Local.SettledRunIds);
	}
	// A guest's opening lobby balance must never count as collected run gems on authority.
	const AProjectSneakGameStateBase* Run = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	const bool bClearLobbyGems = Run && Run->IsDungeonRun()
		&& Restore.Save.gems != 0 && !bWalletSettled;
	if (bClearLobbyGems)
	{
		Restore.Save.gems = 0;
	}
	ReloadFromSave(Restore.Save, Restore.Settings.IsSet() ? &Restore.Settings.GetValue() : nullptr, Restore.bDeckOnly);
	if (bClearLobbyGems && CanSavePlayerData())
	{
		WriteLocalProfile(PlayerSave);
	}
}

void APSPlayerState::ReloadFromSave(const FPlayerSave& saveData, const FPlayerSetting* cachedSetting, bool bDeckOnly)
{
	AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(GetPawn());
	if (!IsValid(Player))
	{
		return;
	}

	TGuardValue<bool> RestoreGuard(bIsRestoringPlayer, true);
	const bool bKeepOpeningWallet = bLobbyWalletOpened && IsDeckEditingHub(this);
	const int32 OpeningCoins = PlayerSave.coins;
	const int32 OpeningGems = PlayerSave.gems;
	PlayerSave = saveData;
	if (bKeepOpeningWallet)
	{
		PlayerSave.coins = OpeningCoins;
		PlayerSave.gems = OpeningGems;
	}
	if (PlayerSave.selectedCharacter > EPlayerClass::Enforcer)
	{
		PlayerSave.selectedCharacter = EPlayerClass::Default;
	}
	if (!bDeckOnly)
	{
		Player->SetCoinCount(PlayerSave.coins);
		Player->SetGemCount(PlayerSave.gems);
	}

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
	// A dungeon draw pile can be smaller than the class preset the player edits in the hub.
	const bool bHasHubPreset = bInHub && (CharacterSave.bHasDeckPreset || !CharacterSave.deckPreset.IsEmpty());
	const bool bUseCachedDeck = cachedSetting && !bHasHubPreset
		&& (bContinueRun || (!cachedSetting->bIsRunDeck && !cachedSetting->deck.IsEmpty()));
	const bool bSavedEmptyPreset = CharacterSave.bHasDeckPreset && CharacterSave.deckPreset.IsEmpty();
	RestorePreset(*CardHolder, CharacterSave, PlayerClass, bInHub, bUseCachedDeck ? &cachedSetting->deck : nullptr, bContinueRun);

	PlayerSetting.character = PlayerClass;
	PlayerSetting.deck = GetDeckCardIds(*CardHolder);
	PlayerSetting.bIsRunDeck = bContinueRun;
	if (!bContinueRun && !PlayerSetting.deck.IsEmpty() && CharacterSave.deckPreset.IsEmpty())
	{
		CharacterSave.deckPreset = PlayerSetting.deck;
	}
	CharacterSave.bHasDeckPreset |= !CharacterSave.deckPreset.IsEmpty();
	RestoredDeckHolder = CardHolder;
	bLocalWalletResolved = GetLocalProfiles() != nullptr;
	bLocalDungeonWallet = !bInHub && IsDeckGameplayMap(this);
	if (GetNetMode() == NM_Client && bLocalWalletResolved && bInHub)
	{
		ServerOpenLobbyWallet(PlayerSave.coins, PlayerSave.gems);
	}
	bCanSaveEmptyPreset = !PlayerSetting.deck.IsEmpty() || bSavedEmptyPreset;
	CacheLocalProgress();
}

void APSPlayerState::OnSwitchCharacter(AProjectSneakCharacter& Player, EPlayerClass PlayerClass)
{
	UCardHolder* CardHolder = Player.GetComponentByClass<UCardHolder>();
	const bool bApplyHubPreset = Player.characterClass != PlayerClass && IsValid(CardHolder)
		&& RestoredDeckHolder.Get() == CardHolder && !bIsRestoringPlayer
		&& !PendingPlayerRestore.IsSet() && IsDeckEditingHub(this);
	if (bApplyHubPreset)
	{
		RefreshPlayerSave(&Player);
	}

	Player.characterClass = PlayerClass;
	if (!IsValid(CardHolder))
	{
		return;
	}

	CardHolder->OnSwitchCharacter(PlayerClass);
	if (bIsRestoringPlayer || PendingPlayerRestore.IsSet())
	{
		return;
	}

	PlayerSave.selectedCharacter = PlayerClass;
	if (bApplyHubPreset)
	{
		FCharacterSave& Save = PlayerSave.characterSet.FindOrAdd(PlayerClass);
		RestorePreset(*CardHolder, Save, PlayerClass, true);
		bCanSaveEmptyPreset = Save.bHasDeckPreset || !CardHolder->deckCards.IsEmpty();
		RefreshPlayerSetting(&Player);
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
	if (APlayerController* PlayerController = GetPlayerController(); PlayerController && PlayerController->GetLocalPlayer())
	{
		if (AProjectSneakCharacter* Character = PlayerController->GetPawn<AProjectSneakCharacter>())
		{
			Character->SetMouseSensitivity(PlayerOptionSettings.GetMouseSensitivitySliderValue());
		}
	}
	ApplyLocalDisplaySettings(newOptions.WindowMode, newOptions.ScreenResolution);
	UPSOptionsSave::SaveOptions(playerIndex, PlayerOptionSettings);
}

void APSPlayerState::ApplyLocalDisplaySettings(EWindowMode::Type WindowMode, FIntPoint ScreenResolution)
{
	const APlayerController* PlayerController = GetPlayerController();
	if (!PlayerController || !PlayerController->GetLocalPlayer())
	{
		return;
	}

	UGameUserSettings* DisplaySettings = UGameUserSettings::GetGameUserSettings();
	if (!DisplaySettings)
	{
		return;
	}

	if (ScreenResolution.X > 0 && ScreenResolution.Y > 0)
	{
		DisplaySettings->SetScreenResolution(ScreenResolution);
	}
	DisplaySettings->SetFullscreenMode(WindowMode);
	if (DisplaySettings->GetScreenResolution() != DisplaySettings->GetLastConfirmedScreenResolution()
		|| DisplaySettings->GetFullscreenMode() != DisplaySettings->GetLastConfirmedFullscreenMode()
		|| DisplaySettings->IsScreenResolutionDirty() || DisplaySettings->IsFullscreenModeDirty())
	{
		DisplaySettings->ApplyResolutionSettings(false);
		DisplaySettings->ConfirmVideoMode();
		DisplaySettings->SaveSettings();
	}
	PlayerOptionSettings.ScreenResolution = DisplaySettings->GetScreenResolution();
	PlayerOptionSettings.WindowMode = DisplaySettings->GetFullscreenMode();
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
