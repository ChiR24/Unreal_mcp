// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dmx/McpDmxPatch.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UDMXLibrary;
class UEngineWireSubsystem;

// DMX libraries (manage_sequence verify_dmx_library, patch_dmx_fixtures): a library's fixture patches are read as the
// DMX protocol sends them, a run of channels from a starting address in a universe, and checked with McpDmxPatch, the
// same solver patch_dmx_fixtures places new fixtures with.
namespace McpDmx
{
// The library's patches as the solver sees them: one per fixture patch, in the library's order. A patch with no
// fixture type or no usable mode is marked bUnusable (Address 0, no channels), so the solver neither checks nor places it.
TArray<McpDmxPatch::FPatch> ReadPatches(const UDMXLibrary& Library);

// The checks: problems (no_fixture_type, bad_mode, overlap, past_end, unreachable), notes (no_ports, unused_fixture_type,
// functions_past_span), counts and one row per universe used.
TSharedPtr<FJsonObject> Verify(const UDMXLibrary& Library);

bool HandleVerifyDmxLibrary(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandlePatchDmxFixtures(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpDmx
