#include "PSGameState/ProjectSneakGameStateBase.h"

#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "Algo/AllOf.h"
#include "Card/Card.h"
#include "Card/CardSystem.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Kismet/GameplayStatics.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemUtils.h"
#include "PSPlayerState/PSPlayerState.h"
#include "ProjectSneakCharacter.h"
#include "TimerManager.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
	struct FRunParticipant
	{
		APlayerController* Controller;
		APSPlayerState* State;
		AProjectSneakCharacter* Pawn;
		FString Key;
		bool bIsDead;
		FString DisplayName;
		int64 CoinsCollected = 0;
		int32 GemsCollected = 0;
		int32 BankedCoins = 0;
		int32 ShareIndex = INDEX_NONE;
	};

	FString SummaryName(FString Persona, int32 Seat)
	{
		Persona.TrimStartAndEndInline();
		if (Persona.IsEmpty() || Persona == TEXT("[unknown]"))
		{
			return FText::Format(NSLOCTEXT("RunSummary", "OfflinePlayer", "Player {0}"), Seat + 1).ToString();
		}
		return Persona;
	}

	FString SteamPersona(const FRunParticipant& Player, const IOnlineIdentityPtr& Steam)
	{
		if (!Steam)
		{
			// The NULL provider uses the machine's unique ID as a nickname.
			return {};
		}
		if (Player.Controller->IsLocalController())
		{
			// Steam exposes the same account for every split-screen controller.
			return Player.Controller->IsPrimaryPlayer() ? Steam->GetPlayerNickname(0) : FString();
		}
		const FUniqueNetIdRepl& Id = Player.State->GetUniqueId();
		if (!Id.IsV1() || !Id.IsValid() || Id.GetType() != FName(TEXT("STEAM")))
		{
			return {};
		}
		const FString Persona = Steam->GetPlayerNickname(*Id.GetUniqueNetId());
		// A remote persona may not be cached yet. The guest also sent its nickname at login.
		return Persona.IsEmpty() || Persona == TEXT("[unknown]") ? Player.State->GetPlayerName() : Persona;
	}

	TArray<FRunParticipant> GetRunParticipants(const UWorld& World)
	{
		TArray<FRunParticipant> Participants;
		for (auto It = World.GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Controller = It->Get();
			APSPlayerState* State = IsValid(Controller) ? Controller->GetPlayerState<APSPlayerState>() : nullptr;
			if (!IsValid(State) || State->IsInactive() || State->IsOnlyASpectator())
			{
				continue;
			}

			AProjectSneakCharacter* Pawn = Controller->GetPawn<AProjectSneakCharacter>();
			if (IsValid(Pawn))
			{
				Participants.Add({ Controller, State, Pawn, State->GetTravelCacheKey(), FRunRosterCheckpoint::IsGhost(*Pawn) });
			}
		}
		Participants.Sort([](const FRunParticipant& A, const FRunParticipant& B)
		{
			return A.State->GetPlayerId() < B.State->GetPlayerId();
		});
		return Participants;
	}

	int64 GetShare(int64 Total, int32 ParticipantCount, int32 Index, bool bIsDead)
	{
		if (bIsDead || Index < 0 || Index >= ParticipantCount)
		{
			return 0;
		}
		return Total / ParticipantCount + (Index < Total % ParticipantCount ? 1 : 0);
	}

	int32 WalletAmount(int64 Value)
	{
		return static_cast<int32>(FMath::Clamp<int64>(Value, 0, MAX_int32));
	}

	int32 GetArtifactGems(const UCard* Card)
	{
		// The value printed on the card is authored on its Blueprint.
		const FIntProperty* Value = Card && Card->classType == FCardClassType::Artifact
			? FindFProperty<FIntProperty>(Card->GetClass(), TEXT("GemValue")) : nullptr;
		if (!Value)
		{
			UE_LOG(LogTemp, Error, TEXT("Run artifact %s has no gem value to pay."), *GetNameSafe(Card));
			return 0;
		}
		return FMath::Max(0, Value->GetPropertyValue_InContainer(Card));
	}

	template <typename PropertyType>
	const PropertyType* FindSummaryField(const UScriptStruct& RowStruct, const TCHAR* AuthoredName)
	{
		for (TFieldIterator<PropertyType> It(&RowStruct); It; ++It)
		{
			if (RowStruct.GetAuthoredNameForField(*It) == AuthoredName)
			{
				return *It;
			}
		}
		return nullptr;
	}

	void ShowRunSummary(FRunParticipant& Recipient, const TArray<FRunParticipant>& Participants,
		int64 TotalCoins, int64 TotalGems, int64 CoinShare, int64 GemShare)
	{
		// Keep the authored summary widget and owning-client RPC. Its row struct is a Blueprint asset.
		UFunction* Function = Recipient.Controller->FindFunction(TEXT("CLIENT_ShowRunEndScreen"));
		if (!Function)
		{
			return;
		}

		const FArrayProperty* RowsProperty = FindFProperty<FArrayProperty>(Function, TEXT("PlayerDatas"));
		const FStructProperty* RowProperty = RowsProperty ? CastField<FStructProperty>(RowsProperty->Inner) : nullptr;
		const FIntProperty* TotalCoinsProperty = FindFProperty<FIntProperty>(Function, TEXT("TotalCoins"));
		const FIntProperty* TotalGemsProperty = FindFProperty<FIntProperty>(Function, TEXT("TotalGems"));
		const FIntProperty* SplitCoinsProperty = FindFProperty<FIntProperty>(Function, TEXT("SplitCoins"));
		const FIntProperty* SplitGemsProperty = FindFProperty<FIntProperty>(Function, TEXT("SplitGems"));
		if (!RowProperty || !TotalCoinsProperty || !TotalGemsProperty || !SplitCoinsProperty || !SplitGemsProperty)
		{
			UE_LOG(LogTemp, Error, TEXT("Run summary RPC no longer matches its authored parameters."));
			return;
		}

		const UScriptStruct& RowStruct = *RowProperty->Struct;
		const FStrProperty* PlayerName = FindSummaryField<FStrProperty>(RowStruct, TEXT("PlayerName"));
		const FIntProperty* CoinsCollected = FindSummaryField<FIntProperty>(RowStruct, TEXT("CoinsCollected"));
		const FIntProperty* GemsCollected = FindSummaryField<FIntProperty>(RowStruct, TEXT("GemsCollected"));
		const FBoolProperty* IsDead = FindSummaryField<FBoolProperty>(RowStruct, TEXT("bIsDead"));
		const FIntProperty* PlayerId = FindSummaryField<FIntProperty>(RowStruct, TEXT("PlayerID"));
		const FBoolProperty* HasKey = FindSummaryField<FBoolProperty>(RowStruct, TEXT("HasKey"));
		const FStructProperty* UniqueId = FindSummaryField<FStructProperty>(RowStruct, TEXT("UniqueID"));
		if (!PlayerName || !CoinsCollected || !GemsCollected || !IsDead || !PlayerId || !HasKey || !UniqueId
			|| UniqueId->Struct != FUniqueNetIdRepl::StaticStruct())
		{
			UE_LOG(LogTemp, Error, TEXT("Run summary row no longer matches its authored fields."));
			return;
		}

		FStructOnScope Parameters(Function);
		uint8* Values = Parameters.GetStructMemory();
		TotalCoinsProperty->SetPropertyValue_InContainer(Values, WalletAmount(TotalCoins));
		TotalGemsProperty->SetPropertyValue_InContainer(Values, WalletAmount(TotalGems));
		SplitCoinsProperty->SetPropertyValue_InContainer(Values, WalletAmount(CoinShare));
		SplitGemsProperty->SetPropertyValue_InContainer(Values, WalletAmount(GemShare));

		FScriptArrayHelper Rows(RowsProperty, RowsProperty->ContainerPtrToValuePtr<void>(Values));
		for (const FRunParticipant& Participant : Participants)
		{
			uint8* Row = Rows.GetRawPtr(Rows.AddValue());
			PlayerName->SetPropertyValue_InContainer(Row, Participant.DisplayName);
			CoinsCollected->SetPropertyValue_InContainer(Row, WalletAmount(Participant.CoinsCollected));
			GemsCollected->SetPropertyValue_InContainer(Row, Participant.GemsCollected);
			IsDead->SetPropertyValue_InContainer(Row, Participant.bIsDead);
			PlayerId->SetPropertyValue_InContainer(Row, Participant.State->GetPlayerId());
			HasKey->SetPropertyValue_InContainer(Row, Participant.Pawn && Participant.Pawn->GetKeyCount() > 0);
			*UniqueId->ContainerPtrToValuePtr<FUniqueNetIdRepl>(Row) = Participant.State->GetUniqueId();
		}

		Recipient.Controller->ProcessEvent(Function, Values);
	}
}

void FRunArtifactBonus::Secure(const FString& CarrierKey, const FGuid& CardId, int32 Gems)
{
	if (!Artifacts.Contains(CardId))
	{
		Artifacts.Add(CardId, { CarrierKey, FMath::Max(0, Gems) });
	}
}

int64 FRunArtifactBonus::GetTotal() const
{
	int64 Total = 0;
	for (const TPair<FGuid, FEntry>& Artifact : Artifacts)
	{
		Total += Artifact.Value.Gems;
	}
	return Total;
}

int64 FRunArtifactBonus::GetCarried(const FString& CarrierKey) const
{
	int64 Total = 0;
	for (const TPair<FGuid, FEntry>& Artifact : Artifacts)
	{
		Total += Artifact.Value.CarrierKey == CarrierKey ? Artifact.Value.Gems : 0;
	}
	return Total;
}

bool AProjectSneakGameStateBase::IsDungeonRun() const
{
	return UGameplayStatics::GetCurrentLevelName(this).StartsWith(TEXT("Lvl_DungeonFloor_"));
}

void AProjectSneakGameStateBase::FinishRunFromExtraction(const AActor* Source)
{
	if (AProjectSneakGameStateBase* State = Source && Source->GetWorld()
		? Source->GetWorld()->GetGameState<AProjectSneakGameStateBase>() : nullptr)
	{
		State->FinalizeRun(EProjectSneakRunEndReason::Extraction);
	}
}

void AProjectSneakGameStateBase::CheckRunAfterPlayerDeath(const AActor* Source)
{
	if (AProjectSneakGameStateBase* State = Source && Source->GetWorld()
		? Source->GetWorld()->GetGameState<AProjectSneakGameStateBase>() : nullptr)
	{
		State->CheckForPartyWipe();
	}
}

int32 AProjectSneakGameStateBase::CollectRunCoins(APSPlayerState& PlayerState, int32 CollectedCoins)
{
	if (!HasAuthority() || IsRunRewardFinalized() || CollectedCoins <= 0)
	{
		return 0;
	}

	RefreshRunRoster();
	LockRunRoster();
	int64& Contribution = RunCoinContributions.FindOrAdd(PlayerState.GetTravelCacheKey());
	Contribution += CollectedCoins;
	RunCoinPot += CollectedCoins;
	return WalletAmount(Contribution);
}

void AProjectSneakGameStateBase::CheckForPartyWipe()
{
	if (!HasAuthority() || IsRunRewardFinalized() || !IsDungeonRun())
	{
		return;
	}

	RefreshRunRoster();
	const TArray<FRunParticipant> Participants = GetRunParticipants(*GetWorld());
	const double Now = GetWorld()->GetTimeSeconds();
	if (RunRoster.ContainsByPredicate([Now](const FRunRosterCheckpoint& Seat)
	{
		return !Seat.bDead && Seat.IsAwaitingReturn(Now);
	}))
	{
		// A ghost can become host before a surviving teammate has reconnected.
		return;
	}
	// A returning ghost temporarily possesses a newly spawned living pawn before
	// profile startup finishes. Its retained life state wins during this interval.
	if (!Participants.IsEmpty() && Algo::AllOf(Participants, [this](const FRunParticipant& Participant)
	{
		return Participant.bIsDead || RunRoster.ContainsByPredicate([&](const FRunRosterCheckpoint& Seat)
		{
			return Seat.BoundState.Get() == Participant.State && Seat.bPendingRestore && Seat.bDead;
		});
	}))
	{
		FinalizeRun(EProjectSneakRunEndReason::PartyWipe);
	}
}

void AProjectSneakGameStateBase::RemovePlayerState(APlayerState* PlayerState)
{
	Super::RemovePlayerState(PlayerState);
	if (HasAuthority() && IsDungeonRun() && !IsRunRewardFinalized())
	{
		for (FRunRosterCheckpoint& Seat : RunRoster)
		{
			if (Seat.BoundState.Get() == PlayerState)
			{
				// Some game modes reactivate the same PlayerState object on reconnect.
				// Mark this seat detached even when that pointer survives the trip.
				Seat.BoundState.Reset();
				Seat.bPendingRestore = false;
				break;
			}
		}
		GetWorldTimerManager().SetTimerForNextTick(this, &AProjectSneakGameStateBase::CheckForPartyWipe);
	}
}

bool AProjectSneakGameStateBase::FinalizeRun(EProjectSneakRunEndReason Reason)
{
	if (!HasAuthority() || Reason == EProjectSneakRunEndReason::None || IsRunRewardFinalized() || !IsDungeonRun())
	{
		return false;
	}

	RefreshRunRoster();
	TArray<FRunParticipant> Participants = GetRunParticipants(*GetWorld());
	if (Participants.IsEmpty())
	{
		GetWorldTimerManager().ClearTimer(PendingSettlementTimer);
		RunArtifactBonus.Reset();
		return false;
	}

	if (Reason == EProjectSneakRunEndReason::Extraction)
	{
		UCardSystem* Cards = GetGameInstance()->GetSubsystem<UCardSystem>();
		for (const FRunParticipant& Participant : Participants)
		{
			if (Participant.bIsDead)
			{
				continue;
			}
			for (const TPair<FGuid, int32>& Artifact : Participant.Pawn->GetRunArtifactCards())
			{
				RunArtifactBonus.Secure(Participant.Key, Artifact.Key, GetArtifactGems(Cards ? Cards->GetDefaultCard(Artifact.Key) : nullptr));
			}
		}
	}

	const double Now = GetWorld()->GetTimeSeconds();
	if (RunRoster.ContainsByPredicate([Now](const FRunRosterCheckpoint& Seat)
	{
		return !Seat.bDead && (Seat.IsAwaitingReturn(Now) || (Seat.bPendingRestore && Seat.BoundState.IsValid()));
	}))
	{
		if (!GetWorldTimerManager().IsTimerActive(PendingSettlementTimer))
		{
			if (auto* Sessions = Cast<UPSGameInstance_AdvSessions>(GetGameInstance()))
			{
				Sessions->ShowSessionNotice(NSLOCTEXT("RunRoster", "AwaitingTeam", "Waiting for teammates to reconnect before splitting rewards.").ToString());
			}
			GetWorldTimerManager().SetTimer(PendingSettlementTimer, FTimerDelegate::CreateWeakLambda(this, [this, Reason]()
			{
				FinalizeRun(Reason);
			}), 0.25f, true);
		}
		return true;
	}
	GetWorldTimerManager().ClearTimer(PendingSettlementTimer);
	LockRunRoster();

	// One server snapshot owns both the roster and the payout, even if two end conditions fire together.
	RunEndReason = Reason;
	IOnlineSubsystem* OnlineService = Online::GetSubsystem(GetWorld());
	const IOnlineIdentityPtr Steam = OnlineService && OnlineService->GetSubsystemName() == FName(TEXT("STEAM"))
		? OnlineService->GetIdentityInterface() : nullptr;
	for (int32 Index = 0; Index < Participants.Num(); ++Index)
	{
		Participants[Index].DisplayName = SummaryName(SteamPersona(Participants[Index], Steam), Index);
	}
	// Artifacts only pay on escape. A wipe or an abandoned run leaves them behind.
	const bool bPayArtifacts = Reason == EProjectSneakRunEndReason::Extraction;
	int64 TotalGems = bPayArtifacts ? RunArtifactBonus.GetTotal() : 0;
	int32 SeatCount = 0;
	for (const FRunRosterCheckpoint& Seat : RunRoster)
	{
		TotalGems += FMath::Max(0, Seat.Gems);
		FRunParticipant* Participant = Participants.FindByPredicate([&Seat](const FRunParticipant& Entry)
		{
			return Seat.BoundState.Get() == Entry.State && Entry.Key == Seat.Key;
		});
		if (Participant)
		{
			Participant->BankedCoins = FMath::Max(0, Seat.Bank);
			Participant->CoinsCollected = RunCoinContributions.FindRef(Seat.Key);
			Participant->GemsCollected = WalletAmount(int64(FMath::Max(0, Seat.Gems))
				+ (bPayArtifacts ? RunArtifactBonus.GetCarried(Seat.Key) : 0));
			Participant->bIsDead |= Seat.bDead;
			Participant->ShareIndex = Seat.bEligible ? SeatCount : INDEX_NONE;
		}
		// Preserve each original slot and remainder position, including a missing
		// or dead teammate. Never pay an absent controller or redistribute its share.
		SeatCount += Seat.bEligible ? 1 : 0;
	}

	for (FRunParticipant& Participant : Participants)
	{
		const int64 CoinShare = GetShare(RunCoinPot, SeatCount, Participant.ShareIndex, Participant.bIsDead);
		const int64 GemShare = GetShare(TotalGems, SeatCount, Participant.ShareIndex, Participant.bIsDead);
		Participant.State->SetSettledRunWallet(RunRosterId, Participant.BankedCoins, WalletAmount(CoinShare), WalletAmount(GemShare));
		ShowRunSummary(Participant, Participants, RunCoinPot, TotalGems, CoinShare, GemShare);
	}

	ForceNetUpdate();
	PresentFinalizedRun();
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRunSummaryNameTest, "MulliganKeep.Multiplayer.RunRewards.SummaryNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FRunSummaryNameTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Keep Steam persona"), SummaryName(TEXT("The Bell Keeper"), 0), FString(TEXT("The Bell Keeper")));
	TestEqual(TEXT("Offline seat"), SummaryName(TEXT("  "), 0), FString(TEXT("Player 1")));
	TestEqual(TEXT("Unresolved second seat"), SummaryName(TEXT("[unknown]"), 1), FString(TEXT("Player 2")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRunArtifactBonusTest, "MulliganKeep.Multiplayer.RunRewards.Artifacts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FRunArtifactBonusTest::RunTest(const FString& Parameters)
{
	const TPair<const TCHAR*, int32> Advertised[] = {
		{ TEXT("/Game/ProjectSneak/Blueprints/Cards/BP_ArtifactCard.BP_ArtifactCard_C"), 8 },
		{ TEXT("/Game/ProjectSneak/Blueprints/Cards/BP_ArtifactCard_Floor2.BP_ArtifactCard_Floor2_C"), 20 },
		{ TEXT("/Game/ProjectSneak/Blueprints/Cards/BP_ArtifactCard_Floor3.BP_ArtifactCard_Floor3_C"), 32 }
	};
	FRunArtifactBonus Bonus;
	TestEqual(TEXT("Escaping without an artifact pays no bonus"), Bonus.GetTotal(), int64(0));
	for (const TPair<const TCHAR*, int32>& Artifact : Advertised)
	{
		const UClass* Class = LoadClass<UCard>(nullptr, Artifact.Key);
		if (!TestNotNull(Artifact.Key, Class))
		{
			return false;
		}
		const UCard* Card = Class->GetDefaultObject<UCard>();
		TestEqual(FString::Printf(TEXT("%s pays the value printed on the card"), *Card->name.ToString()), GetArtifactGems(Card), Artifact.Value);
		TestTrue(TEXT("The printed text names the same value"), Card->description.ToString().Contains(FString::FromInt(Artifact.Value)));
	}

	const FGuid Bell = FGuid::NewGuid();
	Bonus.Secure(TEXT("Carrier"), Bell, 8);
	Bonus.Secure(TEXT("Carrier"), Bell, 8);
	Bonus.Secure(TEXT("Friend"), Bell, 8);
	TestEqual(TEXT("Settlement retries and handoffs pay one artifact once"), Bonus.GetTotal(), int64(8));
	TestEqual(TEXT("The summary credits the player who carried it out"), Bonus.GetCarried(TEXT("Carrier")), int64(8));
	TestEqual(TEXT("Nobody else is credited"), Bonus.GetCarried(TEXT("Friend")), int64(0));
	TestEqual(TEXT("Two living players split loot and bonus evenly"), GetShare(6 + Bonus.GetTotal(), 2, 1, false), int64(7));
	Bonus.Secure(TEXT("Friend"), FGuid::NewGuid(), 20);
	TestEqual(TEXT("A second artifact adds its own value"), Bonus.GetTotal(), int64(28));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRunRewardShareTest, "MulliganKeep.Multiplayer.RunRewards.Remainders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FRunRewardShareTest::RunTest(const FString& Parameters)
{
	FRunRosterCheckpoint Returning;
	Returning.bEligible = true;
	Returning.ReturnDeadline = 30.0;
	TestTrue(TEXT("An original seat remains reserved while the peer is reconnecting"), Returning.IsAwaitingReturn(4.0));
	TestFalse(TEXT("A missing player cannot delay settlement indefinitely"), Returning.IsAwaitingReturn(30.0));
	Returning.ReturnDeadline = 0;
	TestFalse(TEXT("An ordinary disconnect has no migration grace"), Returning.IsAwaitingReturn(4.0));
	TestEqual(TEXT("A solo survivor gets every coin"), GetShare(19, 1, 0, false), int64(19));
	TestEqual(TEXT("The first living server player ID receives the remainder"), GetShare(10, 3, 0, false), int64(4));
	TestEqual(TEXT("The second living server player ID receives the common share"), GetShare(10, 3, 1, false), int64(3));
	TestEqual(TEXT("The last living server player ID receives the common share"), GetShare(10, 3, 2, false), int64(3));
	TestEqual(TEXT("A pool smaller than the party is distributed without loss"),
		GetShare(2, 4, 0, false) + GetShare(2, 4, 1, false) + GetShare(2, 4, 2, false) + GetShare(2, 4, 3, false), int64(2));
	TestEqual(TEXT("An empty pool has no rewards"), GetShare(0, 4, 0, false), int64(0));
	TestEqual(TEXT("A dead participant forfeits their share even at the remainder index"), GetShare(10, 3, 0, true), int64(0));
	TestEqual(TEXT("A late arrival receives no share"), GetShare(19, 2, INDEX_NONE, false), int64(0));
	TestEqual(TEXT("No eligible players cannot divide by zero"), GetShare(19, 0, 0, false), int64(0));
	TestEqual(TEXT("A solo party wipe has no payout"), GetShare(19, 1, 0, true), int64(0));
	return true;
}
#endif
