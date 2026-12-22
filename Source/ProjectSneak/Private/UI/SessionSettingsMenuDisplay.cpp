#include "UI/SessionSettingsMenu.h"

#include "Components/ComboBoxString.h"
#include "Containers/Ticker.h"
#include "PSPlayerState/PSPlayerState.h"

void USessionSettingsMenu::BindDisplayModeSelection()
{
	if (UComboBoxString* ModeCombo = Cast<UComboBoxString>(GetWidgetFromName(TEXT("WindowedModeCombo"))))
	{
		ModeCombo->OnSelectionChanged.AddUniqueDynamic(this, &USessionSettingsMenu::OnDisplayModeSelected);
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
