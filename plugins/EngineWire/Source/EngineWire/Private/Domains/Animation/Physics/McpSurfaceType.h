// Copyright (c) 2025 EngineWire Contributors
// A physical surface type as a request names it, for every tool that takes one (create_physical_material's
// surfaceType, compile_stealth's surfaceLoudness): Default, SurfaceType1..62, its index, or the project's name for it
// (Project Settings > Physics > Physical Surface).
#pragma once

#include "CoreMinimal.h"

namespace McpSurfaceTypes {
// The EPhysicalSurface index Key names (0 Default .. 62), or INDEX_NONE.
ENGINEWIRE_API int32 Index(const FString &Key);
// The project's name for surface Index, else SurfaceTypeN (Default for 0).
ENGINEWIRE_API FString Name(int32 Index);
} // namespace McpSurfaceTypes
