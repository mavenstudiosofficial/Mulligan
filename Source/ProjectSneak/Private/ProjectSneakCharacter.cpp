// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProjectSneakCharacter.h"
#include "Recovery/ArtifactRecovery.h"
#include "Projectile/ProjectSneakProjectile.h"
#include "ProjectileDefinition/ProjectileConfigurable.h"
#include "Animation/AnimInstance.h"
#include "Card/CardHolder.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "PSPlayerState/PSPlayerState.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/TimelineComponent.h"
#include "GameplayCueNotify_Actor.h"
#include "Engine/LocalPlayer.h"
#include "GameplayTagsManager.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Kismet/GameplayStatics.h"
#include "PlayerOptionSettings.h"
#include "SubSystems/UDifficultySubsystem.h"
#include "TimerManager.h"
#include "UI/LocalProfileWidget.h"
#include "UObject/UnrealType.h"
#include "ProjectSneak/Public/GAS/SharedAttributeSet.h"

//////////////////////////////////////////////////////////////////////////
// AProjectSneakCharacter

AProjectSneakCharacter::AProjectSneakCharacter()
{
	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(55.f, 96.0f);
		
	// Create a CameraComponent	
	FirstPersonCameraComponent = CreateDefaultSubobject<UCameraComponent>(TEXT("FirstPersonCamera"));
	FirstPersonCameraComponent->SetupAttachment(GetCapsuleComponent());
	FirstPersonCameraComponent->SetRelativeLocation(FVector(-10.f, 0.f, 60.f)); // Position the camera
	FirstPersonCameraComponent->bUsePawnControlRotation = true;

	//Add the ability system comp
	AbilitySystemComponent = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystemComponent"));
	AbilitySystemComponent->SetIsReplicated(true);
	AbilitySystemComponent->SetReplicationMode(GASRepMode);

	//Add the attribute set
	SharedAttributeSet = CreateDefaultSubobject<USharedAttributeSet>(TEXT("SharedAttributeSet"));
}

void AProjectSneakCharacter::BeginPlay()
{
	// Call the base class  
	Super::BeginPlay();

	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		BaseWalkSpeed = MoveComp->MaxWalkSpeed;
	}

	if (AbilitySystemComponent && HasAuthority()) {
		if (const UGameplayEffect* Effect = DefaultAttributesEffect.GetDefaultObject())
		{
			FGameplayEffectContextHandle Context = AbilitySystemComponent->MakeEffectContext();
			Context.AddSourceObject(this);
			AbilitySystemComponent->ApplyGameplayEffectToSelf(Effect, 1.0f, Context);
		}

	}
	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->GetGameplayAttributeValueChangeDelegate(USharedAttributeSet::GetSpeedMultiplierAttribute())
			.AddUObject(this, &AProjectSneakCharacter::OnMoveSpeedChanged);

		ApplyRunSpeed(bRunning);
	}
}

void AProjectSneakCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Noise generation while *actually moving* and running
	if (HasAuthority() && bRunning)
	{
		const float Speed2D = GetVelocity().Size2D();
		if (Speed2D > 5.0f) // small deadzone so standing still doesn't spam noise
		{
			// "Noise per second" => integrate over time
			AddNoise(RunNoisePerSecond * DeltaSeconds);
		}
	}
}

void AProjectSneakCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProjectSneakCharacter, bRunningRep);
	DOREPLIFETIME(AProjectSneakCharacter, ReplicatedLookPitch);
	DOREPLIFETIME(AProjectSneakCharacter, BoostedJumpVelocity);

	DOREPLIFETIME(AProjectSneakCharacter, GemCount);
	DOREPLIFETIME(AProjectSneakCharacter, CoinCount);
	DOREPLIFETIME(AProjectSneakCharacter, PendingRunCoins);
	DOREPLIFETIME(AProjectSneakCharacter, KeyCount);
}

/// <summary>
/// Neck bend
/// </summary>

float AProjectSneakCharacter::MakeNeckBendPitch(float RawPitch) const
{
	return FMath::Clamp(-FRotator::NormalizeAxis(RawPitch), -60.f, 60.f);
}

void AProjectSneakCharacter::Server_SetLookPitch_Implementation(float NewPitch)
{
	ReplicatedLookPitch = MakeNeckBendPitch(NewPitch);
}

/// <summary>
/// Run Code
/// </summary>

float AProjectSneakCharacter::GetMaxWalkSpeed()
{
	return GetCharacterMovement()->MaxWalkSpeed;
}

void AProjectSneakCharacter::RequestSwitchCharacter_Implementation(EPlayerClass character)
{
	if (character > EPlayerClass::Enforcer || FRunRosterCheckpoint::IsGhost(*this))
	{
		return;
	}
	const auto* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (State && State->IsDungeonRun())
	{
		// The owning profile supplies its initial class once during possession.
		if (bDungeonClassChosen || GetGameTimeSinceCreation() > 5.f || State->IsRunRewardFinalized())
		{
			return;
		}
		bDungeonClassChosen = true;
	}
	SwitchCharacter(character);
}

void AProjectSneakCharacter::SwitchCharacter_Implementation(EPlayerClass character)
{
	if (character > EPlayerClass::Enforcer)
	{
		return;
	}

	if (APSPlayerState* State = GetPlayerState<APSPlayerState>())
	{
		State->OnSwitchCharacter(*this, character);
	}
	else
	{
		characterClass = character;
		if (UCardHolder* CardHolder = GetComponentByClass<UCardHolder>())
		{
			CardHolder->OnSwitchCharacter(character);
		}
	}

	OnSwitchCharacter(character);
}

void AProjectSneakCharacter::Server_SetRunning_Implementation(bool bNewRunning)
{
	bRunningRep = bNewRunning;
	bRunning = bNewRunning;
	ApplyRunSpeed(bNewRunning);
}

void AProjectSneakCharacter::OnRep_Running()
{
	bRunning = bRunningRep;
	ApplyRunSpeed(bRunningRep);
}

void AProjectSneakCharacter::ApplyRunSpeed(bool bEnable)
{
	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		float SpeedMultiplier = 1.0f;
		if (SharedAttributeSet)
		{
			SpeedMultiplier = SharedAttributeSet->SpeedMultiplier.GetCurrentValue();
		}
		if (BaseWalkSpeed <= 0.0f)
		{
			BaseWalkSpeed = MoveComp->MaxWalkSpeed;
		}

		MoveComp->MaxWalkSpeed = bEnable ? (BaseWalkSpeed * RunMultiplier * SpeedMultiplier) : (BaseWalkSpeed * SpeedMultiplier);
	}
}

void AProjectSneakCharacter::StartRun(const FInputActionValue&)
{
	if (!bMoveInputEnabled)
	{
		return;
	}

	// instant local feel
	bRunning = true;
	ApplyRunSpeed(true);

	// tell server (authority)
	if (!HasAuthority())
		Server_SetRunning(true);
	else
		bRunningRep = true;
}

void AProjectSneakCharacter::StopRun(const FInputActionValue&)
{
	bRunning = false;
	ApplyRunSpeed(false);

	if (!HasAuthority())
		Server_SetRunning(false);
	else
		bRunningRep = false;
}

/// <summary>
/// End
/// </summary>

void AProjectSneakCharacter::BindASCStateDelegates()
{
	if (!AbilitySystemComponent) return;

	// caches specific TAG if TAG exists
	if (!MovementBlockedTag.IsValid())
	{
		MovementBlockedTag = FGameplayTag::RequestGameplayTag(FName("State.Stun"));
	}

	//Add event for when TAG is added 
	AbilitySystemComponent
		->RegisterGameplayTagEvent(MovementBlockedTag, EGameplayTagEventType::NewOrRemoved)
		.AddUObject(this, &AProjectSneakCharacter::OnMovementBlockedTagChanged);

	// call function once with current count to set initial state correctly
	OnMovementBlockedTagChanged(MovementBlockedTag, AbilitySystemComponent->GetTagCount(MovementBlockedTag));
}

void AProjectSneakCharacter::OnMovementBlockedTagChanged(const FGameplayTag Tag, int32 NewCount)
{
	const bool bBlocked = (NewCount > 0);

	SetCharacterControlEnabled(!bBlocked);

	if (bBlocked)
	{
		if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
		{
			MoveComp->StopMovementImmediately();
		}
	}
}


//////////////////////////////////////////////////////////////////////////// Input

void AProjectSneakCharacter::SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent)
{
	if (GetNetMode() == NM_Standalone && UGameplayStatics::GetCurrentLevelName(this) == TEXT("Lvl_TutoHub"))
	{
		PlayerInputComponent->BindKey(EKeys::F8, IE_Pressed, this, &ThisClass::ToggleLocalProfiles);
		PlayerInputComponent->BindKey(EKeys::Gamepad_RightThumbstick, IE_Pressed, this, &ThisClass::ToggleLocalProfiles);
	}

	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = CastChecked<UEnhancedInputComponent>(PlayerInputComponent))
	{
		//Jumping
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Triggered, this, &AProjectSneakCharacter::StartJump);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &AProjectSneakCharacter::StopJump);

		//Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AProjectSneakCharacter::Move);

		//Running
		EnhancedInputComponent->BindAction(RunAction, ETriggerEvent::Started, this, &AProjectSneakCharacter::StartRun);
		EnhancedInputComponent->BindAction(RunAction, ETriggerEvent::Completed, this, &AProjectSneakCharacter::StopRun);
		EnhancedInputComponent->BindAction(RunAction, ETriggerEvent::Canceled, this, &AProjectSneakCharacter::StopRun);

		//Looking
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &AProjectSneakCharacter::Look);
	}
}

void AProjectSneakCharacter::PawnClientRestart()
{
	Super::PawnClientRestart();
	APlayerController* PlayerController = Cast<APlayerController>(GetController());
	const ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
	if (!LocalPlayer)
	{
		return;
	}
	if (UEnhancedInputLocalPlayerSubsystem* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);
		Input && DefaultMappingContext && !Input->HasMappingContext(DefaultMappingContext))
	{
		Input->AddMappingContext(DefaultMappingContext, 0);
	}
	const FPlayerOptionSettings Options = UPSOptionsSave::LoadOptions(LocalPlayer->GetControllerId());
	SetMouseSensitivity(Options.GetMouseSensitivitySliderValue());
	if (APSPlayerState* State = PlayerController->GetPlayerState<APSPlayerState>())
	{
		State->RestoreOwningClientDeck();
	}

	if (!LocalProfileWidget
		&& GetNetMode() == NM_Standalone && UGameplayStatics::GetCurrentLevelName(this) == TEXT("Lvl_TutoHub"))
	{
		LocalProfileWidget = CreateWidget<ULocalProfileWidget>(PlayerController);
		if (LocalProfileWidget)
		{
			LocalProfileWidget->AddToPlayerScreen(90);
		}
	}
}

void AProjectSneakCharacter::UnPossessed()
{
	// Death can replace the pawn before the owning client plays its death cards.
	if (HasAuthority() && !RunArtifactCards.IsEmpty() && GetWorld())
	{
		RunArtifactCards.Reset();
		if (UArtifactRecovery* Recovery = GetWorld()->GetSubsystem<UArtifactRecovery>())
		{
			Recovery->ForgetPickup(*this, true);
		}
	}
	if (LocalProfileWidget)
	{
		LocalProfileWidget->RemoveFromParent();
		LocalProfileWidget = nullptr;
	}
	Super::UnPossessed();
}

void AProjectSneakCharacter::ToggleLocalProfiles()
{
	if (LocalProfileWidget)
	{
		LocalProfileWidget->Toggle();
	}
}

bool AProjectSneakCharacter::CloseLocalProfilePicker()
{
	if (!LocalProfileWidget || !LocalProfileWidget->IsPickerOpen())
	{
		return false;
	}
	LocalProfileWidget->Toggle();
	return true;
}

UAbilitySystemComponent* AProjectSneakCharacter::GetAbilitySystemComponent() const
{
	return AbilitySystemComponent;
}


void AProjectSneakCharacter::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->InitAbilityActorInfo(this, this);
		BindASCStateDelegates();
	}
}

void AProjectSneakCharacter::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->InitAbilityActorInfo(this, this);
		BindASCStateDelegates();
	}
}

void AProjectSneakCharacter::Move(const FInputActionValue& Value)
{
	if (!bMoveInputEnabled || Controller == nullptr)
	{
		return;
	}

	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	AddMovementInput(GetActorForwardVector(), MovementVector.Y);
	AddMovementInput(GetActorRightVector(), MovementVector.X);
}

void AProjectSneakCharacter::Look(const FInputActionValue& Value)
{
	if (!bLookInputEnabled || Controller == nullptr)
	{
		return;
	}

	FVector2D LookAxisVector = Value.Get<FVector2D>();

	AddControllerYawInput(LookAxisVector.X * MouseSensitivity);
	AddControllerPitchInput(LookAxisVector.Y * MouseSensitivity);

	const float NeckPitch = MakeNeckBendPitch(Controller->GetControlRotation().Pitch);

	if (HasAuthority())
	{
		ReplicatedLookPitch = NeckPitch;
	}
	else
	{
		Server_SetLookPitch(Controller->GetControlRotation().Pitch);
	}
}

void AProjectSneakCharacter::AddAlert(float NewAlert)
{
	if (HasAuthority())
	{
		if (UDifficultySubsystem* DifficultySubsystem = GetWorld()->GetSubsystem<UDifficultySubsystem>())
		{
			DifficultySubsystem->AddAlert(NewAlert);
		}
	}
}

void AProjectSneakCharacter::AddDisturbance(float NewDisturbance)
{
	if (HasAuthority())
	{
		if (UDifficultySubsystem* DifficultySubsystem = GetWorld()->GetSubsystem<UDifficultySubsystem>())
		{
			DifficultySubsystem->AddDisturbance(NewDisturbance);
		}
	}
}

void AProjectSneakCharacter::ApplyNoiseDampening(float ReductionFraction, float DurationSeconds)
{
	if (!HasAuthority())
	{
		return;
	}

	const UWorld* World = GetWorld();
	if (!World || !FMath::IsFinite(ReductionFraction) || ReductionFraction <= 0.f
		|| !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.f)
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	const FNoiseDampening NewEffect{FMath::Min(ReductionFraction, 1.f), Now + DurationSeconds};
	NoiseDampeningEffects.RemoveAll([Now, NewEffect](const FNoiseDampening& Effect)
	{
		return Effect.ExpiresAtSeconds <= Now || (Effect.ReductionFraction <= NewEffect.ReductionFraction
			&& Effect.ExpiresAtSeconds <= NewEffect.ExpiresAtSeconds);
	});
	NoiseDampeningEffects.Add(NewEffect);
}

void AProjectSneakCharacter::ApplyJumpBoost(float JumpVelocity, float DurationSeconds)
{
	const UWorld* World = GetWorld();
	if (!HasAuthority() || !World || !FMath::IsFinite(JumpVelocity) || JumpVelocity <= 0.f
		|| !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.f)
	{
		return;
	}
	JumpBoosts.Add({ JumpVelocity, World->GetTimeSeconds() + DurationSeconds });
	RefreshJumpBoost();
}

void AProjectSneakCharacter::RefreshJumpBoost()
{
	const double Now = GetWorld()->GetTimeSeconds();
	JumpBoosts.RemoveAll([Now](const FJumpBoost& Boost) { return Boost.ExpiresAtSeconds <= Now; });

	float Strongest = 0.f;
	double NextExpiry = TNumericLimits<double>::Max();
	for (const FJumpBoost& Boost : JumpBoosts)
	{
		Strongest = FMath::Max(Strongest, Boost.JumpVelocity);
		NextExpiry = FMath::Min(NextExpiry, Boost.ExpiresAtSeconds);
	}
	BoostedJumpVelocity = Strongest;
	OnRep_BoostedJumpVelocity();
	ForceNetUpdate();

	if (JumpBoosts.IsEmpty())
	{
		GetWorldTimerManager().ClearTimer(JumpBoostTimer);
	}
	else
	{
		GetWorldTimerManager().SetTimer(JumpBoostTimer, this, &AProjectSneakCharacter::RefreshJumpBoost,
			FMath::Max(0.01f, static_cast<float>(NextExpiry - Now)), false);
	}
}

void AProjectSneakCharacter::OnRep_BoostedJumpVelocity()
{
	const float Normal = GetClass()->GetDefaultObject<AProjectSneakCharacter>()->GetCharacterMovement()->JumpZVelocity;
	GetCharacterMovement()->JumpZVelocity = BoostedJumpVelocity > 0.f ? BoostedJumpVelocity : Normal;
}

void AProjectSneakCharacter::AddNoise(float NoiseDelta)
{
	UWorld* World = GetWorld();
	if (!HasAuthority() || !World || !FMath::IsFinite(NoiseDelta) || NoiseDelta <= 0.f)
	{
		return;
	}

	float Reduction = 0.f;
	const double Now = World->GetTimeSeconds();
	// Keep each card's expiry so a shorter effect cannot extend another card's reduction.
	for (const FNoiseDampening& Effect : NoiseDampeningEffects)
	{
		if (Effect.ExpiresAtSeconds > Now)
		{
			Reduction = FMath::Max(Reduction, Effect.ReductionFraction);
		}
	}
	if (UDifficultySubsystem* DifficultySubsystem = World->GetSubsystem<UDifficultySubsystem>())
	{
		DifficultySubsystem->AddNoise(NoiseDelta * (1.f - Reduction));
	}
}

void AProjectSneakCharacter::FireProjectilePressed()
{
	if (!EquippedProjectileDef) return;

	// Always route spawning to server
	if (HasAuthority())
	{
		SpawnProjectile_Server(EquippedProjectileDef);
	}
	else
	{
		Server_FireProjectile(EquippedProjectileDef);
	}
}

void AProjectSneakCharacter::Server_FireProjectile_Implementation(UProjectileDefinition* Definition)
{
	// A guest chooses when to fire, never what. Only the equipped projectile is accepted.
	if (!Definition || Definition != EquippedProjectileDef)
	{
		return;
	}
	SpawnProjectile_Server(Definition);
}

void AProjectSneakCharacter::SpawnProjectile_Server(UProjectileDefinition* Definition)
{
	if (!HasAuthority() || !Definition || !Definition->ProjectileActorClass) return;

	UWorld* World = GetWorld();
	if (!World) return;

	// Use control rotation so server matches what the player aimed
	const FRotator AimRot = Controller ? Controller->GetControlRotation() : GetActorRotation();

	const FVector SpawnLoc =
		FirstPersonCameraComponent
		? (FirstPersonCameraComponent->GetComponentLocation() + AimRot.RotateVector(MuzzleOffset))
		: (GetActorLocation() + AimRot.RotateVector(MuzzleOffset));

	FTransform SpawnTM(AimRot, SpawnLoc);

	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.Instigator = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// IMPORTANT: deferred spawn so we can set Definition before BeginPlay/replication
	AActor* Spawned = World->SpawnActorDeferred<AActor>(Definition->ProjectileActorClass, SpawnTM, this, this, Params.SpawnCollisionHandlingOverride);
	if (!Spawned) return;

	// Pass config to projectile (see Section 2 for the projectile-side API)
	if (Spawned->GetClass()->ImplementsInterface(UProjectileConfigurable::StaticClass()))
	{
		IProjectileConfigurable::Execute_InitializeFromDefinition(Spawned, Definition, this);
	}

	UGameplayStatics::FinishSpawningActor(Spawned, SpawnTM);
}


void AProjectSneakCharacter::SetGemCount(int32 value)
{
	if (HasAuthority())
	{
		GemCount = FMath::Max(0, value);
		OnRep_GemCount();
		ForceNetUpdate();
		return;
	}
}

void AProjectSneakCharacter::ChangeGemCount(int32 AdditionalCount)
{
	if (HasAuthority())
	{
		GemCount = static_cast<int32>(FMath::Clamp<int64>(int64(GemCount) + AdditionalCount, 0, MAX_int32));
		OnRep_GemCount();
		ForceNetUpdate();
		return;
	}
}

int32 AProjectSneakCharacter::GetGemCount()
{
	return GemCount;
}

void AProjectSneakCharacter::SetCoinCount(int32 value)
{
	if (HasAuthority())
	{
		CoinCount = FMath::Max(0, value);
		OnRep_CoinCount();
		ForceNetUpdate();
		return;
	}
}

void AProjectSneakCharacter::ChangeCoinCount(int32 AdditionalCount)
{
	if (HasAuthority())
	{
		CoinCount = static_cast<int32>(FMath::Clamp<int64>(int64(CoinCount) + AdditionalCount, 0, MAX_int32));
		OnRep_CoinCount();
		ForceNetUpdate();
		return;
	}
}

void AProjectSneakCharacter::CollectRunCoins(int32 AdditionalCount)
{
	if (!HasAuthority() || AdditionalCount <= 0)
	{
		return;
	}

	AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>();
	if (State && State->IsDungeonRun())
	{
		APSPlayerState* SneakState = GetPlayerState<APSPlayerState>();
		if (!SneakState || State->IsRunRewardFinalized())
		{
			return;
		}
		PendingRunCoins = State->CollectRunCoins(*SneakState, AdditionalCount);
	}
	else if (UGameplayStatics::GetCurrentLevelName(this) == TEXT("Lvl_Dungeon_Tutorial"))
	{
		// Practice loot is visible on top of the local bank, but has no run payout.
		PendingRunCoins = static_cast<int32>(FMath::Min<int64>(int64(PendingRunCoins) + AdditionalCount, MAX_int32));
	}
	else
	{
		ChangeCoinCount(AdditionalCount);
		return;
	}
	OnRep_CoinCount();
	ForceNetUpdate();
}

void AProjectSneakCharacter::ApplySettledRunWallet(int32 Coins, int32 Gems)
{
	CoinCount = Coins;
	GemCount = Gems;
	PendingRunCoins = 0;
	OnRep_CoinCount();
	OnRep_GemCount();
	if (HasAuthority())
	{
		ForceNetUpdate();
	}
}

int32 AProjectSneakCharacter::GetCoinCount()
{
	const APSPlayerState* State = GetPlayerState<APSPlayerState>();
	const int32 Bank = State ? State->GetLocalBankOr(CoinCount) : CoinCount;
	return static_cast<int32>(FMath::Min<int64>(int64(Bank) + PendingRunCoins, MAX_int32));
}

void AProjectSneakCharacter::ChangeKeyCount(int32 AdditionalCount)
{
	if (HasAuthority())
	{
		KeyCount = static_cast<int32>(FMath::Clamp<int64>(int64(KeyCount) + AdditionalCount, 0, MAX_int32));
		OnRep_KeyCount();
		ForceNetUpdate();
		return;
	}
}

int32 AProjectSneakCharacter::GetKeyCount()
{
	return KeyCount;
}

namespace
{
	// The authored pickup updates the panel itself. Restoring a profile or granting
	// practice coins directly doesn't run that Blueprint, so use the same HUD events.
	void UpdatePracticeCounter(AProjectSneakCharacter& Pawn, FName EventName, int32 Value)
	{
		APlayerController* PC = Cast<APlayerController>(Pawn.GetController());
		if (!PC || !PC->IsLocalController() || PC->GetPawn() != &Pawn
			|| UGameplayStatics::GetCurrentLevelName(&Pawn) != TEXT("Lvl_Dungeon_Tutorial"))
		{
			return;
		}
		UFunction* Event = PC->FindFunction(EventName);
		if (Event && Event->NumParms == 1 && Event->ParmsSize == sizeof(Value)
			&& CastField<FIntProperty>(Event->ChildProperties))
		{
			PC->ProcessEvent(Event, &Value);
		}
	}
}

void AProjectSneakCharacter::OnRep_GemCount()
{
	UpdatePracticeCounter(*this, TEXT("SetGems"), GetGemCount());
}

void AProjectSneakCharacter::OnRep_CoinCount()
{
	UpdatePracticeCounter(*this, TEXT("SetCoins"), GetCoinCount());
}

void AProjectSneakCharacter::OnRep_KeyCount()
{
	
}

void AProjectSneakCharacter::SwapLifeState(APlayerController* player)
{
	if (!HasAuthority() || GetNetMode() == NM_Client || IsActorBeingDestroyed() || bSwappingLifeState
		|| !OtherLifeState || !IsValid(player) || player != GetController() || player->GetPawn() != this)
	{
		return;
	}

	TGuardValue<bool> SwapInProgress(bSwappingLifeState, true);
	// Leave room for the replacement capsule at the same location while respecting world collision.
	const bool bHadCollision = GetActorEnableCollision();
	SetActorEnableCollision(false);

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = player;
	SpawnParams.OverrideLevel = GetLevel();
	AProjectSneakCharacter* Replacement = GetWorld()->SpawnActor<AProjectSneakCharacter>(
		OtherLifeState, GetActorLocation(), GetActorRotation(), SpawnParams);
	if (IsValid(Replacement) && IsValid(player) && player->GetPawn() == this)
	{
		Replacement->ApplySettledRunWallet(CoinCount, GemCount);
		Replacement->PendingRunCoins = PendingRunCoins;
		player->Possess(Replacement);
		if (IsValid(Replacement) && IsValid(player) && player->GetPawn() == Replacement
			&& Replacement->GetController() == player)
		{
			Destroy();
			if (AProjectSneakGameStateBase* State = GetWorld()->GetGameState<AProjectSneakGameStateBase>(); State && State->IsDungeonRun())
			{
				// Let the death handler finish its possession and HUD updates first.
				GetWorldTimerManager().SetTimerForNextTick(State, &AProjectSneakGameStateBase::CheckForPartyWipe);
			}
			return;
		}
	}

	if (IsValid(Replacement))
	{
		Replacement->Destroy();
	}
	if (IsValid(this))
	{
		SetActorEnableCollision(bHadCollision);
		if (IsValid(player) && !player->GetPawn() && !GetController())
		{
			player->Possess(this);
		}
	}
}


void AProjectSneakCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// A lethal hit can remove the pawn before its hit effect finishes. Stop the
	// owned cue animations before OnDestroyed returns those actors to the pool.
	if (EndPlayReason == EEndPlayReason::Destroyed)
	{
		for (AActor* Child : Children)
		{
			if (IsValid(Child) && Child->IsA<AGameplayCueNotify_Actor>())
			{
				TInlineComponentArray<UTimelineComponent*> Timelines(Child);
				for (UTimelineComponent* Timeline : Timelines)
				{
					if (IsValid(Timeline))
					{
						Timeline->Stop();
					}
				}
			}
		}
	}
	FinishPipeTravel();
	ClearPipeOverlay();
	if (LocalProfileWidget)
	{
		LocalProfileWidget->RemoveFromParent();
		LocalProfileWidget = nullptr;
	}
	Super::EndPlay(EndPlayReason);
}

void AProjectSneakCharacter::OnMoveSpeedChanged(const FOnAttributeChangeData& Data)
{
	ApplyRunSpeed(bRunning);
}

void AProjectSneakCharacter::SetMouseSensitivity(float Value)
{
	MouseSensitivity = Value * FPlayerOptionSettings::MouseSensitivityScale;
}

void AProjectSneakCharacter::SetMoveInputEnabled(bool bEnabled)
{
	bMoveInputEnabled = bEnabled;

	if (!bMoveInputEnabled)
	{
		bRunning = false;
		ApplyRunSpeed(false);

		if (HasAuthority())
		{
			bRunningRep = false;
		}
		else if (IsLocallyControlled())
		{
			Server_SetRunning(false);
		}
	}
}

void AProjectSneakCharacter::SetLookInputEnabled(bool bEnabled)
{
	bLookInputEnabled = bEnabled;
}

void AProjectSneakCharacter::SetCharacterControlEnabled(bool bEnabled)
{
	SetMoveInputEnabled(bEnabled);
	SetLookInputEnabled(bEnabled);
}

void AProjectSneakCharacter::SetMoveAndLookInputEnabled(bool bMoveEnabled, bool bLookEnabled)
{
	SetMoveInputEnabled(bMoveEnabled);
	SetLookInputEnabled(bLookEnabled);
}

void AProjectSneakCharacter::StartJump(const FInputActionValue&)
{
	if (!bMoveInputEnabled)
	{
		return;
	}

	Jump();
}

void AProjectSneakCharacter::StopJump(const FInputActionValue&)
{
	StopJumping();
}
