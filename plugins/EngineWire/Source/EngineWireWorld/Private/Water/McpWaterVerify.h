// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Water/McpWaterScene.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// build_environment verify_water: what the open level's water does wrong, body by body, each finding with where it is.
namespace McpWaterVerify
{
struct FOptions
{
	double SampleCm = 200.0;        // spline sampling step
	double UphillToleranceCm = 5.0; // a river may rise this much over one step before it counts as flowing uphill
	double GroundTraceCm = 20000.0; // how far below the surface the ground is looked for
	TSet<AActor*> Only;             // judge only these bodies and floaters (empty: all)
};

struct FVerdict
{
	TArray<TSharedPtr<class FJsonValue>> Bodies;
	TArray<TSharedPtr<class FJsonValue>> Floaters;
	int32 Problems = 0;
	int32 Checked = 0;
	TArray<FString> Summary;  // one line per problem kind, for the message
};

/** The bodies' checks (McpWaterChecks.cpp) and the floaters' (McpWaterFloaters.cpp), adding to Out. */
void JudgeBodies(UWorld* World, const McpWater::FScene& Scene, const FOptions& Options, FVerdict& Out);
void JudgeFloaters(const McpWater::FScene& Scene, const FOptions& Options, FVerdict& Out);

/** Judges the scene; the world is only read. */
FVerdict Judge(UWorld* World, const McpWater::FScene& Scene, const FOptions& Options);

bool HandleVerifyWater(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpWaterVerify
