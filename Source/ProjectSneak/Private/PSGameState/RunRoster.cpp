#include "RunRoster.h"

#include "Card/Card.h"
#include "Card/CardHolder.h"
#include "Card/CardSystem.h"
#include "Data/LocalProfileSubsystem.h"
#include "DungeonCheckpoint.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GAS/SharedAttributeSet.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "PSPlayerState/PSPlayerState.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "ProjectSneakCharacter.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

bool FRunRosterCheckpoint::IsGhost(const AProjectSneakCharacter& Pawn)
{
	static const TSoftClassPtr<AProjectSneakCharacter> Ghost(
		FSoftObjectPath(TEXT("/Game/ProjectSneak/Blueprints/Player/BP_PlayerGhost.BP_PlayerGhost_C")));
	return Ghost.Get() && Pawn.IsA(Ghost.Get());
}

void FRunRosterCheckpoint::Capture(AProjectSneakCharacter& Pawn)
{
	Bank = Pawn.GetBankedCoinCount();
	Gems = Pawn.GetGemCount();
	Keys = Pawn.GetKeyCount();
	bDead = IsGhost(Pawn);
	Dampening.Reset();
	const double Now = Pawn.GetWorld()->GetTimeSeconds();
	for (const auto& Effect : Pawn.NoiseDampeningEffects)
	{
		if (!bDead && Effect.ExpiresAtSeconds > Now)
		{
			Dampening.Add({Effect.ReductionFraction, Effect.ExpiresAtSeconds});
		}
	}
	if (!bDead)
	{
		Character = Pawn.characterClass;
		if (const UAbilitySystemComponent* ASC = Pawn.GetAbilitySystemComponent())
		{
			if (const USharedAttributeSet* Attributes = ASC->GetSet<USharedAttributeSet>())
			{
				Health = Attributes->GetHealth();
				Shield = Attributes->GetShield();
				bHasVitals = Health > 0.f;
			}
		}
	}
}

namespace
{
	void RefreshRosterFlags(AController* Controller)
	{
		AProjectSneakCharacter* Pawn = Controller ? Controller->GetPawn<AProjectSneakCharacter>() : nullptr;
		if (!IsValid(Pawn))
		{
			return;
		}
		// The controller's authored Player Data property can contain spaces.
		for (TFieldIterator<FStructProperty> Data(Controller->GetClass()); Data; ++Data)
		{
			if (!Data->GetName().Replace(TEXT(" "), TEXT("")).Equals(TEXT("PlayerData"), ESearchCase::IgnoreCase))
			{
				continue;
			}
			void* Row = Data->ContainerPtrToValuePtr<void>(Controller);
			for (TFieldIterator<FBoolProperty> It(Data->Struct); It; ++It)
			{
				const FString Field = Data->Struct->GetAuthoredNameForField(*It);
				if (Field == TEXT("HasKey"))
				{
					It->SetPropertyValue_InContainer(Row, Pawn->GetKeyCount() > 0);
				}
				else if (Field == TEXT("bIsDead"))
				{
					It->SetPropertyValue_InContainer(Row, FRunRosterCheckpoint::IsGhost(*Pawn));
				}
			}
			if (Controller->HasAuthority())
			{
				Controller->ForceNetUpdate();
			}
			break;
		}
	}
}

void FRunRosterCheckpoint::Restore(AProjectSneakCharacter& Pawn, int32 PendingCoins) const
{
	if (!IsGhost(Pawn) && Pawn.characterClass != Character)
	{
		Pawn.SwitchCharacter(Character);
	}
	Pawn.bDungeonClassChosen = true;
	Pawn.NoiseDampeningEffects.Reset();
	if (!bDead)
	{
		for (const FDampening& Effect : Dampening)
		{
			Pawn.ApplyNoiseDampening(Effect.Fraction, static_cast<float>(Effect.Expiry - Pawn.GetWorld()->GetTimeSeconds()));
		}
	}
	Pawn.ApplySettledRunWallet(Bank, Gems);
	Pawn.PendingRunCoins = PendingCoins;
	Pawn.ChangeKeyCount(Keys - Pawn.GetKeyCount());
	if (AController* Controller = Pawn.GetController())
	{
		// The authored controller also initializes its data after possession.
		// Re-read the current pawn so a spent key is never recreated.
		FTimerHandle Refresh;
		Controller->GetWorldTimerManager().SetTimer(Refresh, FTimerDelegate::CreateWeakLambda(Controller, [Controller]()
		{
			RefreshRosterFlags(Controller);
		}), 2.f, false);
	}
	if (bDead && !IsGhost(Pawn))
	{
		Pawn.SwapLifeState(Cast<APlayerController>(Pawn.GetController()));
		return;
	}

	if (UAbilitySystemComponent* ASC = Pawn.GetAbilitySystemComponent(); bHasVitals && !bDead && ASC)
	{
		if (const USharedAttributeSet* Attributes = ASC->GetSet<USharedAttributeSet>())
		{
			ASC->SetNumericAttributeBase(USharedAttributeSet::GetHealthAttribute(),
				FMath::Min(Health, Attributes->GetMaxHealth()));
			ASC->SetNumericAttributeBase(USharedAttributeSet::GetShieldAttribute(),
				FMath::Min(Shield, Attributes->GetMaxShield()));
		}
	}
}

void AProjectSneakGameStateBase::RefreshRunRoster()
{
	if (!HasAuthority() || IsRunRewardFinalized() || !IsDungeonRun())
	{
		return;
	}
	if (!RunRosterId.IsValid())
	{
		RunRosterId = FGuid::NewGuid();
	}
	const double Now = GetWorld()->GetTimeSeconds();
	TArray<APSPlayerState*> Active;
	for (APlayerState* Candidate : PlayerArray)
	{
		APSPlayerState* Player = Cast<APSPlayerState>(Candidate);
		if (IsValid(Player) && !Player->IsInactive() && !Player->IsOnlyASpectator() && !Player->IsABot()
			&& IsValid(Player->GetPlayerController()) && IsValid(Cast<AProjectSneakCharacter>(Player->GetPawn())))
		{
			Active.Add(Player);
		}
	}
	Active.Sort([](const APSPlayerState& A, const APSPlayerState& B) { return A.GetPlayerId() < B.GetPlayerId(); });
	bool bFoundGems = false;
	for (APSPlayerState* Player : Active)
	{
		const FString Key = Player->GetTravelCacheKey();
		if (Key.IsEmpty())
		{
			continue;
		}
		AProjectSneakCharacter* Pawn = CastChecked<AProjectSneakCharacter>(Player->GetPawn());
		FRunRosterCheckpoint* Seat = RunRoster.FindByPredicate([&](const FRunRosterCheckpoint& Entry) { return Entry.Key == Key; });
		if (!Seat)
		{
			Seat = &RunRoster.AddDefaulted_GetRef();
			Seat->Key = Key;
			Seat->bEligible = !bRewardRosterLocked;
			Seat->BoundState = Player;
			Seat->BindTime = Now;
		}
		else if (Seat->BoundState.Get() != Player)
		{
			if (Seat->BoundState.IsValid() && Active.Contains(Seat->BoundState.Get()))
			{
				continue;
			}
			Seat->BoundState = Player;
			Seat->BindTime = Now;
			Seat->ReturnDeadline = 0;
			Seat->bPendingRestore = true;
			Seat->bCardsBound = false;
		}
		// Profile/class startup can span several ticks. Never overwrite the retained
		// seat with a freshly spawned pawn's defaults during that window.
		if (Seat->bPendingRestore)
		{
			if (Now - Seat->BindTime < 0.75)
			{
				continue;
			}
			Seat->bPendingRestore = false;
			Seat->Restore(*Pawn, static_cast<int32>(FMath::Clamp<int64>(RunCoinContributions.FindRef(Key), 0, MAX_int32)));
			Player->ClientBindRunCards(RunRosterId, true, Seat->Keys, Seat->bEligible);
			Seat->bCardsBound = true;
			continue;
		}
		if (!Seat->bCardsBound && Now - Seat->BindTime >= 0.75)
		{
			Player->ClientBindRunCards(RunRosterId, false, 0, Seat->bEligible);
			Seat->bCardsBound = true;
		}
		Seat->Capture(*Pawn);
		bFoundGems |= Seat->Gems > 0;
	}
	// Bound retained history without changing paid slots or their remainder order.
	if (RunRoster.Num() >= 96)
	{
		for (int32 Index = 0; Index < RunRoster.Num() && RunRoster.Num() > 64;)
		{
			const FRunRosterCheckpoint& Entry = RunRoster[Index];
			if (!Entry.BoundState.IsValid() && !Entry.IsAwaitingReturn(Now)
				&& (!bRewardRosterLocked || !Entry.bEligible) && !Entry.bDead && !Entry.Keys
				&& Entry.Gems == 0 && RunCoinContributions.FindRef(Entry.Key) == 0)
			{
				RunCoinContributions.Remove(Entry.Key);
				RunRoster.RemoveAt(Index);
				continue;
			}
			++Index;
		}
	}
	if (!bRewardRosterLocked && !RunRoster.IsEmpty() && (bFoundGems || FDungeonCheckpoint::CurrentFloor(*this) > 1))
	{
		LockRunRoster();
	}
}

