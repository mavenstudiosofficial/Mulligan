#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "HazardNavigationLibrary.generated.h"

class AActor;

UCLASS()
class PROJECTSNEAK_API UHazardNavigationLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "AI|Navigation")
	static void SetRubbleTraversalBlocked(AActor* Rubble, bool bBlocked);
};
