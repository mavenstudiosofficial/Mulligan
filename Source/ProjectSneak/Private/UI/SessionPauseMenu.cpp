#include "UI/SessionPauseMenu.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "UObject/Class.h"

#define LOCTEXT_NAMESPACE "SessionPauseMenu"

void USessionPauseMenu::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	PauseControls = Cast<UVerticalBox>(GetWidgetFromName(TEXT("VerticalBox_86")));
	SettingsPanel = Cast<UUserWidget>(GetWidgetFromName(TEXT("WBP_SettingsMenu")));
	ResumeButton = Cast<UButton>(GetWidgetFromName(TEXT("Resume_BTN")));
	if (!PauseControls || !SettingsPanel || !ResumeButton || ResumeButton->GetParent() != PauseControls)
	{
		return;
	}

	SettingsButton = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Settings_BTN"));
	SettingsButton->SetStyle(ResumeButton->GetStyle());
	SettingsButton->SetColorAndOpacity(ResumeButton->GetColorAndOpacity());
	SettingsButton->SetBackgroundColor(ResumeButton->GetBackgroundColor());

	UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("SettingsLabel"));
	Label->SetText(LOCTEXT("SettingsButton", "Settings"));
	if (const UTextBlock* ResumeLabel = Cast<UTextBlock>(ResumeButton->GetContent()))
	{
		Label->SetFont(ResumeLabel->GetFont());
		Label->SetColorAndOpacity(ResumeLabel->GetColorAndOpacity());
	}

	SettingsButton->AddChild(Label, ResumeButton->GetContentSlot());
	PauseControls->InsertChildAt(PauseControls->GetChildIndex(ResumeButton) + 1, SettingsButton, ResumeButton->Slot);

	// The original three rows used separate spacers. Equal row padding also covers the new Settings row.
	const FMargin RowPadding(0.f, 11.f);
	const UButtonSlot* ResumeContentSlot = Cast<UButtonSlot>(ResumeButton->GetContentSlot());
	for (UWidget* Row : PauseControls->GetAllChildren())
	{
		if (Row->IsA<USpacer>())
		{
			PauseControls->RemoveChild(Row);
		}
		else if (UButton* Button = Cast<UButton>(Row))
		{
			CastChecked<UVerticalBoxSlot>(Button->Slot)->SetPadding(RowPadding);
			if (UButtonSlot* ContentSlot = Cast<UButtonSlot>(Button->GetContentSlot()); ContentSlot && ResumeContentSlot)
			{
				ContentSlot->SetPadding(ResumeContentSlot->GetPadding());
			}
		}
	}

	SettingsButton->OnClicked.AddDynamic(this, &USessionPauseMenu::ShowSettings);
	SetIsFocusable(true);
	SettingsPanel->SetVisibility(ESlateVisibility::Collapsed);
	SettingsPanel->OnNativeVisibilityChanged.AddUObject(this, &USessionPauseMenu::OnSettingsVisibilityChanged);
}

bool USessionPauseMenu::Open()
{
	APlayerController* Player = GetOwningPlayer();
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Player || !Viewport || !SettingsButton)
	{
		return false;
	}

	// Place the modal above the gameplay HUD and verify it is attached before handing it input.
	AddToViewport(1000);
	if (!IsInViewport() || !IsVisible())
	{
		RemoveFromParent();
		return false;
	}

	PreviousCaptureMode = Viewport->GetMouseCaptureMode();
	PreviousLockMode = Viewport->GetMouseLockMode();
	bPreviousHideCursorDuringCapture = Viewport->HideCursorDuringCapture();
	// Keep the authored Resume button, with this widget owning its input and lifetime.
	ResumeButton->OnClicked.RemoveAll(this);
	ResumeButton->OnClicked.AddDynamic(this, &USessionPauseMenu::Resume);
	if (const AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
		State && State->IsDungeonRun() && State->IsLocalRunHost(Player))
	{
		if (UButton* MainMenu = Cast<UButton>(GetWidgetFromName(TEXT("MainMenu_BTN"))))
		{
			MainMenu->OnClicked.RemoveAll(this);
			MainMenu->OnClicked.AddDynamic(this, &USessionPauseMenu::EndRun);
			if (UTextBlock* Label = Cast<UTextBlock>(MainMenu->GetContent()))
			{
				Label->SetText(LOCTEXT("EndRunButton", "End Run"));
			}
		}
	}

	FInputModeUIOnly InputMode;
	InputMode.SetWidgetToFocus(ResumeButton->TakeWidget());
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	Player->FlushPressedKeys();
	Player->SetShowMouseCursor(true);
	Player->SetInputMode(InputMode);
	return true;
}

void USessionPauseMenu::GoBack()
{
	if (SettingsPanel->IsVisible())
	{
		SettingsPanel->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	Resume();
}

void USessionPauseMenu::Resume()
{
	APlayerController* Player = GetOwningPlayer();
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	RemoveFromParent();
	if (Player && Viewport)
	{
		Player->SetShowMouseCursor(false);
		Player->SetInputMode(FInputModeGameOnly());
		Viewport->SetMouseCaptureMode(PreviousCaptureMode);
		Viewport->SetMouseLockMode(PreviousLockMode);
		Viewport->SetHideCursorDuringCapture(bPreviousHideCursorDuringCapture);
		Player->FlushPressedKeys();
	}
}

void USessionPauseMenu::DismissForRunSummary()
{
	Resume();
}

void USessionPauseMenu::EndRun()
{
	if (AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>())
	{
		State->RequestRunReturnToLobby(GetOwningPlayer());
	}
}

void USessionPauseMenu::ShowSettings()
{
	// Read the saved values each time so closing without Apply discards pending edits.
	if (UFunction* Refresh = SettingsPanel->FindFunction(TEXT("SetUIValues")); Refresh && Refresh->ParmsSize == 0)
	{
		SettingsPanel->ProcessEvent(Refresh, nullptr);
	}
	SettingsPanel->SetVisibility(ESlateVisibility::Visible);
}

void USessionPauseMenu::OnSettingsVisibilityChanged(ESlateVisibility NewVisibility)
{
	const bool bShowingSettings = NewVisibility != ESlateVisibility::Collapsed && NewVisibility != ESlateVisibility::Hidden;
	PauseControls->SetVisibility(bShowingSettings ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	if (APlayerController* OwningPlayer = GetOwningPlayer())
	{
		if (bShowingSettings)
		{
			SetUserFocus(OwningPlayer);
			if (UWidget* BackButton = SettingsPanel->GetWidgetFromName(TEXT("BackButton")))
			{
				BackButton->SetUserFocus(OwningPlayer);
			}
		}
		else
		{
			SettingsButton->SetUserFocus(OwningPlayer);
		}
	}
}

#undef LOCTEXT_NAMESPACE