void AProjectSneakGameStateBase::LockRunRoster()
{
	if (bRewardRosterLocked)
	{
		return;
	}
	for (FRunRosterCheckpoint& Seat : RunRoster)
	{
		const APSPlayerState* Player = Seat.BoundState.Get();
		Seat.bEligible = (Player && !Player->IsInactive() && IsValid(Player->GetPawn()))
			|| (Seat.bEligible && Seat.IsAwaitingReturn(GetWorld()->GetTimeSeconds()));
	}
	bRewardRosterLocked = true;
}

void AProjectSneakGameStateBase::SerializeRunRoster(FArchive& Ar)
{
	if (Ar.IsSaving())
	{
		RefreshRunRoster();
	}
	int32 Count = RunRoster.Num();
	Ar << RunRosterId << bRewardRosterLocked << Count;
	if (Ar.IsError() || Count < 0 || Count > 128)
	{
		Ar.SetError();
		return;
	}
	if (Ar.IsLoading())
	{
		RunRoster.Reset();
		RunRoster.SetNum(Count);
		RunCoinContributions.Reset();
		RunCoinPot = 0;
	}
	constexpr float MigrationGraceSeconds = 30.f;
	bool bAwaitingSurvivor = false;
	for (FRunRosterCheckpoint& Seat : RunRoster)
	{
		int64 Contribution = RunCoinContributions.FindRef(Seat.Key);
		uint8 Character = static_cast<uint8>(Seat.Character);
		const double Now = GetWorld()->GetTimeSeconds();
		const APlayerController* Controller = Seat.BoundState.IsValid() ? Seat.BoundState->GetPlayerController() : nullptr;
		bool bExpected = Seat.IsAwaitingReturn(Now)
			|| (IsValid(Controller) && !Controller->IsLocalController() && IsValid(Controller->GetPawn()));
		int32 Effects = Seat.Dampening.Num();
		Ar << Effects;
		if (Ar.IsError() || Effects < 0 || Effects > 32)
		{
			Ar.SetError();
			return;
		}
		if (Ar.IsLoading())
		{
			Seat.Dampening.SetNum(Effects);
		}
		for (auto& Effect : Seat.Dampening)
		{
			float Remaining = Ar.IsSaving() ? static_cast<float>(FMath::Max(0.0, Effect.Expiry - Now)) : 0.f;
			Ar << Effect.Fraction << Remaining;
			if (Ar.IsError() || !FMath::IsFinite(Remaining) || Remaining < 0.f || Remaining > 3600.f
				|| !FMath::IsFinite(Effect.Fraction) || Effect.Fraction <= 0.f || Effect.Fraction > 1.f)
			{
				Ar.SetError();
				return;
			}
			if (Ar.IsLoading())
			{
				Effect.Expiry = Now + Remaining;
			}
		}
		Ar << Seat.Key << Seat.Bank << Seat.Gems << Seat.Keys << Seat.Health << Seat.Shield
			<< Character << Seat.bDead << Seat.bEligible << Seat.bHasVitals << Contribution << bExpected;
		if (Ar.IsLoading())
		{
			if (Ar.IsError() || Seat.Key.IsEmpty() || Seat.Key.Len() > 512 || RunCoinContributions.Contains(Seat.Key)
				|| Character > static_cast<uint8>(EPlayerClass::Enforcer) || Seat.Bank < 0 || Seat.Keys < 0 || Seat.Gems < 0
				|| Contribution < 0 || Contribution > MAX_int64 - RunCoinPot
				|| !FMath::IsFinite(Seat.Health) || !FMath::IsFinite(Seat.Shield))
			{
				Ar.SetError();
				return;
			}
			Seat.Character = static_cast<EPlayerClass>(Character);
			if (bExpected)
			{
				Seat.ReturnDeadline = Now + MigrationGraceSeconds;
				bAwaitingSurvivor |= !Seat.bDead;
			}
			RunCoinContributions.Add(Seat.Key, Contribution);
			RunCoinPot += Contribution;
		}
	}
	if (bAwaitingSurvivor)
	{
		FTimerHandle Recheck;
		GetWorldTimerManager().SetTimer(Recheck, this, &AProjectSneakGameStateBase::CheckForPartyWipe,
			MigrationGraceSeconds + 0.1f, false);
	}
}

