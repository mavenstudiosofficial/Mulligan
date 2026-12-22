#include "UI/SessionSettingsMenu.h"

#include "Components/ComboBoxString.h"
#include "Containers/Ticker.h"
#include "GameFramework/GameUserSettings.h"
#include "PSPlayerState/PSPlayerState.h"

void USessionSettingsMenu::BindDisplayModeSelection()
{
	if (UComboBoxString* ModeCombo = Cast<UComboBoxString>(GetWidgetFromName(TEXT("WindowedModeCombo"))))
	{
		ModeCombo->OnSelectionChanged.AddUniqueDynamic(this, &USessionSettingsMenu::OnDisplayModeSelected);
	}
}

void USessionSettingsMenu::AddCurrentResolution()
{
	// The menu lists four common sizes. Without this, any other screen shows an empty box.
	UComboBoxString* Combo = Cast<UComboBoxString>(GetWidgetFromName(TEXT("ResolutionCombo")));
	const UGameUserSettings* Display = UGameUserSettings::GetGameUserSettings();
	if (Combo && Display)
	{
		const FIntPoint Size = Display->GetScreenResolution();
		const FString Option = FString::Printf(TEXT("%dx%d"), Size.X, Size.Y);
		if (Size.X > 0 && Size.Y > 0 && Combo->FindOptionIndex(Option) == INDEX_NONE)
		{
			Combo->AddOption(Option);
		}
	}
}

void USessionSettingsMenu::OnDisplayModeSelected(FString SelectedItem, ESelectInfo::Type SelectionType)
{
	const UComboBoxString* ModeCombo = Cast<UComboBoxString>(GetWidgetFromName(TEXT("WindowedModeCombo")));
	APSPlayerState* PlayerState = GetOwningPlayerState<APSPlayerState>();
	if (!ModeCombo || !PlayerState || (SelectionType == ESelectInfo::Direct && !ModeCombo->IsOpen()))
	{
		return;
	}

	// The existing combo and its settings refresh use EWindowMode order.
	const int32 SelectedIndex = ModeCombo->FindOptionIndex(SelectedItem);
	if (SelectedIndex < EWindowMode::Fullscreen || SelectedIndex > EWindowMode::Windowed)
	{
		return;
	}

	const EWindowMode::Type WindowMode = static_cast<EWindowMode::Type>(SelectedIndex);
	// Let Slate close its popup before a window resize. The core ticker also runs when paused.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(PlayerState, [PlayerState, WindowMode](float)
	{
		PlayerState->ApplyLocalDisplaySettings(WindowMode);
		return false;
	}));
}
