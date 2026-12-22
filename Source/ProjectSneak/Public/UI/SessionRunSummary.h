#pragma once

#include "Blueprint/UserWidget.h"
#include "Engine/EngineBaseTypes.h"
#include "SessionRunSummary.generated.h"

class UButton;
class UGameViewportClient;
class AProjectSneakGameStateBase;

UCLASS(Abstract)
class PROJECTSNEAK_API USessionRunSummary : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	UFUNCTION()
	void ContinueToLobby();

	void UpdateRunTitle();
	void SetReturningMessage();
	void OnPreClientTravel(const FString& PendingURL, ETravelType TravelType, bool bIsSeamlessTravel);
	void RestoreGameInput();

	UPROPERTY(Transient)
	TObjectPtr<UButton> ContinueButton;

	TWeakObjectPtr<AProjectSneakGameStateBase> ObservedRunState;
	TWeakObjectPtr<UGameViewportClient> CapturedViewport;
	FDelegateHandle PreClientTravelHandle;
	EMouseCaptureMode PreviousCaptureMode = EMouseCaptureMode::NoCapture;
	EMouseLockMode PreviousLockMode = EMouseLockMode::DoNotLock;
	bool bPreviousHideCursorDuringCapture = false;
};
