#include "Data/ProfileFile.h"

#include "Data/PSSaveGame.h"
#include "Kismet/GameplayStatics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#endif

namespace
{
	/** Every complete save ends its last object with a "None" tag and an empty object id. */
	bool HasCompleteEnding(const TArray<uint8>& Bytes)
	{
		static const uint8 Ending[] = { 5, 0, 0, 0, 'N', 'o', 'n', 'e', 0, 0, 0, 0, 0 };
		constexpr int32 Size = UE_ARRAY_COUNT(Ending);
		return Bytes.Num() > Size && FMemory::Memcmp(Bytes.GetData() + Bytes.Num() - Size, Ending, Size) == 0;
	}

	struct FProfileBytes
	{
		TArray<uint8> Bytes;
		const UPSSaveGame* Save = nullptr;
		bool bComplete = false;
	};

	FProfileBytes LoadProfileBytes(const FString& Slot)
	{
		FProfileBytes File;
		if (UGameplayStatics::DoesSaveGameExist(Slot, 0) && UGameplayStatics::LoadDataFromSlot(File.Bytes, Slot, 0)
			&& !File.Bytes.IsEmpty())
		{
			File.Save = Cast<UPSSaveGame>(UGameplayStatics::LoadGameFromMemory(File.Bytes));
			File.bComplete = File.Save && HasCompleteEnding(File.Bytes);
		}
		return File;
	}
}

FString ProfileFile::GetBackupSlot(const FString& Slot)
{
	return Slot + TEXT("_backup");
}

ProfileFile::EReadResult ProfileFile::Read(const FString& Slot, FPlayerSave& OutSave)
{
	if (!UGameplayStatics::DoesSaveGameExist(Slot, 0))
	{
		return EReadResult::Missing;
	}

	const FProfileBytes Current = LoadProfileBytes(Slot);
	if (Current.bComplete)
	{
		OutSave = Current.Save->playerSave;
		return EReadResult::Loaded;
	}
	if (const FProfileBytes Backup = LoadProfileBytes(GetBackupSlot(Slot)); Backup.bComplete)
	{
		UE_LOG(LogTemp, Warning, TEXT("Profile %s is damaged. Loaded its backup."), *Slot);
		OutSave = Backup.Save->playerSave;
		return EReadResult::Recovered;
	}
	if (Current.Save)
	{
		// The ending is unfamiliar but the engine accepts the file, and nothing better exists.
		OutSave = Current.Save->playerSave;
		return EReadResult::Loaded;
	}
	return EReadResult::Damaged;
}

bool ProfileFile::Write(const FString& Slot, const FPlayerSave& PlayerSave)
{
	if (UGameplayStatics::DoesSaveGameExist(Slot, 0))
	{
		const FProfileBytes Current = LoadProfileBytes(Slot);
		// Never let a damaged file replace the good backup. Keep it under its own name instead.
		const FString KeepSlot = Current.bComplete ? GetBackupSlot(Slot)
			: FString::Printf(TEXT("%s_damaged_%s"), *Slot, *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S_%s")));
		if (!Current.Bytes.IsEmpty() && !UGameplayStatics::SaveDataToSlot(Current.Bytes, KeepSlot, 0))
		{
			UE_LOG(LogTemp, Error, TEXT("Could not keep a copy of %s. The profile was not changed."), *Slot);
			return false;
		}
	}

	UPSSaveGame* Save = NewObject<UPSSaveGame>();
	Save->playerSave = PlayerSave;
	if (!UGameplayStatics::SaveGameToSlot(Save, Slot, 0))
	{
		UE_LOG(LogTemp, Error, TEXT("Could not write player progression to %s"), *Slot);
		return false;
	}
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProfileFileTest, "MulliganKeep.Multiplayer.PlayerSave.DamagedProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FProfileFileTest::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("is damaged. Loaded its backup"), EAutomationExpectedErrorFlags::Contains, 0);
	const FString Slot = TEXT("automation_profile_") + FGuid::NewGuid().ToString();
	const FString Backup = ProfileFile::GetBackupSlot(Slot);
	ON_SCOPE_EXIT
	{
		TArray<FString> Files;
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("SaveGames");
		IFileManager::Get().FindFiles(Files, *(Folder / (Slot + TEXT("*.sav"))), true, false);
		for (const FString& File : Files)
		{
			UGameplayStatics::DeleteGameInSlot(FPaths::GetBaseFilename(File), 0);
		}
	};
	auto CountDamagedCopies = [&Slot]()
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(FPaths::ProjectSavedDir() / TEXT("SaveGames") / (Slot + TEXT("_damaged_*.sav"))), true, false);
		return Files.Num();
	};
	auto MakeSave = [](int32 Coins)
	{
		FPlayerSave Save;
		Save.coins = Coins;
		Save.gems = 7;
		Save.cardInventory.Add(FGuid(1, 2, 3, 4), 3);
		Save.characterSet.FindOrAdd(EPlayerClass::Hacker).deckPreset = { FGuid(1, 2, 3, 4) };
		return Save;
	};

	FPlayerSave Read;
	TestTrue(TEXT("A new player has no profile"), ProfileFile::Read(Slot, Read) == ProfileFile::EReadResult::Missing);
	TestTrue(TEXT("The first save succeeds"), ProfileFile::Write(Slot, MakeSave(100)));
	TestTrue(TEXT("The second save succeeds"), ProfileFile::Write(Slot, MakeSave(200)));
	TestTrue(TEXT("A healthy profile loads normally"), ProfileFile::Read(Slot, Read) == ProfileFile::EReadResult::Loaded);
	TestEqual(TEXT("It holds the latest balance"), Read.coins, 200);

	TArray<uint8> Healthy;
	UGameplayStatics::LoadDataFromSlot(Healthy, Slot, 0);
	TArray<uint8> CutShort(Healthy.GetData(), Healthy.Num() / 2);
	TArray<uint8> Zeroed;
	Zeroed.SetNumZeroed(Healthy.Num());
	for (const TArray<uint8>& Damage : { CutShort, Zeroed })
	{
		UGameplayStatics::SaveDataToSlot(Damage, Slot, 0);
		Read = FPlayerSave();
		TestTrue(TEXT("A damaged profile falls back to the backup"), ProfileFile::Read(Slot, Read) == ProfileFile::EReadResult::Recovered);
		TestTrue(TEXT("The backup is the previous complete save"), Read.coins == 100 && Read.cardInventory.Num() == 1 && Read.characterSet.Num() == 1);
	}
	TArray<uint8> OnDisk;
	UGameplayStatics::LoadDataFromSlot(OnDisk, Slot, 0);
	TestTrue(TEXT("Reading never changes the damaged file"), OnDisk == Zeroed);

	TestTrue(TEXT("Saving resumes after recovery"), ProfileFile::Write(Slot, MakeSave(300)));
	TestEqual(TEXT("The damaged file is kept under its own name"), CountDamagedCopies(), 1);
	TestTrue(TEXT("The new profile loads"), ProfileFile::Read(Slot, Read) == ProfileFile::EReadResult::Loaded && Read.coins == 300);
	TestTrue(TEXT("The good backup was not replaced by the damaged file"),
		ProfileFile::Read(Backup, Read) == ProfileFile::EReadResult::Loaded && Read.coins == 100);

	UGameplayStatics::SaveDataToSlot(Zeroed, Slot, 0);
	UGameplayStatics::SaveDataToSlot(Zeroed, Backup, 0);
	TestTrue(TEXT("Without a readable copy the profile is reported as damaged"),
		ProfileFile::Read(Slot, Read) == ProfileFile::EReadResult::Damaged);
	return true;
}
#endif
