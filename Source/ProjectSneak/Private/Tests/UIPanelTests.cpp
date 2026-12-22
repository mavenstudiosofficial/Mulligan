#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UI/UIManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalModalPanelTest, "MulliganKeep.UI.Modal.TwoLocalPlayers",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FLocalModalPanelTest::RunTest(const FString& Parameters)
{
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	if (!TestTrue(TEXT("The test has a standalone game viewport"), World && World->GetNetMode() == NM_Standalone))
	{
		return false;
	}
	UUIManager* Manager = World->GetGameInstance()->GetSubsystem<UUIManager>();
	APlayerController* First = UGameplayStatics::GetPlayerController(World, 0);
	APlayerController* Second = UGameplayStatics::GetPlayerController(World, 1);
	const bool bAddPlayer = !Second;
	if (bAddPlayer)
	{
		Second = UGameplayStatics::CreatePlayer(World);
	}
	ON_SCOPE_EXIT
	{
		if (bAddPlayer && Second)
		{
			UGameplayStatics::RemovePlayer(Second, true);
		}
	};
	if (!TestTrue(TEXT("Two different local controllers and their UI manager exist"),
		Manager && First && Second && First != Second && First->GetLocalPlayer() && Second->GetLocalPlayer()))
	{
		return false;
	}

	const FGuid HudId = FGuid::NewGuid();
	const FGuid ManualId = FGuid::NewGuid();
	const FGuid ModalId = FGuid::NewGuid();
	for (const FGuid& Id : {HudId, ManualId, ModalId})
	{
		Manager->PanelClasses.Add(Id, UUIPanel::StaticClass());
	}
	TArray<TWeakObjectPtr<UUIPanel>> Opened;
	ON_SCOPE_EXIT
	{
		for (const TWeakObjectPtr<UUIPanel>& Panel : Opened)
		{
			Manager->ClosePanel(Panel.Get());
		}
		for (const FGuid& Id : {HudId, ManualId, ModalId})
		{
			Manager->PanelClasses.Remove(Id);
		}
	};
	auto Open = [&](const FGuid& Id, APlayerController* Owner)
	{
		UUIPanel* Panel = Manager->OpenPanel(Id, Owner);
		if (Panel)
		{
			Opened.Add(Panel);
			TestTrue(TEXT("Panel attached to its player's viewport"), Panel->AddToPlayerScreen());
		}
		return Panel;
	};
	UUIPanel* FirstHud = Open(HudId, First);
	UUIPanel* SecondHud = Open(HudId, Second);
	UUIPanel* Manual = Open(ManualId, First);
	UUIPanel* Modal = Open(ModalId, First);
	if (!TestTrue(TEXT("All four panels were created"), FirstHud && SecondHud && Manual && Modal))
	{
		return false;
	}

	FirstHud->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Manager->HidePanel(Manual);
	Modal->PanelBehavior = EUIPanelBehavior::HideOthersPanel;
	Manager->ShowPanel(ModalId, First);
	TestTrue(TEXT("Only the owner's HUD collapsed"), !FirstHud->IsVisible() && SecondHud->IsVisible());
	TestTrue(TEXT("Both HUD lookups resolve to their own seat"),
		Manager->GetPanel(HudId, First) == FirstHud && Manager->GetPanel(HudId, Second) == SecondHud);
	TestFalse(TEXT("The second seat cannot look up the first seat's modal"), Manager->HasPanel(ModalId, Second));
	Manager->ClosePanel(Modal);
	TestFalse(TEXT("The closed modal was unregistered"), Manager->HasPanel(ModalId, First));
	TestTrue(TEXT("The detached modal left the viewport"), !Modal->IsInViewport());
	TestTrue(TEXT("The owner's HUD recovered its exact previous visibility"),
		FirstHud->GetVisibility() == ESlateVisibility::SelfHitTestInvisible);
	TestTrue(TEXT("The second HUD stayed visible and the manually hidden panel stayed hidden"),
		SecondHud->IsVisible() && !Manual->IsVisible());

	UUIPanel* Older = Open(ModalId, First);
	UUIPanel* Newer = Open(ModalId, First);
	if (!TestTrue(TEXT("Reopening created two distinct panels"), Older && Newer && Older != Newer))
	{
		return false;
	}
	Newer->PanelBehavior = EUIPanelBehavior::HideOthersPanel;
	Manager->ShowPanel(ModalId, First);
	Manager->HidePanel(FirstHud);
	Manager->ClosePanel(Older);
	TestTrue(TEXT("Closing an older duplicate retained the registered newer modal"),
		Manager->HasPanel(ModalId, First) && Manager->GetPanel(ModalId, First) == Newer && Newer->IsInViewport());
	Manager->ClosePanel(Newer);
	TestFalse(TEXT("Closing the last duplicate cleared the lookup"), Manager->HasPanel(ModalId, First));
	TestTrue(TEXT("Explicit hide while covered survived close; the other seat stayed visible"),
		!FirstHud->IsVisible() && SecondHud->IsVisible());
	Manager->ShowPanel(HudId, First);
	TestTrue(TEXT("The owner can explicitly show the HUD again"), FirstHud->IsVisible());
	UUIPanel* Fullscreen = Manager->OpenFullscreenPanel(ModalId, Second);
	if (TestNotNull(TEXT("A second couch player can open a fullscreen overlay"), Fullscreen))
	{
		Opened.Add(Fullscreen);
		TestTrue(TEXT("The visible fullscreen overlay belongs to its requester"),
			Fullscreen->IsInViewport() && Fullscreen->GetOwningPlayer() == Second
			&& Manager->GetPanel(ModalId, Second) == Fullscreen && !Manager->HasPanel(ModalId, First));
		Manager->ClosePanel(Fullscreen);
		TestFalse(TEXT("Closing the second player's overlay clears its lookup"), Manager->HasPanel(ModalId, Second));
	}
	return true;
}

#endif
