#pragma once

#include "CoreMinimal.h"
#include "PlayerSettingsTypes.h"

class APSPlayerState;
class AProjectSneakCharacter;

// Gem value of the artifacts carried out of a run. Secured when extraction is
// requested, so waiting for a reconnect can neither lose the bonus nor pay it twice.
struct FRunArtifactBonus
{
	void Secure(const FString& CarrierKey, const FGuid& CardId, int32 Gems);
	int64 GetTotal() const;
	int64 GetCarried(const FString& CarrierKey) const;
	void Reset() { Artifacts.Reset(); }

private:
	struct FEntry
	{
		FString CarrierKey;
		int32 Gems = 0;
	};
	TMap<FGuid, FEntry> Artifacts;
};

// Authoritative, retained for the duration of one dungeon. Array position fixes
// which original seat receives a remainder even when controllers are replaced.
struct FRunRosterCheckpoint
{
	FString Key;
	int32 Bank = 0;
	int32 Gems = 0;
	int32 Keys = 0;
	float Health = 0.f;
	float Shield = 0.f;
	EPlayerClass Character = EPlayerClass::Default;
	bool bDead = false;
	bool bEligible = false;
	bool bHasVitals = false;

	// Local-only bookkeeping. Never transfer a controller, pawn or world pointer.
	TWeakObjectPtr<APSPlayerState> BoundState;
	double BindTime = 0;
	double ReturnDeadline = 0;
	bool IsAwaitingReturn(double Now) const { return !BoundState.IsValid() && ReturnDeadline > Now; }
	struct FDampening
	{
		float Fraction;
		double Expiry;
	};
	TArray<FDampening> Dampening;
	bool bPendingRestore = false;
	bool bCardsBound = false;
	void Capture(AProjectSneakCharacter& Pawn);
	void Restore(AProjectSneakCharacter& Pawn, int32 PendingCoins) const;
	static bool IsGhost(const AProjectSneakCharacter& Pawn);
};
