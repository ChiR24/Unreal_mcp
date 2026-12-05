// Copyright (c) 2025 EngineWire Contributors
//
// The level's foliage as the budget audits count it: shared by core's performance budget and the World pack's
// audit_vegetation, so it lives in core.

#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace McpVegetation
{
/** Every foliage instance in World and the farthest any foliage type in use draws (0 when one never culls). */
ENGINEWIRE_API void MeasureFoliage(UWorld* World, int64& OutInstances, double& OutFarthestCullCm, int32& OutNeverCulled);
} // namespace McpVegetation
