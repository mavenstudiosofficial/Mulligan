#include "PSGameState/ProjectSneakGameStateBase.h"

#include "AkAudioDevice.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "UI/UIManager.h"
#include "Wwise/API/WwiseSoundEngineAPI.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSRunFlow, Log, All);

namespace
{
	constexpr double MinimumSummarySeconds = 3.0;
	constexpr double MaximumSummarySeconds = 12.0;
	constexpr TCHAR LobbyMap[] = TEXT("/Game/ProjectSneak/Levels/Lvl_TutoHub");
	constexpr TCHAR MasterVolumeParameter[] = TEXT("MasterVolume");

	// Wwise's output is process-wide. Keep the original value if two local worlds show results.
	int32 SummaryAudioMuteCount = 0;
	float PreviousWwiseMasterVolume = 0.f;
	bool bPreviousWwiseMasterWasDefault = false;

	bool AcquireRunAudioMute()
	{
		if (SummaryAudioMuteCount > 0)
		{
			++SummaryAudioMuteCount;
			return true;
		}

		FAkAudioDevice* Device = FAkAudioDevice::Get();
		const IWwiseSoundEngineAPI* SoundEngine = IWwiseSoundEngineAPI::Get();
		if (!Device || !FAkAudioDevice::IsInitialized() || !SoundEngine || !SoundEngine->Query)
		{
			return false;
		}

		auto Scope = AK::SoundEngine::Query::RTPCValue_Global;
		if (Device->GetRTPCValue(MasterVolumeParameter, AK_INVALID_GAME_OBJECT, AK_INVALID_PLAYING_ID,
			PreviousWwiseMasterVolume, Scope) != AK_Success)
		{
			return false;
		}

		bPreviousWwiseMasterWasDefault = Scope == AK::SoundEngine::Query::RTPCValue_Default;
		if (Device->SetRTPCValue(MasterVolumeParameter, 0.f, 0, nullptr) != AK_Success)
		{
			return false;
		}

		++SummaryAudioMuteCount;
		return true;
	}

	void RestoreRunAudio()
	{
		check(SummaryAudioMuteCount > 0);
		if (--SummaryAudioMuteCount != 0)
		{
			return;
		}

		if (FAkAudioDevice* Device = FAkAudioDevice::Get(); Device && FAkAudioDevice::IsInitialized())
		{
			if (bPreviousWwiseMasterWasDefault)
			{
				Device->ResetRTPCValue(MasterVolumeParameter, AK_INVALID_GAME_OBJECT, 0);
			}
			else
			{
				Device->SetRTPCValue(MasterVolumeParameter, PreviousWwiseMasterVolume, 0, nullptr);
			}
		}
	}
}

bool AProjectSneakGameStateBase::IsLocalRunHost(const APlayerController* Player) const
{
	return HasAuthority() && IsValid(Player) && Player->GetWorld() == GetWorld() && Player->GetLocalPlayer();
}

bool AProjectSneakGameStateBase::RequestRunReturnToLobby(APlayerController* Requester)
{
	if (!IsLocalRunHost(Requester) || !IsDungeonRun() || RunFlowPhase == ERunFlowPhase::Returning)
	{
		return false;
	}

	if (RunFlowPhase == ERunFlowPhase::Running)
	{
		return FinalizeRun(EProjectSneakRunEndReason::ReturnToLobby);
	}

	bHostRequestedRunReturn = true;
	return true;
}

void AProjectSneakGameStateBase::PresentFinalizedRun()
{
	if (!HasAuthority() || RunFlowPhase != ERunFlowPhase::Running)
	{
		return;
	}

	RunSummaryStartedAt = FPlatformTime::Seconds();
	RunFlowPhase = ERunFlowPhase::Summary;
	OnRep_RunFlowPhase();
	ForceNetUpdate();

	// World timers stop during the results pause. The core ticker keeps networking and UI wait independent.
	RunLobbyReturnTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &ThisClass::TickRunLobbyReturn), 0.1f);
	UE_LOG(LogPSRunFlow, Log, TEXT("Run results opened with reason %d"), static_cast<int32>(RunEndReason));
}

