#pragma once

#include "Blueprint/UserWidget.h"
#include "Engine/EngineBaseTypes.h"
#include "SessionPauseMenu.generated.h"

class UButton;
class UVerticalBox;

UCLASS(Abstract)
class PROJECTSNEAK_API USessionPauseMenu : public UUserWidget
{
	GENERATED_BODY()

public:
	bool Open();
	void GoBack();
	void DismissForRunSummary();

protected:
	virtual void NativeOnInitialized() override;

private:
	UFUNCTION()
	void ShowSettings();
	UFUNCTION()
	void Resume();

	UFUNCTION()
	void EndRun();
	void OnSettingsVisibilityChanged(ESlateVisibility NewVisibility);

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> PauseControls;

	UPROPERTY(Transient)
	TObjectPtr<UUserWidget> SettingsPanel;

	UPROPERTY(Transient)
	TObjectPtr<UButton> ResumeButton;

	UPROPERTY(Transient)
	TObjectPtr<UButton> SettingsButton;

	EMouseCaptureMode PreviousCaptureMode = EMouseCaptureMode::NoCapture;
	EMouseLockMode PreviousLockMode = EMouseLockMode::DoNotLock;
	bool bPreviousHideCursorDuringCapture = false;
};
