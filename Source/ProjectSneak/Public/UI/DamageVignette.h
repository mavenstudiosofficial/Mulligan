#pragma once

#include "Blueprint/UserWidget.h"
#include "Containers/Ticker.h"
#include "DamageVignette.generated.h"

UCLASS(NotBlueprintable, Transient)
class PROJECTSNEAK_API UDamageVignette : public UUserWidget
{
	GENERATED_BODY()

public:
	void Flash();

protected:
	virtual void NativeDestruct() override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& DrawElements, int32 LayerId, const FWidgetStyle& WidgetStyle, bool bParentEnabled) const override;

private:
	FTSTicker::FDelegateHandle ExpiryTicker;
	double FlashStartedAt = 0.0;
};