void AProjectSneakGameStateBase::OnRep_RunFlowPhase()
{
	if (RunFlowPhase != ERunFlowPhase::Running)
	{
		PauseGameplayForRunSummary();
	}
}

void AProjectSneakGameStateBase::OnRep_RunEndReason()
{
	OnRunEndReasonChanged.Broadcast();
}

void AProjectSneakGameStateBase::PrepareLocalRunSummary(APlayerController& Player)
{
	if (Player.IsLocalController() && Player.GetWorld() == GetWorld())
	{
		if (UGameInstance* Instance = GetWorld()->GetGameInstance())
		{
			if (UUIManager* UI = Instance->GetSubsystem<UUIManager>())
			{
				UI->DismissGameplayOverlayForRunSummary(Player);
			}
		}
		// The summary RPC may arrive before the replicated phase on a different actor channel.
		if (!HasAuthority())
		{
			PauseGameplayForRunSummary();
		}
	}
}

void AProjectSneakGameStateBase::PauseGameplayForRunSummary()
{
	UWorld* World = GetWorld();
	AWorldSettings* Settings = World ? World->GetWorldSettings() : nullptr;
	if (!Settings)
	{
		return;
	}

	APlayerController* Controller = World->GetFirstPlayerController();
	if (!Settings->GetPauserPlayerState())
	{
		APlayerState* Pauser = Controller ? Controller->GetPlayerState<APlayerState>() : nullptr;
		if (!Pauser && !PlayerArray.IsEmpty())
		{
			Pauser = PlayerArray[0];
		}

		if (Pauser)
		{
			AGameModeBase* Mode = World->GetAuthGameMode();
			if (!Mode || !Controller || Controller->GetPlayerState<APlayerState>() != Pauser
				|| !Mode->SetPause(Controller, FCanUnpause::CreateLambda([] { return false; })))
			{
				Settings->SetPauserPlayerState(Pauser);
			}
			if (HasAuthority())
			{
				Settings->ForceNetUpdate();
			}
		}
	}

	if (GetNetMode() != NM_DedicatedServer && !bRunAudioMuted)
	{
		// Pausing Unreal's world does not stop Wwise's independent render clock.
		bRunAudioMuted = AcquireRunAudioMute();
	}
}

bool AProjectSneakGameStateBase::TickRunLobbyReturn(float /*RealDeltaTime*/)
{
	const double Elapsed = FPlatformTime::Seconds() - RunSummaryStartedAt;
	if (Elapsed < MaximumSummarySeconds && (!bHostRequestedRunReturn || Elapsed < MinimumSummarySeconds))
	{
		return true;
	}

	RunLobbyReturnTicker.Reset();
	TravelToRunLobby();
	return false;
}

void AProjectSneakGameStateBase::TravelToRunLobby()
{
	UWorld* World = GetWorld();
	AGameModeBase* Mode = World ? World->GetAuthGameMode() : nullptr;
	if (!Mode || RunFlowPhase != ERunFlowPhase::Summary)
	{
		return;
	}

	RunFlowPhase = ERunFlowPhase::Returning;
	ForceNetUpdate();
	UE_LOG(LogPSRunFlow, Log, TEXT("Returning the finished run to the lobby"));

	// Keep the authored BeforeTravel, profile handoff, and voice cleanup in the shared travel path.
	if (UFunction* ReturnToLobby = Mode->FindFunction(TEXT("Server Travel to Lobby")); ReturnToLobby && ReturnToLobby->ParmsSize == 0)
	{
		Mode->ProcessEvent(ReturnToLobby, nullptr);
	}
	else
	{
		World->ServerTravel(LobbyMap);
	}
}

void AProjectSneakGameStateBase::ReleaseRunSummary()
{
	if (RunLobbyReturnTicker.IsValid())
	{
		FTSTicker::RemoveTicker(RunLobbyReturnTicker);
		RunLobbyReturnTicker.Reset();
	}

	if (bRunAudioMuted)
	{
		bRunAudioMuted = false;
		RestoreRunAudio();
	}
}
