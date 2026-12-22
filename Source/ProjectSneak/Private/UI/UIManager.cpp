// Fill out your copyright notice in the Description page of Project Settings.

#include "UI/UIManager.h"
#include "UI/SessionPauseMenu.h"
#include "Components/Image.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProjectSneakCharacter.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/UnrealType.h"
#include "Data/PSAssetManager.h"

namespace
{
	// The deck panel ID authored in BP_PlayerController's OpenDeckBuilding macro.
	const FGuid DeckBuilderPanelId(TEXT("88E9FD0D47251661EBBDF8A0CFCA428A"));
	const FVector2D DeckCursorSize(32.0, 32.0);
	const FName InteractionSwitch(TEXT("InteractionSwitch"));
}

class FSessionBackInput final : public IInputProcessor
{
public:
	explicit FSessionBackInput(UUIManager* InManager) : Manager(InManager) {}

	void Tick(float, FSlateApplication& Slate, TSharedRef<ICursor>) override
	{
		if (UUIManager* UI = Manager.Get())
		{
			UI->UpdateDeckCursorHover(Slate);
		}
	}

	bool HandleKeyDownEvent(FSlateApplication& Slate, const FKeyEvent& Event) override
	{
		const FKey Key = Event.GetKey();
		if (Key != EKeys::Escape && Key != EKeys::Gamepad_FaceButton_Right && Key != EKeys::Gamepad_Special_Right)
		{
			return false;
		}
		const int32 UserIndex = Event.GetUserIndex();
		const TPair<int32, FKey> Press(UserIndex, Key);
		if (Event.IsRepeat())
		{
			return ConsumedPresses.Contains(Press);
		}
		ConsumedPresses.Remove(Press);
		if (UUIManager* UI = Manager.Get(); UI && UI->HandleSessionBack(Slate, UserIndex, Key))
		{
			ConsumedPresses.Add(Press);
			return true;
		}
		return false;
	}

	bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		return ConsumedPresses.Remove(TPair<int32, FKey>(Event.GetUserIndex(), Event.GetKey())) > 0;
	}

private:
	TWeakObjectPtr<UUIManager> Manager;
	TSet<TPair<int32, FKey>> ConsumedPresses;
};

UUIManager::UUIManager()
{
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Strange(TEXT("/Game/Art/Materials/UI/MI_Cursor_TheStrange.MI_Cursor_TheStrange"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Strength(TEXT("/Game/Art/Materials/UI/MI_Cursor_TheStrength.MI_Cursor_TheStrength"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Sneak(TEXT("/Game/Art/Materials/UI/MI_Cursor_TheSneak.MI_Cursor_TheSneak"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Support(TEXT("/Game/Art/Materials/UI/MI_Cursor_TheSupport.MI_Cursor_TheSupport"));
	DeckCursorMaterials = {Strange.Object, Strength.Object, Sneak.Object, Support.Object};
	SessionPauseClass = TSoftClassPtr<USessionPauseMenu>(FSoftObjectPath(
		TEXT("/Game/ProjectSneak/Blueprints/WBPs/WBP_InDungeonPause.WBP_InDungeonPause_C")));
}

void UUIManager::Initialize(FSubsystemCollectionBase& i_Collection)
{
	UPSAssetManager::LoadAssetAsync(PRELOAD_PANEL_ID, false, OnLoaded(OnPreloadPanelLoaded));
	if (FSlateApplication::IsInitialized() && !IsRunningDedicatedServer())
	{
		// Menus receive Back before gameplay mapping, even when a modal has UI-only input.
		BackInput = MakeShared<FSessionBackInput>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(BackInput, 0);
	}
	UE_LOG(LogTemp, Display, TEXT("Initialized UIManager"));
}

void UUIManager::Deinitialize()
{
	if (BackInput && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(BackInput);
	}
	BackInput.Reset();
	if (UGameViewportClient* Viewport = DeckCursorViewport.Get();
		Viewport && Viewport->GetSoftwareCursorWidget(EMouseCursor::Custom) == DeckCursorWidget)
	{
		Viewport->SetSoftwareCursorWidget(EMouseCursor::Custom, PreviousCustomCursor);
	}
	DeckCursorWidget.Reset();
	PreviousCustomCursor.Reset();
	DeckCursorImage = nullptr;
	DeckCursorMaterial = nullptr;
	DeckCursorPanel.Reset();
	Super::Deinitialize();
}

void UUIManager::ActivateDeckBuilder(UUIPanel& Panel)
{
	if (Panel.PanelId != DeckBuilderPanelId || !FSlateApplication::IsInitialized())
	{
		return;
	}
	APlayerController* Controller = Panel.GetOwningPlayer();
	UGameViewportClient* Viewport = GetGameInstance()->GetGameViewportClient();
	if (!Controller || !Controller->IsLocalController() || !Viewport)
	{
		return;
	}

	const AProjectSneakCharacter* Player = Cast<AProjectSneakCharacter>(Controller->GetPawn());
	const int32 ClassIndex = Player ? static_cast<int32>(Player->characterClass) : 0;
	UMaterialInterface* Material = DeckCursorMaterials.IsValidIndex(ClassIndex) ? DeckCursorMaterials[ClassIndex].Get() : nullptr;
	if (Material)
	{
		if (!DeckCursorImage)
		{
			DeckCursorImage = NewObject<UImage>(this);
			DeckCursorImage->SetVisibility(ESlateVisibility::HitTestInvisible);
			DeckCursorImage->SetDesiredSizeOverride(DeckCursorSize);
		}
		DeckCursorImage->SetBrushFromMaterial(Material);
		DeckCursorMaterial = DeckCursorImage->GetDynamicMaterial();
		DeckCursorPanel = &Panel;
		bDeckCursorInteracting = false;
		if (DeckCursorMaterial)
		{
			DeckCursorMaterial->SetScalarParameterValue(InteractionSwitch, 0.0f);
		}
		DeckCursorWidget = DeckCursorImage->TakeWidget();
		if (Viewport->GetSoftwareCursorWidget(EMouseCursor::Custom) != DeckCursorWidget)
		{
			PreviousCustomCursor = Viewport->GetSoftwareCursorWidget(EMouseCursor::Custom);
			DeckCursorViewport = Viewport;
			Viewport->SetSoftwareCursorWidget(EMouseCursor::Custom, DeckCursorWidget);
		}
		Panel.SetCursor(EMouseCursor::Custom);
	}

	Controller->SetShowMouseCursor(true);
	Panel.SetIsFocusable(true);
	FInputModeGameAndUI InputMode;
	InputMode.SetWidgetToFocus(Panel.TakeWidget());
	InputMode.SetHideCursorDuringCapture(false);
	Controller->SetInputMode(InputMode);
}

void UUIManager::UpdateDeckCursorHover(FSlateApplication& Slate)
{
	if (!DeckCursorMaterial)
	{
		return;
	}

	bool bInteracting = false;
	const UUIPanel* Panel = DeckCursorPanel.Get();
	const APlayerController* Owner = Panel ? Panel->GetOwningPlayer() : nullptr;
	if (Owner && Owner->ShouldShowMouseCursor() && Panel->IsInViewport() && Panel->IsVisible())
	{
		const TSharedPtr<SWidget> PanelWidget = Panel->GetCachedWidget();
		if (PanelWidget)
		{
			const FWidgetPath HoverPath = Slate.LocateWindowUnderMouse(Slate.GetCursorPos(), Slate.GetInteractiveTopLevelWindows());
			bool bInsidePanel = false;
			for (int32 Index = 0; Index < HoverPath.Widgets.Num(); ++Index)
			{
				const TSharedRef<SWidget>& Widget = HoverPath.Widgets[Index].Widget;
				if (&Widget.Get() == PanelWidget.Get())
				{
					bInsidePanel = true;
				}
				else if (bInsidePanel && Widget->IsEnabled() && Widget->IsInteractable())
				{
					bInteracting = true;
					break;
				}
			}
		}
	}

	if (bDeckCursorInteracting != bInteracting)
	{
		bDeckCursorInteracting = bInteracting;
		DeckCursorMaterial->SetScalarParameterValue(InteractionSwitch, bInteracting ? 1.0f : 0.0f);
	}
}

bool UUIManager::HandleSessionBack(FSlateApplication& Slate, int32 UserIndex, const FKey& Key)
{
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = GetWorld();
	UGameViewportClient* Viewport = Instance->GetGameViewportClient();
	const TSharedPtr<SWindow> ActiveWindow = Slate.GetActiveTopLevelWindow();
	if (!World || !World->IsGameWorld() || !Viewport || (ActiveWindow && Viewport->GetWindow() != ActiveWindow))
	{
		return false;
	}

	if (const AProjectSneakGameStateBase* State = World->GetGameState<AProjectSneakGameStateBase>();
		State && State->RunFlowPhase != ERunFlowPhase::Running)
	{
		return true;
	}

	const bool bKeyboard = Key == EKeys::Escape;
	if (USessionPauseMenu* Pause = ActiveSessionPause.Get(); Pause && Pause->IsInViewport() && Pause->IsVisible())
	{
		const ULocalPlayer* Owner = Pause->GetOwningLocalPlayer();
		const TSharedPtr<const FSlateUser> User = Owner ? Owner->GetSlateUser() : nullptr;
		if (bKeyboard || (User && User->GetUserIndex() == UserIndex))
		{
			Pause->GoBack();
		}
		return true;
	}
	if (CloseDeckBuilderForUser(Slate, UserIndex, bKeyboard))
	{
		return true;
	}

	APlayerController* Controller = nullptr;
	for (ULocalPlayer* Player : Instance->GetLocalPlayers())
	{
		const TSharedPtr<const FSlateUser> User = Player ? Player->GetSlateUser() : nullptr;
		if (User && User->GetUserIndex() == UserIndex)
		{
			Controller = Player->GetPlayerController(World);
			break;
		}
	}
	if (!Controller && bKeyboard)
	{
		if (ULocalPlayer* Player = Instance->GetFirstGamePlayer())
		{
			Controller = Player->GetPlayerController(World);
		}
	}
	if (!Controller || !Controller->GetPawn() || !Controller->FindFunction(TEXT("TogglePause")))
	{
		return false;
	}

	if (AProjectSneakCharacter* Character = Controller->GetPawn<AProjectSneakCharacter>(); Character && Character->CloseLocalProfilePicker())
	{
		return true;
	}
	// Only dismiss an overlay that is actually displayed. The controller may still have an old overlay flag.
	const FObjectPropertyBase* OverlayProperty = FindFProperty<FObjectPropertyBase>(Controller->GetClass(), TEXT("OverlayUI"));
	UUserWidget* Overlay = OverlayProperty ? Cast<UUserWidget>(OverlayProperty->GetObjectPropertyValue_InContainer(Controller)) : nullptr;
	if (Overlay && Overlay->IsInViewport() && Overlay->IsVisible())
	{
		if (UFunction* Close = Controller->FindFunction(TEXT("CloseOverlay")); Close && Close->ParmsSize == 0)
		{
			Controller->ProcessEvent(Close, nullptr);
			return true;
		}
	}
	if (Key == EKeys::Gamepad_FaceButton_Right || Controller->ShouldShowMouseCursor() || Viewport->IgnoreInput())
	{
		return false;
	}

	if (const TSubclassOf<USessionPauseMenu> PauseClass = SessionPauseClass.LoadSynchronous())
	{
		if (USessionPauseMenu* Pause = CreateWidget<USessionPauseMenu>(Controller, PauseClass); Pause && Pause->Open())
		{
			ActiveSessionPause = Pause;
		}
	}
	return true;
}

void UUIManager::DismissGameplayOverlayForRunSummary(APlayerController& Player)
{
	if (USessionPauseMenu* Pause = ActiveSessionPause.Get(); Pause && Pause->GetOwningPlayer() == &Player)
	{
		Pause->DismissForRunSummary();
		ActiveSessionPause.Reset();
	}

	const FObjectPropertyBase* OverlayProperty = FindFProperty<FObjectPropertyBase>(Player.GetClass(), TEXT("OverlayUI"));
	UUserWidget* Overlay = OverlayProperty ? Cast<UUserWidget>(OverlayProperty->GetObjectPropertyValue_InContainer(&Player)) : nullptr;
	if (Overlay && Overlay->IsInViewport())
	{
		if (UFunction* Close = Player.FindFunction(TEXT("CloseOverlay")); Close && Close->ParmsSize == 0)
		{
			Player.ProcessEvent(Close, nullptr);
		}
	}
}

bool UUIManager::CloseDeckBuilderForUser(FSlateApplication& Slate, int32 UserIndex, bool bKeyboard)
{
	const TSharedPtr<SWindow> ActiveWindow = Slate.GetActiveTopLevelWindow();
	for (UUIPanel* Panel : m_sortedPanels)
	{
		if (!IsValid(Panel) || Panel->PanelId != DeckBuilderPanelId || !Panel->IsInViewport() || !Panel->IsVisible())
		{
			continue;
		}
		APlayerController* Controller = Panel->GetOwningPlayer();
		const ULocalPlayer* Player = Controller ? Controller->GetLocalPlayer() : nullptr;
		const TSharedPtr<const FSlateUser> User = Player ? Player->GetSlateUser() : nullptr;
		const TSharedPtr<SWidget> Widget = Panel->GetCachedWidget();
		// The shared keyboard dismisses the visible fullscreen deck using its owner's save path.
		const bool bSharedKeyboard = bKeyboard && Panel->Scope == EUIPanelScope::Fullscreen;
		if (!Controller || (!bSharedKeyboard && (!User || User->GetUserIndex() != UserIndex)) || !Widget
			|| (ActiveWindow && Slate.FindWidgetWindow(Widget.ToSharedRef()) != ActiveWindow))
		{
			continue;
		}

		// The authored close action restores movement and focus and writes the current deck to the save.
		const FObjectPropertyBase* Overlay = FindFProperty<FObjectPropertyBase>(Controller->GetClass(), TEXT("OverlayUI"));
		UFunction* CloseOverlay = Controller->FindFunction(TEXT("CloseOverlay"));
		if (Overlay && Overlay->GetObjectPropertyValue_InContainer(Controller) == Panel && CloseOverlay && CloseOverlay->ParmsSize == 0)
		{
			Controller->ProcessEvent(CloseOverlay, nullptr);
			return true;
		}
	}
	return false;
}

void UUIManager::OnPreloadPanelLoaded(FGuid guid)
{
	auto preloadSheet = UPSAssetManager::GetLoadedAsset<UUIPanelSheet>(PRELOAD_PANEL_ID);
	preloadSheet.GrantRefTo(sheetRef);

	if (sheetRef.assetPtr)
	{
		auto sheet = sheetRef.assetPtr;
		for (int p = 0; p < sheet->basePreloadPanelsConfig.Num(); p++)
		{
			PanelClasses.Add(sheet->basePreloadPanelsConfig[p].panelId, sheet->basePreloadPanelsConfig[p].panel->GetClass());
		}

		for (int i = 0; i < m_panelsToLoad.Num(); i++)
		{
			OpenPanels(m_panelsToLoad[i].PanelId, m_panelsToLoad[i].i_isFullscreen);
		}
	}
}

TArray<UUIPanel*> UUIManager::OpenPanels(FGuid i_PanelId, bool i_isFullscreen, bool i_Async)
{
	if (!sheetRef.assetPtr)
	{
		m_panelsToLoad.Add(m_panelsToLoad.Num(), { i_PanelId, i_isFullscreen });
		return TArray<UUIPanel*>();
	}

	if (!i_isFullscreen)
	{
		UWorld* World = GetWorld();

		for (ULocalPlayer* LocalPlayer : GetGameInstance()->GetLocalPlayers())
		{
			if (!LocalPlayer)
				continue;

			APlayerController* PlayerController = LocalPlayer->GetPlayerController(World);

			if (!PlayerController)
				continue;

			UUIPanel* Panel = OpenPanel(i_PanelId, PlayerController, i_Async);

			if (Panel)
			{
				Panel->SetOwningLocalPlayer(LocalPlayer);
				Panel->AddToPlayerScreen();
				ActivateDeckBuilder(*Panel);
			}
		}
	}
	else
	{
		UWorld* World = GetWorld();
		ULocalPlayer* LocalPlayer = World->GetFirstLocalPlayerFromController();
		APlayerController* Controller = LocalPlayer ? LocalPlayer->GetPlayerController(World) : nullptr;

		OpenFullscreenPanel(i_PanelId, Controller);
	}

	return m_sortedPanels;
}

UUIPanel* UUIManager::OpenFullscreenPanel(FGuid PanelId, APlayerController* OwningPlayer)
{
	if (!IsValid(OwningPlayer) || !OwningPlayer->GetLocalPlayer())
	{
		return nullptr;
	}
	if (PanelId == DeckBuilderPanelId)
	{
		for (UUIPanel* Existing : m_sortedPanels)
		{
			if (IsValid(Existing) && Existing->PanelId == PanelId && Existing->IsInViewport())
			{
				return Existing->GetOwningPlayer() == OwningPlayer ? Existing : nullptr;
			}
		}
	}
	UUIPanel* Panel = CreatePanel(PanelId, OwningPlayer, EUIPanelScope::Fullscreen);
	if (Panel)
	{
		Panel->AddToViewport();
		ActivateDeckBuilder(*Panel);
	}
	return Panel;
}

UUIPanel* UUIManager::OpenPanel(FGuid i_PanelId, APlayerController* player, bool i_Async)
{
	return CreatePanel(i_PanelId, player, EUIPanelScope::PlayerScreen);
}

UUIPanel* UUIManager::OpenSharedPanel(FGuid i_PanelId, bool i_Async)
{
	return CreatePanel(i_PanelId, nullptr, EUIPanelScope::Shared);
}

UUIPanel* UUIManager::CreatePanel(FGuid PanelId, APlayerController* Player, EUIPanelScope Scope)
{
	if (Scope != EUIPanelScope::Shared && (!Player || !Player->IsLocalController()))
	{
		return nullptr;
	}
	const TSubclassOf<UUIPanel> PanelClass = PanelClasses.FindRef(PanelId);
	if (!PanelClass)
	{
		return nullptr;
	}
	UUIPanel* Panel = Player ? CreateWidget<UUIPanel>(Player, PanelClass) : CreateWidget<UUIPanel>(GetWorld(), PanelClass);
	if (Panel)
	{
		Panel->PanelId = PanelId;
		Panel->Scope = Scope;
		Panel->PanelOrder = m_currentPanelOrder++;
		m_sortedPanels.Insert(Panel, 0);
		Panel->InitPanel();
		Panel->Show();
		RefreshPanels();
	}
	return Panel;
}

void UUIManager::ClosePanel(UUIPanel* i_Panel)
{
	if (!IsValid(i_Panel) || m_sortedPanels.RemoveSingle(i_Panel) == 0)
	{
		return;
	}
	i_Panel->Close();
	RefreshPanels();
}

bool UUIManager::HasPanel(FGuid i_PanelId, APlayerController* player)
{
	return GetPanel(i_PanelId, player) != nullptr;
}

UUIPanel* UUIManager::GetPanel(FGuid i_PanelId, APlayerController* player)
{
	for (UUIPanel* Panel : m_sortedPanels)
	{
		if (IsValid(Panel) && Panel->PanelId == i_PanelId
			&& (Panel->Scope == EUIPanelScope::Shared ? player == nullptr : Panel->GetOwningPlayer() == player))
		{
			return Panel;
		}
	}
	return nullptr;
}

void UUIManager::OnOpenUIPanel(/*Blackboard Blackboard*/)
{

}

void UUIManager::OnCloseUIPanel(/*Blackboard Blackboard*/)
{

}

void UUIManager::RefreshPanels()
{
	bool bViewportCovered = false;
	TSet<APlayerController*> CoveredPlayers;
	for (UUIPanel* Panel : m_sortedPanels)
	{
		if (!IsValid(Panel))
		{
			continue;
		}
		APlayerController* Owner = Panel->GetOwningPlayer();
		const bool bCovered = bViewportCovered || (Panel->Scope == EUIPanelScope::PlayerScreen && CoveredPlayers.Contains(Owner));
		if (bCovered)
		{
			if (!Panel->VisibilityBeforeModal.IsSet() && Panel->IsVisible())
			{
				Panel->VisibilityBeforeModal = Panel->GetVisibility();
				Panel->SetVisibility(ESlateVisibility::Collapsed);
			}
			continue;
		}
		if (Panel->VisibilityBeforeModal.IsSet())
		{
			Panel->SetVisibility(Panel->VisibilityBeforeModal.GetValue());
			Panel->VisibilityBeforeModal.Reset();
		}
		if (Panel->IsVisible() && EnumHasAnyFlags(Panel->PanelBehavior, EUIPanelBehavior::HideOthersPanel))
		{
			if (Panel->Scope == EUIPanelScope::PlayerScreen)
			{
				CoveredPlayers.Add(Owner);
			}
			else
			{
				bViewportCovered = true;
			}
		}
	}
}

void UUIManager::HidePanel(UUIPanel* i_UIPanel)
{
	if (IsValid(i_UIPanel))
	{
		i_UIPanel->VisibilityBeforeModal.Reset();
		i_UIPanel->Hide();
		RefreshPanels();
	}
}

void UUIManager::ShowPanel(FGuid i_PanelId, APlayerController* player)
{
	if (UUIPanel* Panel = GetPanel(i_PanelId, player))
	{
		Panel->VisibilityBeforeModal.Reset();
		Panel->Show();
		RefreshPanels();
		if (Panel->IsVisible())
		{
			ActivateDeckBuilder(*Panel);
		}
	}
}
