#pragma once

#include "Blueprint/UserWidget.h"
#include "Types/SlateEnums.h"
#include "SessionSettingsMenu.generated.h"

UCLASS(Abstract)
class PROJECTSNEAK_API USessionSettingsMenu : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;

private:
	void ConfigureLayout();
	void BindDisplayModeSelection();
	void AddCurrentResolution();

	UFUNCTION()
	void OnDisplayModeSelected(FString SelectedItem, ESelectInfo::Type SelectionType);
};
