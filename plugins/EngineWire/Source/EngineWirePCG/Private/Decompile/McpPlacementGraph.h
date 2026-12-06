// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Decompile/McpPlacementDecompile.h"
#include "McpPCGPrivate.h"

#if MCP_HAS_PCG
namespace McpPlacement
{
/** Graph's nodes replaced by a rule chain per part (McpPlacementGraph.cpp); a part this engine's PCG cannot run as a
    rule becomes points, its Why saying what was missing. */
bool WriteGraph(UPCGGraph* Graph, TArray<FPart>& Parts, FString& OutError);

/** What the rules spawned against what was placed, per mesh, each instance to its nearest both ways. */
struct FProof
{
    int32 Expected = 0, Spawned = 0;
    double Position = 0.0, Angle = 0.0, Scale = 0.0;
    TArray<FString> Meshes; // meshes whose counts differ
    int32 Shared = 0;       // placed instances whose nearest spawned one is also another's nearest: no one-to-one match
    // The instance farthest from its nearest in the other set: which mesh, which side it is on, where, and that nearest.
    FName WorstMesh;
    bool bWorstPlaced = true;
    FVector WorstAt = FVector::ZeroVector, WorstNearest = FVector::ZeroVector;
};
FProof Prove(const AActor& Rules, const TMap<FName, TArray<FTransform>>& Placed);

/** The static mesh actors a call names by actors (labels), tag or folder. */
TArray<class AStaticMeshActor*> Selected(UWorld* World, const TSharedPtr<FJsonObject>& Payload);

/** The tag on a rules actor this action made: only such an actor of the name is reused, never a user's own. */
inline const FName RulesTag(TEXT("EngineWire.DecompiledPlacement"));

/** An actor of its own for the rules, its box round Bounds giving the PCG component its bounds. */
AActor* RulesActor(UWorld* World, const FString& Name, const FBox& Bounds);

/** manage_pcg decompile_placement (McpPlacementHandler.cpp). */
bool HandleDecompilePlacement(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPlacement
#endif
