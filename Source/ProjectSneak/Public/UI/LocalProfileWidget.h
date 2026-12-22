#pragma once

#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "Engine/TimerHandle.h"
#include "LocalProfileWidget.generated.h"

class UBorder;
class UFont;
class UInputComponent;
class UTextBlock;
class UTexture2D;

UCLASS()
class ULocalProfileChoiceButton : public UButton
{
	GENERATED_BODY()

public:
	ULocalProfileChoiceButton(const FObjectInitializer& ObjectInitializer);
};

UCLASS()
class PROJECTSNEAK_API ULocalProfileWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	ULocalProfileWidget(const FObjectInitializer& ObjectInitializer);

	void Toggle();
	bool IsPickerOpen() const;

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	UTextBlock* MakeLabel(const FText& Text, UFont* Font, int32 Size);
	void RefreshShortcut();
	void ShowFeedback(const FText& Message);
	void OnProfileSaveCompleted(int32 ProfileIndex, bool bSaved);
	void ClosePicker();
	void ChooseProfile(int32 Index);
	bool CanAddLocalPlayer() const;
	void OpenInput(APlayerController* Owner);
	void HandlePickerKey(FKey Key);
	void SelectRow(int32 Index);

	UFUNCTION() void ChooseFirst();
	UFUNCTION() void ChooseSecond();
	UFUNCTION() void ChooseThird();
	UFUNCTION() void AddLocalPlayer();

	UPROPERTY() TObjectPtr<UFont> HeadingFont;
	UPROPERTY() TObjectPtr<UFont> BodyFont;
	UPROPERTY() TObjectPtr<UTexture2D> BoxTexture;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Shortcut;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Status;
	UPROPERTY(Transient) TObjectPtr<UBorder> Picker;
	UPROPERTY(Transient) TObjectPtr<UButton> JoinButton;
	UPROPERTY(Transient) TArray<TObjectPtr<UButton>> Choices;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> Labels;
	UPROPERTY(Transient) TObjectPtr<UInputComponent> PickerInput;
	int32 SelectedRow = 0;
	FTimerHandle FeedbackTimer;
};

UCLASS()
class PROJECTSNEAK_API ULocalPlayMenuWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	ULocalPlayMenuWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;

private:
	UFUNCTION() void StartLocalPlay();

	UPROPERTY() TObjectPtr<UFont> MenuFont;
	UPROPERTY() TObjectPtr<UTexture2D> BoxTexture;
};
