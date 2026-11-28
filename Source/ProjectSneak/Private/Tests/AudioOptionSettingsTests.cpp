#if WITH_DEV_AUTOMATION_TESTS

#include "PlayerOptionSettings.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioOptionDefaultsTest,
	"MulliganKeep.Audio.Options.DefaultsAndClamping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FAudioOptionDefaultsTest::RunTest(const FString& Parameters)
{
	const FPlayerOptionSettings Defaults;
	TestTrue(TEXT("A fresh profile has audible master volume"), Defaults.MasterVolume > 0.0f);
	TestTrue(TEXT("A fresh profile has audible music volume"), Defaults.MusicVolume > 0.0f);
	TestTrue(TEXT("A fresh profile has audible effects volume"), Defaults.EffectsVolume > 0.0f);

	FPlayerOptionSettings Options;
	Options.MasterVolume = -1.0f;
	Options.MusicVolume = FPlayerOptionSettings::MaxAudioVolume + 1.0f;
	Options.EffectsVolume = std::numeric_limits<float>::quiet_NaN();
	Options.SanitizeAudioVolumes();

	TestEqual(TEXT("Negative volume clamps to mute"), Options.MasterVolume, 0.0f);
	TestEqual(TEXT("Volume above the slider range clamps to maximum"), Options.MusicVolume, FPlayerOptionSettings::MaxAudioVolume);
	TestEqual(TEXT("An invalid saved volume uses the default"), Options.EffectsVolume, Defaults.EffectsVolume);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAudioOptionSaveTest,
	"MulliganKeep.Audio.Options.SaveRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FAudioOptionSaveTest::RunTest(const FString& Parameters)
{
	UPSOptionsSave* Save = NewObject<UPSOptionsSave>();
	Save->playerOptionsSettings.MasterVolume = 0.0f;
	Save->playerOptionsSettings.MusicVolume = FPlayerOptionSettings::MaxAudioVolume * 0.95f;
	Save->playerOptionsSettings.EffectsVolume = FPlayerOptionSettings::MaxAudioVolume * 0.8f;

	TArray<uint8> SaveData;
	if (!TestTrue(TEXT("Audio options serialize"), UGameplayStatics::SaveGameToMemory(Save, SaveData)))
	{
		return false;
	}

	const UPSOptionsSave* Restored = Cast<UPSOptionsSave>(UGameplayStatics::LoadGameFromMemory(SaveData));
	if (!TestNotNull(TEXT("Audio options deserialize"), Restored))
	{
		return false;
	}

	TestEqual(TEXT("An explicit mute survives saving"), Restored->playerOptionsSettings.MasterVolume, 0.0f);
	TestEqual(TEXT("Music retains its saved level"), Restored->playerOptionsSettings.MusicVolume, Save->playerOptionsSettings.MusicVolume);
	TestEqual(TEXT("Effects retain their saved level"), Restored->playerOptionsSettings.EffectsVolume, Save->playerOptionsSettings.EffectsVolume);

	if (FParse::Param(FCommandLine::Get(), TEXT("AudioLaunchFixtures")))
	{
		const FString FixtureDirectory = FPaths::ProjectSavedDir() / TEXT("AudioLaunchFixtures");
		IFileManager::Get().MakeDirectory(*FixtureDirectory, true);
		TestTrue(TEXT("Write a muted launch fixture"), FFileHelper::SaveArrayToFile(SaveData, *(FixtureDirectory / TEXT("Muted.sav"))));

		Save->playerOptionsSettings.MasterVolume = FPlayerOptionSettings::MaxAudioVolume * 0.95f;
		Save->playerOptionsSettings.MusicVolume = FPlayerOptionSettings::MaxAudioVolume;
		TestTrue(TEXT("Write a quieter launch fixture"), UGameplayStatics::SaveGameToMemory(Save, SaveData) &&
			FFileHelper::SaveArrayToFile(SaveData, *(FixtureDirectory / TEXT("Quieter.sav"))));
	}
	return true;
}

#endif
