#include "UI/DamageVignette.h"

#include "HAL/PlatformTime.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElementTypes.h"

namespace
{
	constexpr double PeakSeconds = 0.055;
	constexpr double PulseSeconds = 0.42;
	constexpr float EdgeOpacity = 0.58f;
}

void UDamageVignette::Flash()
{
	FlashStartedAt = FPlatformTime::Seconds();
	ForceVolatile(true);
	SetVisibility(ESlateVisibility::HitTestInvisible);
	if (ExpiryTicker.IsValid())
	{
		FTSTicker::RemoveTicker(ExpiryTicker);
	}

	ExpiryTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
	{
		SetVisibility(ESlateVisibility::Collapsed);
		ForceVolatile(false);
		ExpiryTicker.Reset();
		return false;
	}), static_cast<float>(PulseSeconds));
}

void UDamageVignette::NativeDestruct()
{
	if (ExpiryTicker.IsValid())
	{
		FTSTicker::RemoveTicker(ExpiryTicker);
		ExpiryTicker.Reset();
	}
	Super::NativeDestruct();
}

int32 UDamageVignette::NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
	FSlateWindowElementList& DrawElements, int32 LayerId, const FWidgetStyle& WidgetStyle, bool bParentEnabled) const
{
	const int32 BaseLayer = Super::NativePaint(Args, Geometry, CullingRect, DrawElements, LayerId, WidgetStyle, bParentEnabled);
	const FVector2D Size = Geometry.GetLocalSize();
	const double Elapsed = FPlatformTime::Seconds() - FlashStartedAt;
	if (Elapsed >= PulseSeconds || Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return BaseLayer;
	}

	const double Fade = FMath::Clamp((Elapsed - PeakSeconds) / (PulseSeconds - PeakSeconds), 0.0, 1.0);
	const float Alpha = EdgeOpacity * FMath::Square(1.0f - static_cast<float>(Fade));
	const FLinearColor Edge(0.68f, 0.014f, 0.024f, Alpha * WidgetStyle.GetColorAndOpacityTint().A);
	const FLinearColor Clear(Edge.R, Edge.G, Edge.B, 0.0f);
	const double Border = 0.20 * FMath::Min(Size.X, Size.Y);
	const uint32 EffectLayer = static_cast<uint32>(BaseLayer + 1);

	// Feather inward from the four edges and leave the center of the view clear.
	FSlateDrawElement::MakeGradient(DrawElements, EffectLayer, Geometry.ToPaintGeometry(),
		{
			{ FVector2D::ZeroVector, Edge },
			{ FVector2D(Border, 0.0), Clear },
			{ FVector2D(Size.X - Border, 0.0), Clear },
			{ Size, Edge },
		},
		Orient_Vertical);
	FSlateDrawElement::MakeGradient(DrawElements, EffectLayer, Geometry.ToPaintGeometry(),
		{
			{ FVector2D::ZeroVector, Edge },
			{ FVector2D(0.0, Border), Clear },
			{ FVector2D(0.0, Size.Y - Border), Clear },
			{ Size, Edge },
		},
		Orient_Horizontal);
	return BaseLayer + 1;
}
