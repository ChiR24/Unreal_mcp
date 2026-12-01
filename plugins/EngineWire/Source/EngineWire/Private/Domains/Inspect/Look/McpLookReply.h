// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// What the look handlers (McpLookHandlers.cpp, McpLookFiles.cpp) share in their replies.
namespace McpLook
{
/** The world a look is taken in: the running game while Play runs, else the editor's level. */
UWorld* LookWorld();

/** Answers RENDERING_UNAVAILABLE and returns true when this editor never renders (-nullrhi). */
bool RefuseNoRender(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket);

/** The reply's settle block: how many captures it took for two in a row to agree, by how much they differed, and why it
 *  did not settle when the wait for building ran out. */
void AddSettle(const TSharedPtr<FJsonObject>& Result, const FSettledCapture& Settled);

/** The reply's diff block (Report), with the error map and the test frame written under Saved/EngineWire/LookDiffs. */
TSharedPtr<FJsonObject> DiffBlock(const McpFlip::FResult& Result, UWorld* World, const FView* View, const TArray<FLinearColor>* Test,
                                  ESource Source, const FString& Stem, float RegionThreshold, TArray<FString>& OutWarnings);

/** threshold (mean FLIP, default DefaultThreshold) and regionThreshold (per pixel, default 0.5) from a payload. */
double ReadThreshold(const TSharedPtr<FJsonObject>& Payload);
float ReadRegionThreshold(const TSharedPtr<FJsonObject>& Payload);
/** regionShare (the share of the frame one perceptible area may cover, default DefaultRegionShare) from a payload. */
double ReadRegionShare(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field = TEXT("regionShare"));
} // namespace McpLook
