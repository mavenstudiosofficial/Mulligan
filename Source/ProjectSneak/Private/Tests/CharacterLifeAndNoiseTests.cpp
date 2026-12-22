#if WITH_DEV_AUTOMATION_TESTS
#include "RunRoster.h"

#include "Engine/Engine.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProjectSneakCharacter.h"
#include "PSGameState/ProjectSneakGameStateBase.h"
#include "SubSystems/UDifficultySubsystem.h"
#include "TimerManager.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTutorialCoinTest, "MulliganKeep.Gameplay.Character.TutorialCoins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FTutorialCoinTest::RunTest(const FString& Parameters)
{
	const FString PackageName = FString::Printf(TEXT("/Temp/%s/Lvl_Dungeon_Tutorial"), *FGuid::NewGuid().ToString());
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, CreatePackage(*PackageName));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AProjectSneakCharacter* Pawn = World->SpawnActor<AProjectSneakCharacter>();
	if (!TestNotNull(TEXT("Practice pawn"), Pawn))
	{
		return false;
	}
	Pawn->SetCoinCount(723);
	Pawn->CollectRunCoins(11);
	TestEqual(TEXT("HUD includes the pile"), Pawn->GetCoinCount(), 734);
	Pawn->CollectRunCoins(5);
	Pawn->CollectRunCoins(-1);
	TestEqual(TEXT("Practice pickups accumulate"), Pawn->GetCoinCount(), 739);
	Pawn->CollectRunCoins(MAX_int32);
	TestEqual(TEXT("HUD cannot overflow"), Pawn->GetCoinCount(), MAX_int32);
	TestEqual(TEXT("Practice loot stays out of the bank"), Pawn->GetBankedCoinCount(), 723);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterLifeStateTest, "MulliganKeep.Gameplay.Character.SwapLifeState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCharacterLifeStateTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AProjectSneakCharacter* Pawn = World->SpawnActor<AProjectSneakCharacter>();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	APlayerState* State = World->SpawnActor<APlayerState>();
	if (!TestTrue(TEXT("Swap fixture spawned"), Pawn && Controller && State))
	{
		return false;
	}
	Controller->PlayerState = State;
	Controller->Possess(Pawn);
	Pawn->SetActorTickEnabled(true);
	Pawn->SwapLifeState(Controller);
	TestTrue(TEXT("A missing class preserves the visible, ticking, collidable pawn"),
		Controller->GetPawn() == Pawn && !Pawn->IsHidden() && Pawn->GetActorEnableCollision() && Pawn->IsActorTickEnabled());

	Pawn->OtherLifeState = AProjectSneakCharacter::StaticClass();
	Pawn->SwapLifeState(nullptr);
	TestTrue(TEXT("A missing controller leaves the pawn intact"), Controller->GetPawn() == Pawn && Pawn->GetActorEnableCollision());

	// Force a second capsule into the spot. Rejecting overlaps makes the engine return null from SpawnActor.
	FActorSpawnParameters BlockerParams;
	BlockerParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AProjectSneakCharacter* Blocker = World->SpawnActor<AProjectSneakCharacter>(
		AProjectSneakCharacter::StaticClass(), Pawn->GetActorLocation(), Pawn->GetActorRotation(), BlockerParams);
	if (!TestNotNull(TEXT("Spawn blocker exists"), Blocker))
	{
		return false;
	}
	{
		TGuardValue<ESpawnActorCollisionHandlingMethod> RejectOverlap(
			GetMutableDefault<AProjectSneakCharacter>()->SpawnCollisionHandlingMethod,
			ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding);
		Pawn->SwapLifeState(Controller);
	}
	if (!TestTrue(TEXT("Blocked spawn restores the original pawn and collision"), IsValid(Pawn)
		&& Controller->GetPawn() == Pawn && Pawn->GetActorEnableCollision() && !Pawn->IsHidden() && Pawn->IsActorTickEnabled()))
	{
		return false;
	}
	Blocker->Destroy();

	// A spectator-only player controller refuses possession, after the replacement has spawned.
	State->SetIsOnlyASpectator(true);
	Pawn->SwapLifeState(Controller);
	int32 PawnCount = 0;
	for (TActorIterator<AProjectSneakCharacter> It(World); It; ++It)
	{
		++PawnCount;
	}
	TestEqual(TEXT("A rejected replacement leaves no extra pawn"), PawnCount, 1);
	TestTrue(TEXT("The original controller and collision survive a failed possession"),
		Controller->GetPawn() == Pawn && Pawn->GetController() == Controller && Pawn->GetActorEnableCollision());

	State->SetIsOnlyASpectator(false);
	Pawn->SwapLifeState(Controller);
	APawn* Replacement = Controller->GetPawn();
	TestTrue(TEXT("Possession establishes the new pawn's owning controller"),
		IsValid(Replacement) && Replacement != Pawn && Replacement->GetController() == Controller && Replacement->GetOwner() == Controller);
	TestFalse(TEXT("The replaced pawn was destroyed"), IsValid(Pawn));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterSprintNoiseTest, "MulliganKeep.Gameplay.Character.SprintNoise",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCharacterSprintNoiseTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AProjectSneakGameStateBase* State = World->SpawnActor<AProjectSneakGameStateBase>();
	AProjectSneakCharacter* Pawn = World->SpawnActor<AProjectSneakCharacter>();
	if (!TestTrue(TEXT("Sprint fixture spawned"), State && Pawn))
	{
		return false;
	}
	World->SetGameState(State);
	Pawn->bRunning = true;
	Pawn->RunNoisePerSecond = 250.0f;
	Pawn->GetCharacterMovement()->Velocity = FVector(100.0f, 0.0f, 0.0f);
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Pawn->Tick(1.0f / 60.0f);
	}
	TestTrue(TEXT("Two seconds of authoritative sprint generate 500 noise"), FMath::IsNearlyEqual(State->Noise, 500.0f, 0.01f));
	Pawn->GetCharacterMovement()->Velocity = FVector::ZeroVector;
	Pawn->Tick(0.1f);
	TestTrue(TEXT("Standing still generates no sprint noise"), FMath::IsNearlyEqual(State->Noise, 500.0f, 0.01f));

	Pawn->GetCharacterMovement()->Velocity = FVector(100.0f, 0.0f, 0.0f);
	for (ENetRole Role : {ROLE_AutonomousProxy, ROLE_SimulatedProxy})
	{
		Pawn->SetRole(Role);
		Pawn->Tick(0.1f);
		Pawn->AddNoise(7.f);
		Pawn->ApplyNoiseDampening(0.5f, 60.f);
		TestTrue(TEXT("Clients cannot inject noise"), FMath::IsNearlyEqual(State->Noise, 500.f, 0.01f));
		TestTrue(TEXT("Clients cannot grant dampening"), Pawn->NoiseDampeningEffects.IsEmpty());
	}
	Pawn->SetRole(ROLE_Authority);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterDampenTest, "MulliganKeep.Gameplay.Character.Dampen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCharacterDampenTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AProjectSneakGameStateBase* State = World->SpawnActor<AProjectSneakGameStateBase>();
	AProjectSneakCharacter* Player = World->SpawnActor<AProjectSneakCharacter>();
	AProjectSneakCharacter* OtherPlayer = World->SpawnActor<AProjectSneakCharacter>(
		AProjectSneakCharacter::StaticClass(), FVector(500.f, 0.f, 0.f), FRotator::ZeroRotator);
	UDifficultySubsystem* Difficulty = World->GetSubsystem<UDifficultySubsystem>();
	if (!TestTrue(TEXT("The Dampen fixture is ready"), State && Player && OtherPlayer && Difficulty))
	{
		return false;
	}
	World->SetGameState(State);

	Player->ApplyNoiseDampening(0.25f, 0.10f);
	Player->AddNoise(100.f);
	TestEqual(TEXT("Dampen reduces the affected player's noise by 25 percent"), State->Noise, 75.f);
	Player->ApplyNoiseDampening(0.50f, 0.04f);
	FRunRosterCheckpoint SavedSeat;
	SavedSeat.Capture(*Player);
	TestEqual(TEXT("The checkpoint retains both active effects"), SavedSeat.Dampening.Num(), 2);
	Player->NoiseDampeningEffects.Reset();
	SavedSeat.Restore(*Player, 0);
	Player->AddNoise(100.f);
	TestEqual(TEXT("Authoritative noise uses the stronger active reduction once"), State->Noise, 125.f);
	OtherPlayer->AddNoise(100.f);
	Difficulty->AddNoise(100.f);
	TestEqual(TEXT("Other players and environmental noise stay at full strength"), State->Noise, 325.f);

	World->Tick(LEVELTICK_TimeOnly, 0.06f);
	Player->AddNoise(100.f);
	TestEqual(TEXT("When the stronger effect expires the weaker one is still active"), State->Noise, 400.f);
	World->Tick(LEVELTICK_TimeOnly, 0.06f);
	Player->AddNoise(100.f);
	TestEqual(TEXT("Full noise returns after both effects expire"), State->Noise, 500.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterJumpBoostTest, "MulliganKeep.Gameplay.Character.JumpBoost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCharacterJumpBoostTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AProjectSneakCharacter* Player = World->SpawnActor<AProjectSneakCharacter>();
	if (!TestNotNull(TEXT("The jump fixture is ready"), Player))
	{
		return false;
	}
	const float Normal = Player->GetCharacterMovement()->JumpZVelocity;
	auto Jump = [Player]() { return Player->GetCharacterMovement()->JumpZVelocity; };

	Player->ApplyJumpBoost(1000.f, 0.10f);
	TestEqual(TEXT("The boost applies at once"), Jump(), 1000.f);
	TestTrue(TEXT("Its end is scheduled"), World->GetTimerManager().IsTimerActive(Player->JumpBoostTimer));
	// Timers advance once per engine frame, so step the clock and run the scheduled refresh by hand.
	World->Tick(LEVELTICK_TimeOnly, 0.06f);
	Player->ApplyJumpBoost(1000.f, 0.10f);
	World->Tick(LEVELTICK_TimeOnly, 0.06f);
	Player->RefreshJumpBoost();
	TestEqual(TEXT("The first copy expiring leaves the second copy active"), Jump(), 1000.f);
	World->Tick(LEVELTICK_TimeOnly, 0.06f);
	Player->RefreshJumpBoost();
	TestEqual(TEXT("The character's own jump returns after the last copy"), Jump(), Normal);

	Player->SetRole(ROLE_AutonomousProxy);
	Player->ApplyJumpBoost(5000.f, 60.f);
	TestEqual(TEXT("Clients cannot grant themselves a boost"), Jump(), Normal);
	Player->BoostedJumpVelocity = 1000.f;
	Player->OnRep_BoostedJumpVelocity();
	TestEqual(TEXT("A guest predicts with the replicated velocity"), Jump(), 1000.f);
	Player->BoostedJumpVelocity = 0.f;
	Player->OnRep_BoostedJumpVelocity();
	TestEqual(TEXT("A guest returns to the normal jump"), Jump(), Normal);
	Player->SetRole(ROLE_Authority);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterProjectileTest, "MulliganKeep.Gameplay.Character.EquippedProjectile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCharacterProjectileTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AProjectSneakCharacter* Player = World->SpawnActor<AProjectSneakCharacter>();
	if (!TestNotNull(TEXT("The projectile fixture is ready"), Player))
	{
		return false;
	}
	UProjectileDefinition* Equipped = NewObject<UProjectileDefinition>(Player);
	UProjectileDefinition* Other = NewObject<UProjectileDefinition>(Player);
	Equipped->ProjectileActorClass = AStaticMeshActor::StaticClass();
	Other->ProjectileActorClass = AStaticMeshActor::StaticClass();
	auto Shots = [World]()
	{
		int32 Count = 0;
		for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
		{
			++Count;
		}
		return Count;
	};

	Player->Server_FireProjectile_Implementation(Other);
	Player->Server_FireProjectile_Implementation(nullptr);
	TestEqual(TEXT("Nothing fires with nothing equipped"), Shots(), 0);
	Player->EquippedProjectileDef = Equipped;
	Player->Server_FireProjectile_Implementation(Other);
	TestEqual(TEXT("A guest cannot pick a different projectile"), Shots(), 0);
	Player->Server_FireProjectile_Implementation(Equipped);
	TestEqual(TEXT("The equipped projectile still fires"), Shots(), 1);
	return true;
}

#endif
