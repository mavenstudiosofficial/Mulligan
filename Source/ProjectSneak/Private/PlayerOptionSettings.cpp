// Fill out your copyright notice in the Description page of Project Settings.


#include "PlayerOptionSettings.h"

#include "AkAudioDevice.h"
#include "GameFramework/GameUserSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSAudioSettings, Log, All);

namespace
{
	const FString OptionsSlotName(TEXT("save01"));
	constexpr float WwiseVolumeScale = 100.0f;

	float SanitizeVolume(float Value, float DefaultVolume)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, FPlayerOptionSettings::MaxAudioVolume) : DefaultVolume;
	}
}

void FPlayerOptionSettings::SanitizeAudioVolumes()
{
	const FPlayerOptionSettings Defaults;
	MasterVolume = SanitizeVolume(MasterVolume, Defaults.MasterVolume);
	MusicVolume = SanitizeVolume(MusicVolume, Defaults.MusicVolume);
	EffectsVolume = SanitizeVolume(EffectsVolume, Defaults.EffectsVolume);
}

float FPlayerOptionSettings::GetMouseSensitivitySliderValue() const
{
	const float SavedSensitivity = FMath::IsFinite(MouseSensitivity) ? MouseSensitivity : DefaultMouseSensitivity;
	return SavedSensitivity * MouseSensitivityScale;
}

bool FPlayerOptionSettings::ApplyAudioVolumes() const
{
	if (IsRunningDedicatedServer() || IsRunningCommandlet() || FApp::IsBenchmarking() || FParse::Param(FCommandLine::Get(), TEXT("nosound")))
	{
		return false;
	}

	FAkAudioDevice* AudioDevice = FAkAudioDevice::Get();
	if (!AudioDevice || !FAkAudioDevice::IsInitialized())
	{
		return false;
	}

	FPlayerOptionSettings Options = *this;
	Options.SanitizeAudioVolumes();
	const float Master = Options.MasterVolume * WwiseVolumeScale;
	const float Music = Options.MusicVolume * WwiseVolumeScale;
	const float Effects = Options.EffectsVolume * WwiseVolumeScale;
	const AKRESULT MasterResult = AudioDevice->SetRTPCValue(TEXT("MasterVolume"), Master, 0, nullptr);
	const AKRESULT MusicResult = AudioDevice->SetRTPCValue(TEXT("MusicVolume"), Music, 0, nullptr);
	const AKRESULT EffectsResult = AudioDevice->SetRTPCValue(TEXT("SFXVolume"), Effects, 0, nullptr);
	if (MasterResult != AK_Success || MusicResult != AK_Success || EffectsResult != AK_Success)
	{
		UE_LOG(LogPSAudioSettings, Warning, TEXT("Wwise rejected audio volume settings (Master=%d, Music=%d, Effects=%d)"),
			MasterResult, MusicResult, EffectsResult);
		return false;
	}

	UE_LOG(LogPSAudioSettings, Log, TEXT("Applied Wwise audio volume settings (Master=%.2f, Music=%.2f, Effects=%.2f)"),
		Master, Music, Effects);
	return true;
}

FPlayerOptionSettings UPSOptionsSave::LoadOptions(int32 PlayerIndex)
{
	FPlayerOptionSettings Options;
	Options.MouseSensitivity = FPlayerOptionSettings::DefaultMouseSensitivity;
	if (UGameplayStatics::DoesSaveGameExist(OptionsSlotName, PlayerIndex))
	{
		if (const UPSOptionsSave* Save = Cast<UPSOptionsSave>(UGameplayStatics::LoadGameFromSlot(OptionsSlotName, PlayerIndex)))
		{
			Options = Save->playerOptionsSettings;
			Options.SanitizeAudioVolumes();
		}
	}
	// Window settings are machine-wide. Read them from Unreal's display config even
	// when a player save holds an older value (for example after Alt+Enter).
	if (const UGameUserSettings* DisplaySettings = UGameUserSettings::GetGameUserSettings())
	{
		const FIntPoint Resolution = DisplaySettings->GetScreenResolution();
		if (Resolution.X > 0 && Resolution.Y > 0)
		{
			Options.ScreenResolution = Resolution;
		}
		Options.WindowMode = DisplaySettings->GetFullscreenMode();
	}
	return Options;
}

bool UPSOptionsSave::SaveOptions(int32 PlayerIndex, const FPlayerOptionSettings& Options)
{
	UPSOptionsSave* Save = Cast<UPSOptionsSave>(UGameplayStatics::CreateSaveGameObject(StaticClass()));
	if (!Save)
	{
		return false;
	}
	Save->playerOptionsSettings = Options;
	Save->playerOptionsSettings.SanitizeAudioVolumes();
	if (!UGameplayStatics::SaveGameToSlot(Save, OptionsSlotName, PlayerIndex))
	{
		UE_LOG(LogPSAudioSettings, Warning, TEXT("Could not write player options to slot %s"), *OptionsSlotName);
		return false;
	}
	return true;
}
