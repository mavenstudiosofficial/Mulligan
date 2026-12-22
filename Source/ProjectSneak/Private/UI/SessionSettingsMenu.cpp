#include "UI/SessionSettingsMenu.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ComboBoxString.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScaleBox.h"
#include "Components/ScaleBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/Slider.h"
#include "Components/SpinBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

namespace
{
	const FVector2D FieldArtSize(360.f, 64.f);
	const FVector2D ActionArtSize(296.f, 45.f);
	constexpr float PanelWidth = 760.f;
	constexpr float PanelHeight = 536.f;
	constexpr float ViewportMargin = 24.f;

	void FillCanvas(UCanvasPanelSlot& Slot, const FMargin& Margin)
	{
		FAnchorData Layout;
		Layout.Anchors = FAnchors(0.f, 0.f, 1.f, 1.f);
		Layout.Offsets = Margin;
		Slot.SetLayout(Layout);
		Slot.SetAutoSize(false);
	}

	void ResizeButtonArt(FButtonStyle& Style, const FVector2D& Size)
	{
		Style.Normal.SetImageSize(Size);
		Style.Hovered.SetImageSize(Size);
		Style.Pressed.SetImageSize(Size);
		Style.Disabled.SetImageSize(Size);
	}

	void SetLabelSize(UTextBlock& Label, float Size)
	{
		FSlateFontInfo Font = Label.GetFont();
		Font.Size = Size;
		Label.SetFont(Font);
		Label.SetRenderTransform(FWidgetTransform());
	}

	void ConfigureAction(UButton& Button)
	{
		FButtonStyle Style = Button.GetStyle();
		ResizeButtonArt(Style, ActionArtSize);
		Button.SetStyle(Style);
		Button.SetRenderTransform(FWidgetTransform());
		if (UButtonSlot* Slot = Cast<UButtonSlot>(Button.GetContentSlot()))
		{
			Slot->SetHorizontalAlignment(HAlign_Center);
			Slot->SetVerticalAlignment(VAlign_Center);
		}
		if (UTextBlock* Label = Cast<UTextBlock>(Button.GetContent()))
		{
			SetLabelSize(*Label, 25.f);
		}
	}

	void ConfigureField(UWidget& Field)
	{
		Field.SetRenderTransform(FWidgetTransform());
		if (UComboBoxString* Combo = Cast<UComboBoxString>(&Field))
		{
			FComboBoxStyle Style = Combo->GetWidgetStyle();
			ResizeButtonArt(Style.ComboButtonStyle.ButtonStyle, FieldArtSize);
			Style.ComboButtonStyle.DownArrowImage.SetImageSize(FVector2D(12.f, 12.f));
			Combo->SetWidgetStyle(Style);
			Combo->SetContentPadding(FMargin(20.f, 6.f));
			Combo->SetMaxListHeight(220.f);
		}
		else if (USpinBox* Spin = Cast<USpinBox>(&Field))
		{
			FSpinBoxStyle Style = Spin->GetWidgetStyle();
			Style.BackgroundBrush.SetImageSize(FieldArtSize);
			Style.ActiveBackgroundBrush.SetImageSize(FieldArtSize);
			Style.HoveredBackgroundBrush.SetImageSize(FieldArtSize);
			Style.ActiveFillBrush.SetImageSize(FieldArtSize);
			Style.HoveredFillBrush.SetImageSize(FieldArtSize);
			Style.InactiveFillBrush.SetImageSize(FieldArtSize);
			Style.ArrowsImage.SetImageSize(FVector2D(12.f, 12.f));
			Style.SetTextPadding(FMargin(20.f, 6.f));
			Spin->SetWidgetStyle(Style);
			FSlateFontInfo Font = Spin->GetFont();
			Font.Size = 24.f;
			Spin->SetFont(Font);
		}
		else if (USlider* Slider = Cast<USlider>(&Field))
		{
			FSliderStyle Style = Slider->GetWidgetStyle();
			const FVector2D ThumbSize(22.f, 38.f);
			Style.NormalThumbImage.SetImageSize(ThumbSize);
			Style.HoveredThumbImage.SetImageSize(ThumbSize);
			Style.DisabledThumbImage.SetImageSize(ThumbSize);
			Style.SetBarThickness(18.f);
			Slider->SetWidgetStyle(Style);
		}
	}
}

TSharedRef<SWidget> USessionSettingsMenu::RebuildWidget()
{
	Initialize();
	ConfigureLayout();
	return Super::RebuildWidget();
}

void USessionSettingsMenu::NativeConstruct()
{
	// The title and pause menus both embed Settings in a canvas. Give it the full viewport
	// and let its inner Scale Box keep the controls centered as the game window resizes.
	if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Slot))
	{
		FillCanvas(*CanvasSlot, FMargin(0.f));
	}
	AddCurrentResolution();
	Super::NativeConstruct();
	BindDisplayModeSelection();
}

void USessionSettingsMenu::ConfigureLayout()
{
	UScaleBox* Scale = Cast<UScaleBox>(GetWidgetFromName(TEXT("ScaleBox_0")));
	USizeBox* Size = Cast<USizeBox>(GetWidgetFromName(TEXT("SizeBox_0")));
	UVerticalBox* Rows = Cast<UVerticalBox>(GetWidgetFromName(TEXT("VerticalBox_124")));
	UButton* Apply = Cast<UButton>(GetWidgetFromName(TEXT("ApplyButton")));
	UButton* Back = Cast<UButton>(GetWidgetFromName(TEXT("BackButton")));
	UCanvasPanelSlot* ScaleCanvasSlot = Scale ? Cast<UCanvasPanelSlot>(Scale->Slot) : nullptr;
	UScaleBoxSlot* ContentSlot = Size ? Cast<UScaleBoxSlot>(Size->Slot) : nullptr;
	if (!Rows || !Apply || !Back || !ScaleCanvasSlot || !ContentSlot || Apply->GetParent() != Rows)
	{
		return;
	}

	FillCanvas(*ScaleCanvasSlot, FMargin(ViewportMargin));
	Scale->SetRenderTransform(FWidgetTransform());
	Scale->SetStretch(EStretch::ScaleToFit);
	Scale->SetStretchDirection(EStretchDirection::DownOnly);
	ContentSlot->SetHorizontalAlignment(HAlign_Center);
	ContentSlot->SetVerticalAlignment(VAlign_Center);
	Size->SetWidthOverride(PanelWidth);
	Size->SetHeightOverride(PanelHeight);

	// Keep the authored controls and their Blueprint bindings. Each label and field now has
	// the same column width and vertical spacing without row-specific spacers or transforms.
	const TPair<FName, FName> SettingsRows[] = {
		{ TEXT("HorizontalBox_104"), TEXT("WindowedModeCombo") },
		{ TEXT("HorizontalBox"), TEXT("ResolutionCombo") },
		{ TEXT("HorizontalBox_1"), TEXT("MouseSensitivitySpin") },
		{ TEXT("HorizontalBox_5"), TEXT("MasterVolumeSlider") },
		{ TEXT("HorizontalBox_2"), TEXT("MusicSlider") },
		{ TEXT("HorizontalBox_4"), TEXT("SoundEffectSlider") },
	};
	const FSlateChildSize Fill(ESlateSizeRule::Fill);
	for (const auto& Names : SettingsRows)
	{
		UHorizontalBox* Row = Cast<UHorizontalBox>(GetWidgetFromName(Names.Key));
		UTextBlock* Label = Row ? Cast<UTextBlock>(Row->GetChildAt(0)) : nullptr;
		UWidget* Field = GetWidgetFromName(Names.Value);
		UVerticalBoxSlot* RowSlot = Row ? Cast<UVerticalBoxSlot>(Row->Slot) : nullptr;
		if (!Label || !Field || !RowSlot)
		{
			continue;
		}

		RowSlot->SetSize(Fill);
		RowSlot->SetPadding(FMargin(0.f, 5.f));
		RowSlot->SetHorizontalAlignment(HAlign_Fill);
		RowSlot->SetVerticalAlignment(VAlign_Fill);
		Row->ClearChildren();
		SetLabelSize(*Label, 30.f);
		Label->SetAutoWrapText(true);
		UHorizontalBoxSlot* LabelSlot = Row->AddChildToHorizontalBox(Label);
		LabelSlot->SetSize(Fill);
		LabelSlot->SetPadding(FMargin(0.f, 0.f, 28.f, 0.f));
		LabelSlot->SetVerticalAlignment(VAlign_Center);

		ConfigureField(*Field);
		UHorizontalBoxSlot* FieldSlot = Row->AddChildToHorizontalBox(Field);
		FieldSlot->SetSize(Fill);
		FieldSlot->SetVerticalAlignment(Field->IsA<USlider>() ? VAlign_Center : VAlign_Fill);
	}

	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("SettingsActions"));
	for (UButton* Action : { Apply, Back })
	{
		ConfigureAction(*Action);
		UHorizontalBoxSlot* ActionSlot = Actions->AddChildToHorizontalBox(Action);
		ActionSlot->SetPadding(FMargin(12.f, 0.f));
	}
	UVerticalBoxSlot* Footer = Rows->AddChildToVerticalBox(Actions);
	Footer->SetPadding(FMargin(0.f, 16.f, 0.f, 0.f));
	Footer->SetHorizontalAlignment(HAlign_Center);
}
