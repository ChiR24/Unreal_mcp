// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "FlowField/McpFlowFieldNav.h"

class AActor;
class FJsonObject;
class FMcpBridgeWebSocket;
class UBlueprint;
class UEngineWireSubsystem;
class UWorld;

// A flow field as the game reads it: an actor of a Blueprint that has the FlowField behaviour
// (Resources/Recipes/AI/FlowField.json), its variables holding the grid. Units follow it with the FollowFlowField
// behaviour, plain Blueprint nodes that run in a packaged game. The verifier reads a field back from those variables.
namespace McpFlowFieldStore
{
/** Tag on a field actor generate_flow_field placed. */
inline const TCHAR* FieldTag = TEXT("McpFlowField");

struct FStored
{
	FVector Origin = FVector::ZeroVector;
	double CellCm = 0.0;
	FIntPoint Size = FIntPoint::ZeroValue;
	TArray<FVector> Directions;
	TArray<double> Arrival;  // -1 unreached
	TArray<FVector> Goals;
	FString Filter;          // the navigation query filter class it was solved with, empty for the default
};

/** The field's variables; false with Error when the actor has no FlowField behaviour or its arrays do not match its size. */
bool Read(const AActor* Field, FStored& Out, FString& Error);

/** Writes the solved field into the actor's variables (Modify first, so the editor can undo it). */
void Write(AActor* Field, const McpFlowFieldNav::FNavGrid& Nav, const McpFlowField::FFlow& Solved, const TArray<FVector>& Goals, const FString& Filter);

/** The stored field as a solver field on Grid's layout: arrival, and each cell's step rounded from its direction. */
McpFlowField::FFlow AsField(const FStored& Stored, const McpFlowField::FGrid& Grid);

} // namespace McpFlowFieldStore

namespace McpFlowFieldActions
{
struct FJudged
{
	TSharedPtr<FJsonObject> Result;
	FString Message;
	FString ErrorCode;  // set when the judging could not run
	bool bOk = false;
};

/** verify_flow_field on the open level; false (with Message and ErrorCode) when it cannot run. */
bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out);

bool HandleVerifyFlowField(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGenerateFlowField(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFlowFieldActions
