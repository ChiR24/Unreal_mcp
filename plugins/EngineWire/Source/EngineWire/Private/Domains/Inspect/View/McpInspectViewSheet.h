// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Inspect/Look/McpLook.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// inspect capture_views: the open level from several places, as pictures on one numbered sheet.
namespace McpInspectHandlers
{
struct FMcpPlacedView
{
    McpLook::FView View;
    FString Name;
};

constexpr int32 McpMaxPlacedViews = 36; // what one sheet holds

/** The views a payload asks for: each of `views`, then `count` places spread along `route`. False with why. A view through a
 *  camera holds that camera's settings, which point at assets it does not keep alive: read and drawn in one go. */
bool McpReadPlacedViews(UWorld* World, const TSharedPtr<FJsonObject>& Payload, TArray<FMcpPlacedView>& Out, FString& OutCode, FString& OutError);

bool HandleInspectCaptureViewsAction(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                                     TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpInspectHandlers
