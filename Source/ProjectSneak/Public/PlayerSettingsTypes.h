#pragma once

#include "CoreMinimal.h"
#include "PlayerSettingsTypes.generated.h"

UENUM(BlueprintType)
enum class EPlayerClass : uint8
{
    Default        UMETA(DisplayName="Strange"),
    Scout       UMETA(DisplayName="Strength"),
    Hacker      UMETA(DisplayName="Sneak"),
    Enforcer    UMETA(DisplayName="Support"),
};

USTRUCT(BlueprintType)
struct PROJECTSNEAK_API FCharacterSave
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Character Save")
    int32 xp = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Character Save")
    TArray<FGuid> deckPreset;

    // Older saves can have an empty preset even though the player never configured one.
    UPROPERTY()
    bool bHasDeckPreset = false;
};

// The data saved in local
USTRUCT(BlueprintType)
struct PROJECTSNEAK_API FPlayerSave
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Player Save")
    EPlayerClass selectedCharacter = EPlayerClass::Default;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Save")
    int32 coins = 0;
    
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Save")
    int32 gems = 0;

    // Saved with the balance so reconnecting to a settled run cannot pay it twice.
    UPROPERTY()
    TArray<FGuid> SettledRunIds;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Save")
    TMap<FGuid, int> cardInventory;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Player Save")
    TMap<EPlayerClass, FCharacterSave> characterSet;
};

// The data saved on server, temp use for level traveling
USTRUCT(BlueprintType)
struct PROJECTSNEAK_API FPlayerSetting
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Save")
    EPlayerClass character = EPlayerClass::Default;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Save")
    TArray<FGuid> deck;

    UPROPERTY()
    bool bIsRunDeck = false;
};
