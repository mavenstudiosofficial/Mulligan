#pragma once

#include "CoreMinimal.h"
#include "PlayerSettingsTypes.h"

/** Reads and writes one player profile, always keeping the last readable copy beside it. */
namespace ProfileFile
{
	enum class EReadResult : uint8
	{
		Missing,
		Loaded,
		/** The profile was damaged and OutSave came from its backup. */
		Recovered,
		/** Neither the profile nor a backup can be read. The files are left untouched. */
		Damaged
	};

	FString GetBackupSlot(const FString& Slot);
	EReadResult Read(const FString& Slot, FPlayerSave& OutSave);
	bool Write(const FString& Slot, const FPlayerSave& PlayerSave);
}
