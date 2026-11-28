#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/PlayerState.h"
#include <PlayerSettingsTypes.h>
#include <PlayerOptionSettings.h>
#include "PSPlayerState.generated.h"

class UCardHolder;

/**
 * 
 */
UCLASS()
class PROJECTSNEAK_API APSPlayerState : public APlayerState
{
	GENERATED_BODY()
	
public:
    DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnReadyStateChanged, bool, isReady);

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(BlueprintReadOnly, Category = "Player State")
    bool bIsReady = false;

    UPROPERTY(BlueprintReadOnly, Category = "Player State")
    FPlayerSetting PlayerSetting;

    UPROPERTY(BlueprintReadOnly, Category = "Player State")
    FPlayerSave PlayerSave;

    UPROPERTY(BlueprintAssignable, Category = "Player State")
    FOnReadyStateChanged OnReadyStateChanged;

    UFUNCTION(BlueprintCallable, Category = "Player State", meta = (Tooltip = "Will Use GetPawn() if null"))
    void RefreshPlayerSetting(APawn* playerPawn = nullptr);

    UFUNCTION(BlueprintCallable, Category = "Player State", meta = (Tooltip = "Will Use GetPawn() if null"))
    void RefreshPlayerSave(APawn* playerPawn = nullptr);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    bool HasSaveData(int playerIndex);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void SavePlayerData(int playerIndex);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void LoadPlayerData(int playerIndex);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void ReloadFromCache(const FPlayerSave& saveData, const FPlayerSetting& settingData);

    UFUNCTION(Reliable, Server, BlueprintCallable, Category = "Player State")
    void UploadReadyState(bool isReady);

    UFUNCTION(Reliable, Server, BlueprintCallable, Category = "Player State")
    void UploadPlayerSetting(const FPlayerSetting& setting);

    void OnSwitchCharacter(EPlayerClass playerClass);
    void ReloadFromSave(const FPlayerSave& saveData, const FPlayerSetting* cachedSetting = nullptr);

    // Seamless travel persistence:
    virtual void CopyProperties(APlayerState* NewPlayerState) override;
    virtual void OverrideWith(APlayerState* OldPlayerState) override;

public:
    UPROPERTY(BlueprintReadOnly, Category = "Player State")
    FPlayerOptionSettings PlayerOptionSettings;

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void SavePlayerOptionSettings(int playerIndex, FPlayerOptionSettings newOptions);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void LoadPlayerOptionSettings(int playerIndex);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void ReloadFromOptionSettings(FPlayerOptionSettings playerOptions);

private:
    struct FPendingPlayerRestore
    {
        FPlayerSave Save;
        TOptional<FPlayerSetting> Settings;
    };

    TOptional<FPendingPlayerRestore> PendingPlayerRestore;
    FTimerHandle RestoreTimerHandle;
    TWeakObjectPtr<UCardHolder> RestoredDeckHolder;
    bool bIsRestoringPlayer = false;
    bool bCanSaveEmptyPreset = false;

    UFUNCTION()
    void SchedulePendingRestore();

    UFUNCTION()
    void HandleRestorePawnSet(APlayerState* Player, APawn* NewPawn, APawn* OldPawn);

    void ApplyPendingRestore();
};
