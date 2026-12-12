// Copyright (c) 2025 EngineWire Contributors
// The worlds probes are built in (McpNavProbe.h), kept from probe to probe and opened and closed on the game thread
// (McpNavProbeWorld.cpp).
#pragma once
#include "CoreMinimal.h"
class UWorld;
namespace McpNavProbe {
// A world for one probe, initialised and empty, in a world context of its own and held from the garbage collector; null
// when the engine made none.
UWorld *OpenWorld();
// Empties a world OpenWorld gave of what the probe added (its actors and navigation system) and keeps it for the next.
void CloseWorld(UWorld *World);
} // namespace McpNavProbe
