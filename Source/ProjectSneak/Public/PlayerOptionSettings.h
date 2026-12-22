// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "GenericPlatform/GenericWindow.h"
#include "PlayerOptionSettings.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct PROJECTSNEAK_API FPlayerOptionSettings
{
	GENERATED_BODY()

public:
	static constexpr float MaxAudioVolume = 1.0f;
	static constexpr float MouseSensitivityScale = 1.0f / 6.25f;
	// A new profile starts at a 1.0 gameplay look multiplier.
	static constexpr float DefaultMouseSensitivity = 39.0625f;

	void SanitizeAudioVolumes();
	bool ApplyAudioVolumes() const;
	float GetMouseSensitivitySliderValue() const;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Options")
    FIntPoint ScreenResolution = FIntPoint::ZeroValue;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Options")
    TEnumAsByte<EWindowMode::Type> WindowMode = EWindowMode::Fullscreen;

    // Older saves omit this field when it matches the serialized default.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Options")
    float MouseSensitivity = 6.25f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Options")
    float MasterVolume = MaxAudioVolume;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Options")
    float MusicVolume = MaxAudioVolume;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Options")
    float EffectsVolume = MaxAudioVolume;
};

UCLASS()
class PROJECTSNEAK_API UPSOptionsSave : public USaveGame 
{
    GENERATED_BODY()

public:
    static FPlayerOptionSettings LoadOptions(int32 PlayerIndex);
    static bool SaveOptions(int32 PlayerIndex, const FPlayerOptionSettings& Options);

    UPROPERTY(BlueprintReadWrite, Category = "PlayerSave")
    FPlayerOptionSettings playerOptionsSettings;
};
