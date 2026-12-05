// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// DMX addresses, the part of verify_dmx_library and patch_dmx_fixtures that never touches the engine. A universe holds
// channels 1 to 512; a fixture patch takes Footprint consecutive channels from its starting address and may not run
// past 512 or share a channel with another patch in the same universe. Patching places the patches that have no
// address yet in the order given (so a rig's fixtures stay in sequence for the console), each at the first gap that
// holds it in the earliest universe at or after the one asked for, around the patches already fixed; a gap search over
// sorted intervals, so the result is the tightest first fit and never moves a fixed patch.
namespace McpDmxPatch
{
constexpr int32 UniverseChannels = 512;

struct FPatch
{
	FString Name;
	int32 Universe = 1;
	int32 Address = 0;        // 1-512, 0 = not patched yet
	int32 Footprint = 1;      // channels the fixture's active mode uses
	bool bUnusable = false;   // an existing patch with no fixture type or mode: it takes no channels, so neither Check
	                          // nor Assign looks at it
};

struct FClash
{
	int32 A = INDEX_NONE;     // patch indices
	int32 B = INDEX_NONE;     // INDEX_NONE: A alone is wrong (it runs past channel 512, or has no channels)
	int32 Universe = 0;
	int32 FirstChannel = 0;   // the first channel both use, or the first past 512
	int32 Channels = 0;       // how many they share
};

/** Every shared channel range and every patch that runs past 512, in universe order. */
TArray<FClash> Check(const TArray<FPatch>& Patches);

/** Gives each unpatched usable patch (Address 0) an address, leaving unusable ones as they are; false (and OutError) when one cannot fit before MaxUniverse. */
bool Assign(TArray<FPatch>& Patches, int32 FirstUniverse, int32 MaxUniverse, FString& OutError);
} // namespace McpDmxPatch
