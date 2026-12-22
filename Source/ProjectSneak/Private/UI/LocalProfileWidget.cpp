#include "UI/LocalProfileWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/InputComponent.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Data/LocalProfileSubsystem.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "PSPlayerState/PSPlayerState.h"
#include "PSGameInstance/PSGameInstance_AdvSessions.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "MulliganLocalProfiles"

namespace
{
FButtonStyle MakeMenuButtonStyle(UTexture2D* Texture)
{
	FButtonStyle Style = GetDefault<UButton>()->GetStyle();
	if (Texture)
	{
		FSlateBrush Brush;
		Brush.SetResourceObject(Texture);
		Brush.DrawAs = ESlateBrushDrawType::Box;
		Brush.Margin = FMargin(0.12f);
		Brush.TintColor = FSlateColor(FLinearColor(0.32f, 0.24f, 0.19f));
		Style.SetNormal(Brush);
		Brush.TintColor = FSlateColor(FLinearColor(0.53f, 0.39f, 0.22f));
		Style.SetHovered(Brush);
		Brush.TintColor = FSlateColor(FLinearColor(0.22f, 0.17f, 0.13f));
		Style.SetPressed(Brush);
	}
	return Style;
}
}

ULocalProfileChoiceButton::ULocalProfileChoiceButton(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The game viewport remaps couch controllers before the owning player's input stack.
	InitIsFocusable(false);
}

ULocalProfileWidget::ULocalProfileWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	static ConstructorHelpers::FObjectFinder<UFont> Heading(TEXT("/Game/Art/UI/Fonts/Piedra-Regular_Font.Piedra-Regular_Font"));
	static ConstructorHelpers::FObjectFinder<UFont> Body(TEXT("/Game/Art/UI/Fonts/Deprecated/Oswald-VariableFont_wght_Font.Oswald-VariableFont_wght_Font"));
	static ConstructorHelpers::FObjectFinder<UTexture2D> Box(TEXT("/Game/Art/UI/Settings/Long_Blank_Box__1_.Long_Blank_Box__1_"));
	HeadingFont = Heading.Object;
	BodyFont = Body.Object;
	BoxTexture = Box.Object;
}

UTextBlock* ULocalProfileWidget::MakeLabel(const FText& Text, UFont* Font, int32 Size)
{
	UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>();
	FSlateFontInfo FontInfo = Label->GetFont();
	if (Font)
	{
		FontInfo.FontObject = Font;
		FontInfo.TypefaceFontName = NAME_None;
	}
	FontInfo.Size = Size;
	Label->SetFont(FontInfo);
	Label->SetText(Text);
	Label->SetColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.91f, 0.71f)));
	Label->SetShadowColorAndOpacity(FLinearColor::Black);
	Label->SetShadowOffset(FVector2D(1.0f, 1.0f));
	return Label;
}

void ULocalProfileWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>();
	Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	WidgetTree->RootWidget = Root;

	Shortcut = MakeLabel(LOCTEXT("Shortcut", "F8 / R3   Profiles"), BodyFont, 14);
	Shortcut->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlaySlot* HintSlot = Root->AddChildToOverlay(Shortcut);
	HintSlot->SetHorizontalAlignment(HAlign_Right);
	HintSlot->SetVerticalAlignment(VAlign_Top);
	HintSlot->SetPadding(FMargin(14.0f, 8.0f));

	Picker = WidgetTree->ConstructWidget<UBorder>();
	Picker->SetBrushColor(FLinearColor(0.012f, 0.009f, 0.018f, 0.82f));
	Picker->SetHorizontalAlignment(HAlign_Center);
	Picker->SetVerticalAlignment(VAlign_Center);
	UOverlaySlot* PickerSlot = Root->AddChildToOverlay(Picker);
	PickerSlot->SetHorizontalAlignment(HAlign_Fill);
	PickerSlot->SetVerticalAlignment(VAlign_Fill);
	Picker->SetVisibility(ESlateVisibility::Collapsed);

	UVerticalBox* List = WidgetTree->ConstructWidget<UVerticalBox>();
	Picker->SetContent(List);
	List->AddChildToVerticalBox(MakeLabel(LOCTEXT("Title", "Local profiles"), HeadingFont, 25));
	const FButtonStyle ChoiceStyle = MakeMenuButtonStyle(BoxTexture);
	for (int32 Index = 0; Index < APSPlayerState::LocalProfileCount; ++Index)
	{
		UButton* Button = WidgetTree->ConstructWidget<ULocalProfileChoiceButton>();
		Button->SetStyle(ChoiceStyle);
		UTextBlock* Label = MakeLabel(FText::GetEmpty(), BodyFont, 18);
		Button->SetContent(Label);
		List->AddChildToVerticalBox(Button)->SetPadding(FMargin(0.0f, 3.0f));
		Choices.Add(Button);
		Labels.Add(Label);
	}
	static_assert(APSPlayerState::LocalProfileCount == 3, "Each profile needs a click handler.");
	Choices[0]->OnClicked.AddDynamic(this, &ThisClass::ChooseFirst);
	Choices[1]->OnClicked.AddDynamic(this, &ThisClass::ChooseSecond);
	Choices[2]->OnClicked.AddDynamic(this, &ThisClass::ChooseThird);

	JoinButton = WidgetTree->ConstructWidget<ULocalProfileChoiceButton>();
	JoinButton->SetStyle(ChoiceStyle);
	JoinButton->SetContent(MakeLabel(LOCTEXT("AddPlayer", "Add local player"), BodyFont, 18));
	JoinButton->OnClicked.AddDynamic(this, &ThisClass::AddLocalPlayer);
	List->AddChildToVerticalBox(JoinButton)->SetPadding(FMargin(0.0f, 7.0f, 0.0f, 3.0f));
	Status = MakeLabel(FText::GetEmpty(), BodyFont, 13);
	List->AddChildToVerticalBox(Status)->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
}

void ULocalProfileWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (ULocalProfileSubsystem* Profiles = ULocalPlayer::GetSubsystem<ULocalProfileSubsystem>(GetOwningLocalPlayer()))
	{
		Profiles->OnProfileSaveCompleted.AddUObject(this, &ThisClass::OnProfileSaveCompleted);
	}
	RefreshShortcut();
}

void ULocalProfileWidget::NativeDestruct()
{
	if (ULocalProfileSubsystem* Profiles = ULocalPlayer::GetSubsystem<ULocalProfileSubsystem>(GetOwningLocalPlayer()))
	{
		Profiles->OnProfileSaveCompleted.RemoveAll(this);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FeedbackTimer);
	}
	if (IsPickerOpen())
	{
		ClosePicker();
	}
	if (PickerInput)
	{
		PickerInput->DestroyComponent();
		PickerInput = nullptr;
	}
	Super::NativeDestruct();
}

void ULocalProfileWidget::RefreshShortcut()
{
	if (const APSPlayerState* State = GetOwningPlayerState<APSPlayerState>())
	{
		Shortcut->SetText(FText::Format(LOCTEXT("ActiveShortcut", "Profile {0}    F8 / R3"), FText::AsNumber(State->GetActiveLocalProfile() + 1)));
	}
}

void ULocalProfileWidget::ShowFeedback(const FText& Message)
{
	Shortcut->SetText(Message);
	GetWorld()->GetTimerManager().SetTimer(FeedbackTimer, this, &ThisClass::RefreshShortcut, 4.f, false);
}

void ULocalProfileWidget::OnProfileSaveCompleted(int32 ProfileIndex, bool bSaved)
{
	const FText Format = bSaved ? LOCTEXT("ProfileSaved", "Profile {0} saved")
		: LOCTEXT("ProfileWriteFailed", "Couldn't save profile {0}");
	ShowFeedback(FText::Format(Format, FText::AsNumber(ProfileIndex + 1)));
}

bool ULocalProfileWidget::IsPickerOpen() const
{
	return Picker && Picker->GetVisibility() == ESlateVisibility::Visible;
}

void ULocalProfileWidget::Toggle()
{
	if (IsPickerOpen())
	{
		ClosePicker();
		return;
	}
	APlayerController* Owner = GetOwningPlayer();
	ULocalPlayer* Player = GetOwningLocalPlayer();
	const APSPlayerState* State = GetOwningPlayerState<APSPlayerState>();
	if (!Picker || !Owner || !Player || !Owner->GetPawn() || !State || !State->CanSwitchLocalProfile())
	{
		return;
	}

	const int32 Active = State->GetActiveLocalProfile();
	for (int32 Index = 0; Index < Labels.Num(); ++Index)
	{
		const FText SlotStatus = Index == Active ? LOCTEXT("Active", "Active")
			: State->HasLocalProfile(Index) ? LOCTEXT("Saved", "Saved") : LOCTEXT("New", "New");
		Labels[Index]->SetText(FText::Format(LOCTEXT("Slot", "Profile {0}    {1}"), FText::AsNumber(Index + 1), SlotStatus));
	}
	Status->SetText(LOCTEXT("Controls", "Up/Down to move   Enter/A to select   Esc/B to close"));
	JoinButton->SetVisibility(CanAddLocalPlayer() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	Shortcut->SetVisibility(ESlateVisibility::Collapsed);
	Picker->SetVisibility(ESlateVisibility::Visible);
	SelectRow(Choices.IsValidIndex(Active) ? Active : 0);
	OpenInput(Owner);
}

void ULocalProfileWidget::ClosePicker()
{
	Picker->SetVisibility(ESlateVisibility::Collapsed);
	Shortcut->SetVisibility(ESlateVisibility::HitTestInvisible);
	RefreshShortcut();
	if (PickerInput)
	{
		if (APlayerController* Owner = Cast<APlayerController>(PickerInput->GetOwner()))
		{
			Owner->PopInputComponent(PickerInput);
		}
	}
}

void ULocalProfileWidget::ChooseProfile(int32 Index)
{
	if (!IsPickerOpen())
	{
		return;
	}
	APSPlayerState* State = GetOwningPlayerState<APSPlayerState>();
	if (State && State->CanSwitchLocalProfile())
	{
		if (State->GetActiveLocalProfile() == Index)
		{
			ClosePicker();
			return;
		}
		if (State->SwitchLocalProfile(Index))
		{
			ClosePicker();
			ShowFeedback(FText::Format(LOCTEXT("ProfileLoaded", "Profile {0} loaded"), FText::AsNumber(Index + 1)));
			return;
		}
	}
	Status->SetText(LOCTEXT("Unavailable", "Couldn't switch profiles. Press Esc or B to close."));
}

void ULocalProfileWidget::ChooseFirst() { ChooseProfile(0); }
void ULocalProfileWidget::ChooseSecond() { ChooseProfile(1); }
void ULocalProfileWidget::ChooseThird() { ChooseProfile(2); }

bool ULocalProfileWidget::CanAddLocalPlayer() const
{
	UGameInstance* Instance = GetGameInstance();
	UGameViewportClient* Viewport = Instance ? Instance->GetGameViewportClient() : nullptr;
	const APSPlayerState* State = GetOwningPlayerState<APSPlayerState>();
	return Viewport && GetWorld()->GetNetMode() == NM_Standalone && State && State->CanSwitchLocalProfile()
		&& Instance->GetFirstGamePlayer() == GetOwningLocalPlayer()
		&& Instance->GetNumLocalPlayers() < FMath::Min(4, Viewport->MaxSplitscreenPlayers);
}

void ULocalProfileWidget::OpenInput(APlayerController* Owner)
{
	if (!PickerInput)
	{
		// Enhanced Player Input honors bBlockInput on enhanced components for mapped actions.
		PickerInput = NewObject<UEnhancedInputComponent>(Owner);
		PickerInput->Priority = MAX_int32;
		PickerInput->bBlockInput = true;
		for (const FKey& Key : { EKeys::Up, EKeys::Down, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Down,
			EKeys::Enter, EKeys::Gamepad_FaceButton_Bottom, EKeys::Escape, EKeys::Gamepad_FaceButton_Right,
			EKeys::F8, EKeys::Gamepad_RightThumbstick })
		{
			PickerInput->BindKey(Key, IE_Pressed, this, &ThisClass::HandlePickerKey);
		}
		PickerInput->RegisterComponent();
	}
	Owner->PushInputComponent(PickerInput);
}

void ULocalProfileWidget::SelectRow(int32 Index)
{
	SelectedRow = Index;
	for (int32 Row = 0; Row <= Choices.Num(); ++Row)
	{
		UButton* Button = Row == Choices.Num() ? JoinButton.Get() : Choices[Row].Get();
		Button->SetBackgroundColor(Row == SelectedRow ? FLinearColor(1.0f, 0.87f, 0.46f) : FLinearColor(0.49f, 0.49f, 0.49f));
	}
}

void ULocalProfileWidget::AddLocalPlayer()
{
	if (IsPickerOpen() && CanAddLocalPlayer() && UGameplayStatics::CreatePlayer(this, -1, true))
	{
		ClosePicker();
		ShowFeedback(LOCTEXT("PlayerJoined", "Local player joined"));
		return;
	}
	Status->SetText(LOCTEXT("JoinFailed", "Couldn't add a player. Press Esc or B to close."));
}

void ULocalProfileWidget::HandlePickerKey(FKey Key)
{
	if (!IsPickerOpen())
	{
		return;
	}
	if (Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		if (SelectedRow == Choices.Num())
		{
			AddLocalPlayer();
		}
		else
		{
			ChooseProfile(SelectedRow);
		}
		return;
	}
	if (Key == EKeys::Escape || Key == EKeys::F8 || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Gamepad_RightThumbstick)
	{
		ClosePicker();
		return;
	}
	const int32 Count = Choices.Num() + (JoinButton->IsVisible() ? 1 : 0);
	const int32 Step = (Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up) ? -1 : 1;
	SelectRow((SelectedRow + Step + Count) % Count);
}

ULocalPlayMenuWidget::ULocalPlayMenuWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	static ConstructorHelpers::FObjectFinder<UFont> Font(TEXT("/Game/Art/UI/Fonts/Piedra-Regular_Font.Piedra-Regular_Font"));
	static ConstructorHelpers::FObjectFinder<UTexture2D> Box(TEXT("/Game/Art/UI/Settings/Long_Blank_Box__1_.Long_Blank_Box__1_"));
	MenuFont = Font.Object;
	BoxTexture = Box.Object;
}

void ULocalPlayMenuWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>();
	Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	WidgetTree->RootWidget = Root;

	UButton* Button = WidgetTree->ConstructWidget<UButton>();
	FButtonStyle Style = MakeMenuButtonStyle(BoxTexture);
	Style.SetNormalPadding(FMargin(22.0f, 7.0f));
	Style.SetPressedPadding(FMargin(22.0f, 8.0f, 22.0f, 6.0f));
	Button->SetStyle(Style);
	UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>();
	Text->SetText(LOCTEXT("LocalPlay", "Local Play"));
	if (MenuFont)
	{
		Text->SetFont(FSlateFontInfo(MenuFont, 25));
	}
	Text->SetColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.91f, 0.71f)));
	Text->SetShadowColorAndOpacity(FLinearColor::Black);
	Text->SetShadowOffset(FVector2D(1.0f, 1.0f));
	Button->SetContent(Text);
	Button->OnClicked.AddDynamic(this, &ThisClass::StartLocalPlay);
	UOverlaySlot* ButtonSlot = Root->AddChildToOverlay(Button);
	ButtonSlot->SetPadding(FMargin(24.0f, 18.0f));
	ButtonSlot->SetHorizontalAlignment(HAlign_Left);
	ButtonSlot->SetVerticalAlignment(VAlign_Bottom);
}

void ULocalPlayMenuWidget::StartLocalPlay()
{
	const UPSGameInstance_AdvSessions* Sessions = Cast<UPSGameInstance_AdvSessions>(GetGameInstance());
	if (UGameplayStatics::GetCurrentLevelName(this) == TEXT("Lvl_StartUpMenu") && (!Sessions || !Sessions->IsSessionFlowBusy()))
	{
		UGameplayStatics::OpenLevel(this, FName(TEXT("/Game/ProjectSneak/Levels/Lvl_TutoHub")), true);
	}
}

#undef LOCTEXT_NAMESPACE
