// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The assets of a delete that the engine would refuse, found before the delete: ObjectTools::DeleteObjects deletes
// nothing at all when one asset of the batch is still referenced in memory (a loaded level's actor, an open editor, a
// subsystem holding it) or by a package outside the batch, and says only "Could not delete". Each one found is taken out
// of Objects (repeatedly, since keeping one keeps what it references in turn) and returned with what holds it.
struct FMcpDeleteBlocker
{
  FString Path;
  TArray<FString> HeldBy;
};

TArray<FMcpDeleteBlocker> McpTakeOutDeleteBlockers(TArray<UObject *> &Objects);
