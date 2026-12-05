// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Iris, the engine's replication system that replaces the legacy one (net.Iris.UseIrisReplication): what changes for a
// project's replicated classes when it is turned on. Iris describes each replicated struct by its properties unless a
// NetSerializer is registered for it, so a struct's own NetSerialize or NetDeltaSerialize is not called and whatever it
// sends beyond its properties is lost; Iris does its own filtering and prioritisation, so a Replication Graph
// configured beside it is not used; without push model it polls every replicated property for changes. The judge is
// pure; McpIrisState.cpp reads the engine and the project's classes.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpIris
{
// A replicated property whose struct (or a struct inside it) brings its own net serialization Iris will skip.
struct FIgnoredSerializer
{
	FString Class, Property, Struct;
};

struct FFacts
{
	bool bIrisBuilt = false, bIrisEnabled = false, bIrisRunning = false, bGameNetDriver = false, bPushModel = false;
	bool bIrisRunningKnown = false;  // the running driver was asked (a target without Iris cannot say)
	bool bDefaultSubObjectList = false, bStructCheck = false;
	FString ReplicationDriver;
	int32 ReplicatedClasses = 0, ReplicatedProperties = 0;
	TArray<FString> SubObjectListOff;
	TArray<FIgnoredSerializer> Ignored;
	// Structs asked about by name: their verdict under Iris (custom_serializer, struct_serializer, ignored_serialize,
	// not_found).
	TArray<TPair<FString, FString>> Asked;
};

/** Whether this target compiles Iris in (bUseIris in its Target.cs): IrisCore can be on disk with Iris compiled out. */
bool IrisBuilt();

/** verdict, problems, notes, the setup as read and the asked structs' verdicts. */
TSharedPtr<FJsonObject> Verify(const FFacts& Facts);

/** The project's replicated classes under Paths (Blueprints) and ClassPaths (any class), and Structs by name. */
FFacts ReadFacts(const TArray<FString>& Paths, const TArray<FString>& ClassPaths, const TArray<FString>& Structs);

bool HandleVerifyIris(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureIris(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpIris
