#include "PSPlayerState/PSPlayerState.h"

#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "ProjectSneakCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Data/PSSaveGame.h"
#include "Misc/AutomationTest.h"
#endif

namespace
{
	int32 AddRunShare(int32 Bank, int32 Share)
	{
		return static_cast<int32>(FMath::Clamp<int64>(int64(Bank) + Share, 0, MAX_int32));
	}

	bool RecordRunShare(FPlayerSave& Save, FGuid RunId, int32 CoinShare, int32 GemShare)
	{
		if (!RunId.IsValid() || CoinShare < 0 || GemShare < 0 || Save.SettledRunIds.Contains(RunId))
		{
			return false;
		}
		Save.coins = AddRunShare(Save.coins, CoinShare);
		Save.gems = GemShare;
		Save.SettledRunIds.Add(RunId);
		return true;
	}
}

int32 APSPlayerState::GetLocalBankOr(int32 Fallback) const
{
	return bLocalWalletResolved && (GetNetMode() == NM_Client || bLocalDungeonWallet) ? PlayerSave.coins : Fallback;
}

bool APSPlayerState::IsShopWalletReady() const
{
	return bLocalWalletResolved || bLobbyWalletOpened;
}

void APSPlayerState::ServerOpenLobbyWallet_Implementation(int32 Coins, int32 Gems)
{
	// Local profiles are the only source of the opening balance. Once opened,
	// only approved shop transactions can change this guest's lobby wallet.
	const APlayerController* Controller = GetPlayerController();
	if (!Controller || Controller->IsLocalController() || bLobbyWalletOpened || Coins < 0 || Gems < 0
		|| UGameplayStatics::GetCurrentLevelName(this) != TEXT("Lvl_TutoHub") || !GetPawn<AProjectSneakCharacter>())
	{
		return;
	}
	bLobbyWalletOpened = true;
	ApplyShopWallet(Coins, Gems);
}

void APSPlayerState::ApplyShopWallet(int32 Coins, int32 Gems)
{
	if (!IsShopWalletReady() || Coins < 0 || Gems < 0 || UGameplayStatics::GetCurrentLevelName(this) != TEXT("Lvl_TutoHub"))
	{
		return;
	}
	PlayerSave.coins = Coins;
	PlayerSave.gems = Gems;
	if (AProjectSneakCharacter* Character = GetPawn<AProjectSneakCharacter>())
	{
		Character->ApplySettledRunWallet(Coins, Gems);
	}
}

void APSPlayerState::SetSettledRunWallet(FGuid RunId, int32 Bank, int32 CoinShare, int32 GemShare)
{
	if (!HasAuthority() || !RunId.IsValid() || CoinShare < 0 || GemShare < 0)
	{
		return;
	}
	if (GetLocalProfiles())
	{
		ApplyRunShare(RunId, CoinShare, GemShare);
		return;
	}

	// Never replace the owner's bank with the host's potentially stale copy.
	PlayerSave.coins = AddRunShare(Bank, CoinShare);
	PlayerSave.gems = GemShare;
	if (AProjectSneakCharacter* Character = GetPawn<AProjectSneakCharacter>())
	{
		Character->ApplySettledRunWallet(PlayerSave.coins, PlayerSave.gems);
	}
	ClientSetSettledRunWallet(RunId, CoinShare, GemShare);
}

void APSPlayerState::ClientSetSettledRunWallet_Implementation(FGuid RunId, int32 CoinShare, int32 GemShare)
{
	ApplyRunShare(RunId, CoinShare, GemShare);
}

void APSPlayerState::ApplyRunShare(FGuid RunId, int32 CoinShare, int32 GemShare)
{
	// End Run can pause the world before the pawn or deck is restored. In that
	// case resolve a complete local snapshot synchronously, never save defaults.
	if (!bLocalWalletResolved && !ReadLocalProfile(PlayerSave))
	{
		return;
	}
	if (!RecordRunShare(PlayerSave, RunId, CoinShare, GemShare))
	{
		return;
	}
	bWalletSettled = true;
	if (PendingPlayerRestore.IsSet())
	{
		PendingPlayerRestore->Save.coins = PlayerSave.coins;
		PendingPlayerRestore->Save.gems = PlayerSave.gems;
		PendingPlayerRestore->Save.SettledRunIds = PlayerSave.SettledRunIds;
	}
	if (AProjectSneakCharacter* Character = GetPawn<AProjectSneakCharacter>())
	{
		Character->ApplySettledRunWallet(PlayerSave.coins, PlayerSave.gems);
	}
	if (CanSavePlayerData())
	{
		RefreshPlayerSave();
	}
	CacheLocalProgress();
	WriteLocalProfile(PlayerSave);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGuestRunWalletTest, "MulliganKeep.Multiplayer.RunRewards.ProfileWallet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGuestRunWalletTest::RunTest(const FString& Parameters)
{
	FPlayerSave Save;
	Save.coins = 723;
	Save.gems = 19;
	const FGuid Wipe = FGuid::NewGuid();
	const FGuid Extraction = FGuid::NewGuid();
	TestTrue(TEXT("Zero payout is a settlement"), RecordRunShare(Save, Wipe, 0, 0));
	TestEqual(TEXT("Death preserves bank"), Save.coins, 723);
	TestEqual(TEXT("No run gems retained on death"), Save.gems, 0);
	TestTrue(TEXT("New run pays"), RecordRunShare(Save, Extraction, 5, 3));
	UPSSaveGame* Slot = NewObject<UPSSaveGame>();
	Slot->playerSave = Save;
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("Wallet serializes"), UGameplayStatics::SaveGameToMemory(Slot, Bytes)))
	{
		return false;
	}
	UPSSaveGame* Loaded = Cast<UPSSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestNotNull(TEXT("Wallet reloads"), Loaded))
	{
		return false;
	}
	FPlayerSave& Reconnected = Loaded->playerSave;
	TestFalse(TEXT("Duplicate payment refused"), RecordRunShare(Reconnected, Extraction, 5, 3));
	TestFalse(TEXT("Late wipe cannot erase current award"), RecordRunShare(Reconnected, Wipe, 0, 0));
	TestFalse(TEXT("Missing run identity refused"), RecordRunShare(Reconnected, FGuid(), 25, 1));
	TestFalse(TEXT("Negative award refused"), RecordRunShare(Reconnected, FGuid::NewGuid(), -1, 1));
	TestEqual(TEXT("Only one share credited"), Reconnected.coins, 728);
	TestEqual(TEXT("Gems remain the last earned share"), Reconnected.gems, 3);
	TestTrue(TEXT("Large award accepted"), RecordRunShare(Reconnected, FGuid::NewGuid(), MAX_int32, 1));
	TestEqual(TEXT("Coin addition saturates"), Reconnected.coins, MAX_int32);
	return true;
}
#endif
