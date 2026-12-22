// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UI/UIPanel.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Data/PSAssetManager.h"
#include "UI/UIPanelSheet.h"

#include "UIManager.generated.h"

class FSessionBackInput;
class FSlateApplication;
class SWidget;
class UGameViewportClient;
class UImage;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USessionPauseMenu;
struct FKey;

USTRUCT()
struct FPanelFullscreen
{
	GENERATED_BODY()

public:

	FGuid PanelId;

	bool i_isFullscreen;
};

/**
 *
 */
UCLASS(Blueprintable, BlueprintType)
class PROJECTSNEAK_API UUIManager : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UUIManager();

	UPROPERTY(EditDefaultsOnly, Category = "UI")
	TMap<FGuid, TSubclassOf<class UUIPanel>> PanelClasses;

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	TArray<UUIPanel*> OpenPanels(FGuid i_PanelId, bool i_isFullscreen, bool i_Async = true);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	UUIPanel* OpenFullscreenPanel(FGuid PanelId, APlayerController* OwningPlayer);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	UUIPanel* OpenPanel(FGuid i_PanelId, APlayerController* player, bool i_Async = true);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	UUIPanel* OpenSharedPanel(FGuid i_PanelId, bool i_Async = true);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	void ClosePanel(UUIPanel* i_Panel);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	bool HasPanel(FGuid i_PanelId, APlayerController* player);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	UUIPanel* GetPanel(FGuid i_PanelId, APlayerController* player);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	void HidePanel(UUIPanel* i_UIPanel);

	UFUNCTION(BlueprintCallable, Category = "UIManager")
	void ShowPanel(FGuid i_PanelId, APlayerController* player);

	void DismissGameplayOverlayForRunSummary(APlayerController& Player);

protected:
	virtual void Initialize(FSubsystemCollectionBase& i_Collection) override;
	virtual void Deinitialize() override;

private:
	friend class FSessionBackInput;

	const FGuid PRELOAD_PANEL_ID = FGuid("5F5A93A040E017B4881C7E92541B3AB8");
	AssetRef<UUIPanelSheet> sheetRef = AssetRef<UUIPanelSheet>();

	UPROPERTY()
	TArray<UUIPanel*> m_sortedPanels;

	UPROPERTY()
	TMap<int32, FPanelFullscreen> m_panelsToLoad;
	int m_currentPanelOrder = 0;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> DeckCursorMaterials;

	UPROPERTY(Transient)
	TObjectPtr<UImage> DeckCursorImage;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DeckCursorMaterial;

	TWeakObjectPtr<UUIPanel> DeckCursorPanel;
	bool bDeckCursorInteracting = false;
	TWeakObjectPtr<UGameViewportClient> DeckCursorViewport;
	TSharedPtr<SWidget> PreviousCustomCursor;
	TSharedPtr<SWidget> DeckCursorWidget;
	UPROPERTY()
	TSoftClassPtr<USessionPauseMenu> SessionPauseClass;
	TWeakObjectPtr<USessionPauseMenu> ActiveSessionPause;
	TSharedPtr<FSessionBackInput> BackInput;

	void ActivateDeckBuilder(UUIPanel& Panel);
	void UpdateDeckCursorHover(FSlateApplication& Slate);
	bool HandleSessionBack(FSlateApplication& Slate, int32 UserIndex, const FKey& Key);
	bool CloseDeckBuilderForUser(FSlateApplication& Slate, int32 UserIndex, bool bKeyboard);

	void OnPreloadPanelLoaded(FGuid guid);

	void OnOpenUIPanel(/*Blackboard Blackboard*/);

	void OnCloseUIPanel(/*Blackboard Blackboard*/);

	UUIPanel* CreatePanel(FGuid PanelId, APlayerController* Player, EUIPanelScope Scope);

	void RefreshPanels();
};
