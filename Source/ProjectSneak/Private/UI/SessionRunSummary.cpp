#include "UI/SessionRunSummary.h"

#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "PSGameState/ProjectSneakGameStateBase.h"

#define LOCTEXT_NAMESPACE "SessionRunSummary"

void USessionRunSummary::NativeConstruct()
{
	Super::NativeConstruct();

	APlayerController* Player = GetOwningPlayer();
	AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (!Player || !State)
	{
		return;
	}

	// The owning-controller results RPC and the game-state reason replicate separately.
	// Listen for the reason because the paused world doesn't reliably tick this widget.
	ObservedRunState = State;
	State->OnRunEndReasonChanged.AddUObject(this, &ThisClass::UpdateRunTitle);
	State->PrepareLocalRunSummary(*Player);
	UpdateRunTitle();
	const bool bCanContinue = State->IsLocalRunHost(Player);
	ContinueButton = Cast<UButton>(GetWidgetFromName(TEXT("BTN_Continue")));
	if (ContinueButton)
	{
		ContinueButton->OnClicked.RemoveAll(this);
		ContinueButton->OnClicked.AddDynamic(this, &ThisClass::ContinueToLobby);
		if (!bCanContinue)
		{
			SetReturningMessage();
		}
	}

	if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		CapturedViewport = Viewport;
		PreviousCaptureMode = Viewport->GetMouseCaptureMode();
		PreviousLockMode = Viewport->GetMouseLockMode();
		bPreviousHideCursorDuringCapture = Viewport->HideCursorDuringCapture();
	}
	if (UGameInstance* Instance = GetGameInstance(); Instance && !PreClientTravelHandle.IsValid())
	{
		PreClientTravelHandle = Instance->OnNotifyPreClientTravel().AddUObject(this, &ThisClass::OnPreClientTravel);
	}

	SetIsFocusable(true);
	FInputModeUIOnly InputMode;
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetWidgetToFocus(bCanContinue && ContinueButton ? ContinueButton->TakeWidget() : TakeWidget());
	Player->FlushPressedKeys();
	Player->SetShowMouseCursor(true);
	Player->SetInputMode(InputMode);
}

void USessionRunSummary::UpdateRunTitle()
{
	const AProjectSneakGameStateBase* State = ObservedRunState.Get();
	UTextBlock* Title = Cast<UTextBlock>(GetWidgetFromName(TEXT("TXT_RunState")));
	if (!State || !Title)
	{
		return;
	}

	switch (State->RunEndReason)
	{
		case EProjectSneakRunEndReason::Extraction:
			Title->SetText(LOCTEXT("Extraction", "Extracted"));
			break;
		case EProjectSneakRunEndReason::PartyWipe:
			Title->SetText(LOCTEXT("PartyWipe", "Party Defeated"));
			break;
		case EProjectSneakRunEndReason::ReturnToLobby:
			Title->SetText(LOCTEXT("ReturnToLobby", "Run Ended"));
			break;
		default:
			Title->SetText(LOCTEXT("RunComplete", "Run Complete"));
			break;
	}
}

void USessionRunSummary::ContinueToLobby()
{
	if (AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
		State && State->RequestRunReturnToLobby(GetOwningPlayer()))
	{
		SetReturningMessage();
	}
}

void USessionRunSummary::SetReturningMessage()
{
	if (ContinueButton)
	{
		ContinueButton->SetIsEnabled(false);
		if (UTextBlock* Label = Cast<UTextBlock>(ContinueButton->GetContent()))
		{
			Label->SetText(LOCTEXT("Returning", "Lobby Soon"));
		}
	}
}

void USessionRunSummary::OnPreClientTravel(const FString& /*PendingURL*/, ETravelType /*TravelType*/, bool /*bIsSeamlessTravel*/)
{
	SetReturningMessage();
	RestoreGameInput();
}

void USessionRunSummary::RestoreGameInput()
{
	UGameViewportClient* Viewport = CapturedViewport.Get();
	APlayerController* Player = GetOwningPlayer();
	if (Viewport && Player)
	{
		Player->SetShowMouseCursor(false);
		Player->SetInputMode(FInputModeGameOnly());
		Viewport->SetMouseCaptureMode(PreviousCaptureMode);
		Viewport->SetMouseLockMode(PreviousLockMode);
		Viewport->SetHideCursorDuringCapture(bPreviousHideCursorDuringCapture);
		Player->FlushPressedKeys();
	}
	CapturedViewport.Reset();
}

void USessionRunSummary::NativeDestruct()
{
	if (AProjectSneakGameStateBase* State = ObservedRunState.Get())
	{
		State->OnRunEndReasonChanged.RemoveAll(this);
	}
	ObservedRunState.Reset();

	if (UGameInstance* Instance = GetGameInstance())
	{
		Instance->OnNotifyPreClientTravel().Remove(PreClientTravelHandle);
	}
	PreClientTravelHandle.Reset();
	RestoreGameInput();
	Super::NativeDestruct();
}

#undef LOCTEXT_NAMESPACE
