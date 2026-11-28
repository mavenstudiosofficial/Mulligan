#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING && !UE_BUILD_TEST

#include "AkAudioDevice.h"
#include "AkAudioEvent.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Platforms/AkUEPlatform.h"
#include "Wwise/API/WwiseSoundEngineAPI.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSAudioLaunchDiagnostics, Log, All);

namespace
{
	IWwiseSoundEngineAPI* GetInitializedLaunchSoundEngine()
	{
		if (FAkAudioDevice::IsInitialized())
		{
			if (IWwiseSoundEngineAPI* SoundEngine = IWwiseSoundEngineAPI::Get())
			{
				return SoundEngine;
			}
		}
		UE_LOG(LogPSAudioLaunchDiagnostics, Warning, TEXT("Wwise sound engine is unavailable"));
		return nullptr;
	}

	void InspectAudioLaunch()
	{
		IWwiseSoundEngineAPI* SoundEngine = GetInitializedLaunchSoundEngine();
		FAkAudioDevice* AudioDevice = SoundEngine ? FAkAudioDevice::Get() : nullptr;
		if (!AudioDevice || !SoundEngine->Query)
		{
			return;
		}

		for (const TCHAR* Parameter : {TEXT("MasterVolume"), TEXT("MusicVolume"), TEXT("SFXVolume")})
		{
			AK::SoundEngine::Query::RTPCValue_type Scope = AK::SoundEngine::Query::RTPCValue_Global;
			AkRtpcValue Value = 0.0f;
			const AKRESULT Result = AudioDevice->GetRTPCValue(Parameter, AK_INVALID_GAME_OBJECT, AK_INVALID_PLAYING_ID, Value, Scope);
			UE_LOG(LogPSAudioLaunchDiagnostics, Display, TEXT("RTPC %s=%.2f (result=%d scope=%d)"), Parameter, Value, Result, Scope);
		}

		AkStateID LevelState = AK_INVALID_UNIQUE_ID;
		const AKRESULT StateResult = SoundEngine->Query->GetState("Levels", LevelState);
		const bool bMenuState = StateResult == AK_Success && LevelState == SoundEngine->GetIDFromString("Menu");
		UE_LOG(LogPSAudioLaunchDiagnostics, Display, TEXT("Levels state=%u menu=%d (result=%d)"), LevelState, bMenuState, StateResult);

		const AkUniqueID PlayMusicEventID = SoundEngine->GetIDFromString("PlayMusic");
		IWwiseSoundEngineAPI::IQuery::FAkGameObjectsList ActiveGameObjects;
		const AKRESULT ObjectsResult = SoundEngine->Query->GetActiveGameObjects(ActiveGameObjects);
		TArray<AkPlayingID> MusicPlayingIDs;
		for (const AkGameObjectID GameObject : ActiveGameObjects)
		{
			AkUInt32 Count = 0;
			if (SoundEngine->Query->GetPlayingIDsFromGameObject(GameObject, Count, nullptr) != AK_Success || Count == 0)
			{
				continue;
			}
			TArray<AkPlayingID> PlayingIDs;
			PlayingIDs.SetNumUninitialized(Count);
			if (SoundEngine->Query->GetPlayingIDsFromGameObject(GameObject, Count, PlayingIDs.GetData()) != AK_Success)
			{
				continue;
			}
			PlayingIDs.SetNum(FMath::Min(static_cast<int32>(Count), PlayingIDs.Num()), EAllowShrinking::No);
			for (const AkPlayingID PlayingID : PlayingIDs)
			{
				if (SoundEngine->Query->GetEventIDFromPlayingID(PlayingID) == PlayMusicEventID)
				{
					MusicPlayingIDs.AddUnique(PlayingID);
				}
			}
		}
		MusicPlayingIDs.Sort();
		const FString IDs = FString::JoinBy(MusicPlayingIDs, TEXT(","), [](AkPlayingID ID) { return LexToString(ID); });
		UE_LOG(LogPSAudioLaunchDiagnostics, Display, TEXT("PlayMusic count=%d IDs=[%s] tracked=%d activeObjects=%d (result=%d)"),
			MusicPlayingIDs.Num(), *IDs, AudioDevice->IsEventIDActive(PlayMusicEventID), ActiveGameObjects.Num(), ObjectsResult);
	}

	void StartAudioLaunchCapture()
	{
		if (IWwiseSoundEngineAPI* SoundEngine = GetInitializedLaunchSoundEngine())
		{
			const FString CaptureDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Wwise"));
			const FString CapturePath = FPaths::CreateTempFilename(*CaptureDirectory, TEXT("WwiseLaunch-"), TEXT(".wav"));
			// The Wwise file hook adds the Saved/Wwise directory to the file name.
			const FString CaptureFileName = FPaths::GetCleanFilename(CapturePath);
			const AKRESULT Result = SoundEngine->StartOutputCapture(TCHAR_TO_AK(*CaptureFileName));
			UE_LOG(LogPSAudioLaunchDiagnostics, Display, TEXT("Wwise capture start result=%d path=%s"), Result, *CapturePath);
		}
	}

	void StopAudioLaunchCapture()
	{
		if (IWwiseSoundEngineAPI* SoundEngine = GetInitializedLaunchSoundEngine())
		{
			UE_LOG(LogPSAudioLaunchDiagnostics, Display, TEXT("Wwise capture stop result=%d"), SoundEngine->StopOutputCapture());
		}
	}

	void PlayAudioLaunchTestClick()
	{
		UAkAudioEvent* Click = LoadObject<UAkAudioEvent>(nullptr, TEXT("/Game/WwiseAudio/Events/Default_Work_Unit/Play_UI_CLICK.Play_UI_CLICK"));
		if (!Click)
		{
			UE_LOG(LogPSAudioLaunchDiagnostics, Warning, TEXT("Could not load Play_UI_CLICK for the audio launch test"));
			return;
		}
		Click->LoadData();
		const int32 PlayingID = Click->PostOnActor(nullptr, FOnAkPostEventCallback{}, 0, false);
		UE_LOG(LogPSAudioLaunchDiagnostics, Display, TEXT("Play_UI_CLICK playing ID=%d"), PlayingID);
	}

	FAutoConsoleCommand InspectAudioLaunchCommand(TEXT("MulliganKeep.Audio.InspectLaunch"),
		TEXT("Show the global Wwise volume levels, menu state and active music playing IDs."), FConsoleCommandDelegate::CreateStatic(InspectAudioLaunch));
	FAutoConsoleCommand StartAudioLaunchCaptureCommand(TEXT("MulliganKeep.Audio.CaptureStart"),
		TEXT("Record Wwise output to a WAV in the current project's Saved/Wwise directory."), FConsoleCommandDelegate::CreateStatic(StartAudioLaunchCapture));
	FAutoConsoleCommand StopAudioLaunchCaptureCommand(TEXT("MulliganKeep.Audio.CaptureStop"),
		TEXT("Finish recording Wwise output."), FConsoleCommandDelegate::CreateStatic(StopAudioLaunchCapture));
	FAutoConsoleCommand PlayAudioLaunchTestClickCommand(TEXT("MulliganKeep.Audio.TestUIClick"),
		TEXT("Play the game's Wwise UI click for an audio output check."), FConsoleCommandDelegate::CreateStatic(PlayAudioLaunchTestClick));
}

#endif
