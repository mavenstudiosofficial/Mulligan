#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "DamageFeedbackLibrary.generated.h"

class UBoxComponent;

UCLASS()
class PROJECTSNEAK_API UDamageFeedbackLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Feedback|Damage")
	static void PlayRubbleImpactFeedback(UBoxComponent* ImpactVolume);
};
