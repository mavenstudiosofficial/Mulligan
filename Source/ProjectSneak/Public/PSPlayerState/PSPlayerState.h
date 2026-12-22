#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/PlayerState.h"
#include <PlayerSettingsTypes.h>
#include <PlayerOptionSettings.h>
#include "PSPlayerState.generated.h"

class UCardHolder;
class UDamageVignette;
class ULocalProfileSubsystem;
class AProjectSneakCharacter;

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
    virtual void ClientInitialize(AController* Controller) override;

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

    /** Key for this player's in-memory travel snapshot. Empty until an identity is available. */
    UFUNCTION(BlueprintPure, Category = "Player State")
    FString GetTravelCacheKey() const;

    bool CanSwitchLocalProfile() const;
    int32 GetActiveLocalProfile() const;
    bool HasLocalProfile(int32 ProfileIndex) const;
    bool SwitchLocalProfile(int32 ProfileIndex);
    static constexpr int32 LocalProfileCount = 3;

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void ReloadFromCache(const FPlayerSave& saveData, const FPlayerSetting& settingData);

    UFUNCTION(Reliable, Server, BlueprintCallable, Category = "Player State")
    void UploadReadyState(bool isReady);

    UFUNCTION(Reliable, Server, BlueprintCallable, Category = "Player State")
    void UploadPlayerSetting(const FPlayerSetting& setting);

    void OnSwitchCharacter(AProjectSneakCharacter& Player, EPlayerClass PlayerClass);
    void ReloadFromSave(const FPlayerSave& saveData, const FPlayerSetting* cachedSetting = nullptr,
        bool bDeckOnly = false);
    void RestoreOwningClientDeck();
    void CacheOwningClientDeckBeforeTravel();
    void SetSettledRunWallet(FGuid RunId, int32 Bank, int32 CoinShare, int32 GemShare);
    bool IsShopWalletReady() const;
    void ApplyShopWallet(int32 Coins, int32 Gems);
    int32 GetLocalBankOr(int32 Fallback) const;
    void NotifyDamageFeedback();

    UFUNCTION(Server, Reliable)
    void ServerRegisterMigrationPort(int32 Port);
    int32 MigrationListenPort = 0;

    UFUNCTION(Client, Reliable)
    void ClientBindRunCards(FGuid RunId, bool bRejoining, int32 Keys, bool bRewardEligible);

    UFUNCTION(Client, Reliable)
    void ClientShowMoonBellObjective(bool bCollected);

    // Seamless travel persistence:
    virtual void CopyProperties(APlayerState* NewPlayerState) override;
    virtual void OverrideWith(APlayerState* OldPlayerState) override;

public:
    UPROPERTY(BlueprintReadOnly, Category = "Player State")
    FPlayerOptionSettings PlayerOptionSettings;

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void SavePlayerOptionSettings(int playerIndex, FPlayerOptionSettings newOptions);

    void ApplyLocalDisplaySettings(EWindowMode::Type WindowMode, FIntPoint ScreenResolution = FIntPoint::ZeroValue);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void LoadPlayerOptionSettings(int playerIndex);

    UFUNCTION(BlueprintCallable, Category = "Player State")
    void ReloadFromOptionSettings(FPlayerOptionSettings playerOptions);

private:
    FGuid ActiveCardRun;
    FTimerHandle CardSnapshotTimer;
    bool bRestoreRunCards = false;
    int32 RestoredKeyCount = 0;
    void UpdateRunCards();

    UFUNCTION(Client, Unreliable)
    void ClientShowDamageFeedback();

    void ClearDamageFeedback();

    UPROPERTY(Transient)
    TObjectPtr<UDamageVignette> DamageVignette;

    UFUNCTION(Client, Reliable)
    void ClientSetSettledRunWallet(FGuid RunId, int32 CoinShare, int32 GemShare);

    UFUNCTION(Server, Reliable)
    void ServerOpenLobbyWallet(int32 Coins, int32 Gems);

    bool bLobbyWalletOpened = false;
    bool bLocalWalletResolved = false;
    bool bLocalDungeonWallet = false;
    bool bWalletSettled = false;
    bool ReadLocalProfile(FPlayerSave& OutSave);
    void WriteLocalProfile(const FPlayerSave& Save);
    void ApplyRunShare(FGuid RunId, int32 CoinShare, int32 GemShare);

    struct FPendingPlayerRestore
    {
        FPlayerSave Save;
        TOptional<FPlayerSetting> Settings;
        bool bDeckOnly = false;
    };

    TOptional<FPendingPlayerRestore> PendingPlayerRestore;
    FTimerHandle RestoreTimerHandle;
    TWeakObjectPtr<UCardHolder> RestoredDeckHolder;
    bool bIsRestoringPlayer = false;
    bool bCanSaveEmptyPreset = false;

    ULocalProfileSubsystem* GetLocalProfiles() const;
    bool CanSavePlayerData() const;
    bool TryRestoreLocalProgress();
    void CacheLocalProgress() const;
    void RefreshHubDeckPreset(const AProjectSneakCharacter& Player, const UCardHolder& CardHolder);

    UFUNCTION()
    void SchedulePendingRestore();

    UFUNCTION()
    void HandleRestorePawnSet(APlayerState* Player, APawn* NewPawn, APawn* OldPawn);

    void ApplyPendingRestore();
};
