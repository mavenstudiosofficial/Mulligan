#pragma once

#include "CoreMinimal.h"

class UWorld;

// The elected backup receives a complete, versioned frame. A failed capture
// leaves the previous frame untouched while a level is being streamed.
namespace RunCheckpoint
{
    bool Capture(UWorld* World, TArray<uint8>& Out);
    bool Restore(UWorld* World, const TArray<uint8>& Checkpoint);
}