void APSPlayerState::ClientBindRunCards_Implementation(FGuid RunId, bool bRejoining, int32 Keys, bool bRewardEligible)
{
	if (!bRewardEligible && RunId != ActiveCardRun)
	{
		if (UPSGameInstance_AdvSessions* Sessions = Cast<UPSGameInstance_AdvSessions>(GetGameInstance()))
		{
			Sessions->ShowSessionNotice(NSLOCTEXT("RunRoster", "LateJoin", "This run's rewards are already locked. You can play now and earn rewards next run.").ToString());
			UE_LOG(LogTemp, Log, TEXT("Run roster: late-join reward notice shown."));
		}
	}
	ActiveCardRun = RunId;
	bRestoreRunCards = bRejoining;
	RestoredKeyCount = FMath::Max(0, Keys);
	GetWorldTimerManager().SetTimer(CardSnapshotTimer, this, &APSPlayerState::UpdateRunCards, 0.1f, true,
		bRejoining ? 0.5f : 0.1f);
}

void APSPlayerState::UpdateRunCards()
{
	const AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (!State || !State->IsDungeonRun() || State->IsRunRewardFinalized())
	{
		GetWorldTimerManager().ClearTimer(CardSnapshotTimer);
		return;
	}
	ULocalProfileSubsystem* Profiles = GetLocalProfiles();
	AProjectSneakCharacter* Pawn = Cast<AProjectSneakCharacter>(GetPawn());
	UCardHolder* Holder = IsValid(Pawn) ? Pawn->FindComponentByClass<UCardHolder>() : nullptr;
	const UCardSystem* Cards = GetGameInstance()->GetSubsystem<UCardSystem>();
	if (!Profiles || !IsValid(Holder) || Holder->isLocked || !IsValid(Cards) || !Cards->IsReady()
		|| bIsRestoringPlayer || PendingPlayerRestore.IsSet())
	{
		return;
	}

	if (bRestoreRunCards)
	{
		RefreshRosterFlags(Pawn->GetController());
	}
	if (FRunRosterCheckpoint::IsGhost(*Pawn))
	{
		if (bRestoreRunCards)
		{
			// Ghost possession during reconnect bypasses the ordinary death event.
			// Give the ghost its normal temporary hand instead of a living preset.
			static const TSoftClassPtr<UCard> RockClass(FSoftObjectPath(
				TEXT("/Game/ProjectSneak/Blueprints/Cards/Temporary/Card_Temporary_DullRock.Card_Temporary_DullRock_C")));
			if (UClass* Type = RockClass.LoadSynchronous())
			{
				Holder->RestoreDeck({});
				UCard* Rock = NewObject<UCard>(Holder, Type);
				Rock->holder = Holder;
				Holder->handCards.Add(Rock);
				Rock->OnCardDrawed(Pawn);
			}
			bRestoreRunCards = false;
		}
		Holder->RegisterRunLoadout();
		return;
	}

	FLocalRunCards& Cache = Profiles->RunCards;
	if (Cache.RunId != ActiveCardRun)
	{
		Swap(Cache, Profiles->PreviousRunCards);
	}
	if (bRestoreRunCards)
	{
		bRestoreRunCards = false;
		// Only a server-identified reconnect to this run may consume a local cache.
		// Reconstruct the HUD via the card draw event, never through a pickup RPC.
		if (Cache.RunId == ActiveCardRun)
		{
			Holder->RestoreDeck({});
			auto Add = [Holder, Pawn](const TSoftClassPtr<UCard>& Class, bool bHand)
			{
				UClass* Type = Class.LoadSynchronous();
				if (!Type || Type->HasAnyClassFlags(CLASS_Abstract)
					|| Type->GetDefaultObject<UCard>()->classType == FCardClassType::Artifact)
				{
					return;
				}
				UCard* Card = NewObject<UCard>(Holder, Type);
				Card->holder = Holder;
				if (bHand)
				{
					Holder->handCards.Add(Card);
					Card->OnCardDrawed(Pawn);
				}
				else
				{
					Holder->deckCards.Add(Card);
					Card->OnCardAdded(Pawn);
				}
			};
			for (const TSoftClassPtr<UCard>& Class : Cache.Deck)
			{
				Add(Class, false);
			}
			for (const TSoftClassPtr<UCard>& Class : Cache.Hand)
			{
				Add(Class, true);
			}
		}

		// Key ownership is authoritative, even for clients restarted without a card cache.
		if (RestoredKeyCount > 0)
		{
			static const TSoftClassPtr<UCard> KeyClass(FSoftObjectPath(
				TEXT("/Game/ProjectSneak/Blueprints/Cards/Items/Card_Item_Key.Card_Item_Key_C")));
			if (UClass* Type = KeyClass.LoadSynchronous())
			{
				const int32 Limit = FMath::Min(RestoredKeyCount, Cards->GetHandSize());
				for (int32 I = 0; I < Limit; ++I)
				{
					UCard* Key = NewObject<UCard>(Holder, Type);
					Key->holder = Holder;
					Holder->handCards.Add(Key);
					Key->OnCardDrawed(Pawn);
				}
			}
		}
	}

	Holder->RegisterRunLoadout();
	Cache.RunId = ActiveCardRun;
	auto Remember = [](const TArray<UCard*>& Source, TArray<TSoftClassPtr<UCard>>& Dest)
	{
		Dest.Reset(Source.Num());
		for (const UCard* Card : Source)
		{
			if (IsValid(Card) && Card->classType != FCardClassType::Artifact
				&& Card->GetClass()->GetFName() != TEXT("Card_Item_Key_C"))
			{
				Dest.Emplace(Card->GetClass());
			}
		}
	};
	Remember(Holder->deckCards, Cache.Deck);
	Remember(Holder->handCards, Cache.Hand);
}
