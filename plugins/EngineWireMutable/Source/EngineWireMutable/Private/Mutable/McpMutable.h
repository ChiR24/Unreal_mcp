// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UCustomizableObject;
class UEngineWireSubsystem;
class UMaterialInterface;
class USkeletalMesh;

// Mutable character customization (animation_physics verify_customizable_object, make_customizable_object). A
// customizable object is checked as players would meet it: compiled, then instances generated for the default, for
// every option of every choice (enum and bool parameters) and for pairs of options up to a cap. A choice that fails
// to generate, gives an empty mesh, changes nothing from the default, or breaks a budget is found here, not in game.
namespace McpMutable
{
// One choice a player makes: an enum's options, or a bool's false and true.
struct FChoice
{
	FString Name;
	TArray<FString> Options;
	int32 Default = 0;
	bool bBool = false;
};

// The instances to generate, each an option index per choice: the default first, then every other option alone (the
// rest at their defaults), then instances covering pairs of options of two choices not yet seen together, until
// MaxInstances. OutPairs/OutCoveredPairs count the option pairs and those covered.
TArray<TArray<int32>> PlanSweep(const TArray<FChoice>& Choices, int32 MaxInstances, int32& OutPairs, int32& OutCoveredPairs);

// What an instance came out as.
struct FOutcome
{
	TArray<int32> Picks;
	FString Result;          // Success, Warning, or the engine's error (Error, Error16BitBoneIndex, ...)
	int32 Triangles = 0;
	int32 Vertices = 0;
	int32 Bones = 0;
	int32 Materials = 0;
	FString Look;            // what tells two instances apart: per component, the mesh sizes and the materials drawn
	double Milliseconds = 0.0;
};

struct FBudget
{
	int32 MaxTriangles = 0;  // 0: no limit
	int32 MaxBones = 0;
	int32 MaxMaterials = 0;
	double SlowMs = 2000.0;
};

// The verdict over a compile and its instances: problems (compile_failed, generation_failed, empty_mesh, dead_option,
// over_budget) and notes (compile_warnings, slow_update, unswept, pairs_not_covered); a row per instance.
TSharedPtr<FJsonObject> Judge(const TArray<FChoice>& Choices, const TArray<FOutcome>& Outcomes, const FBudget& Budget, const TArray<FString>& CompileErrors,
	const TArray<FString>& CompileWarnings, const TArray<FString>& Unswept, int32 Pairs, int32 CoveredPairs);

// The object compiled now, synchronously; the compiler's errors and warnings are gathered. False when it failed.
bool Compile(UCustomizableObject& Object, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);

// The object's graph authored from Mesh: a skeletal mesh component (ComponentName) whose mesh is the parameter
// MeshParameter (make_mutable_object's default BodyMesh), and, with Looks, an enum parameter LookParameter whose options draw each look's
// material over the whole component. Empty on success, else the reason.
FString Author(UCustomizableObject& Object, USkeletalMesh& Mesh, const FString& ComponentName, const FString& MeshParameter, const FString& LookParameter,
	const TArray<TPair<FString, UMaterialInterface*>>& Looks);

// Starts the sweep of Object for Payload's request; the reply is sent when every instance is generated (or the time
// runs out). Extra fields are added to the reply.
void StartSweep(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, UCustomizableObject& Object,
	const TSharedPtr<FJsonObject>& Extra);

bool HandleVerifyCustomizableObject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeCustomizableObject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpMutable
