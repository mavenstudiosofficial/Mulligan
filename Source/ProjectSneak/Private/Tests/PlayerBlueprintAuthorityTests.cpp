#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ProjectSneakCharacter.h"
#include "UObject/Class.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerBlueprintAuthorityTest, "MulliganKeep.Gameplay.Character.BlueprintAuthority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FPlayerBlueprintAuthorityTest::RunTest(const FString& Parameters)
{
	const UClass* Player = LoadClass<AProjectSneakCharacter>(nullptr,
		TEXT("/Game/ProjectSneak/Blueprints/Player/BP_Player.BP_Player_C"));
	if (!TestNotNull(TEXT("The playable character Blueprint loads"), Player))
	{
		return false;
	}

	// Card effects and pickups still need these local handlers on the server.
	// Their historical names must not turn them back into guest-callable RPCs.
	for (const TCHAR* Name : {TEXT("SpawnOnActor"), TEXT("SpawnRandom"), TEXT("Server_SpawnOnActor"),
		TEXT("Server_SpawnRandom"), TEXT("SERVER_KeyCollected"), TEXT("StartEscapeSequence")})
	{
		const UFunction* Handler = Player->FindFunctionByName(FName(Name));
		if (TestNotNull(FString::Printf(TEXT("%s is still available to gameplay"), Name), Handler))
		{
			TestFalse(FString::Printf(TEXT("%s cannot be sent across the network"), Name),
				Handler->HasAnyFunctionFlags(FUNC_Net | FUNC_NetServer));
		}
	}
	TestNull(TEXT("Guests cannot start the escape sequence by bypassing artifact interaction"),
		Player->FindFunctionByName(TEXT("Server_StartEscapeSequence")));
	return true;
}

#endif
