// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Biome/McpBiomeVerify.h"
#include "McpPCGPrivate.h"
#include "UObject/StrongObjectPtr.h"

#if MCP_HAS_PCG
namespace McpBiome
{
/** Each pending job holds its own references, even when another job uses the same mesh. */
TArray<TStrongObjectPtr<UObject>> KeepBiomeMeshes(const FSpec& Spec);

// manage_pcg verify_biome and compile_biome (McpBiomeHandlers.cpp, McpBiomeCompile.cpp).
bool HandleVerifyBiome(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileBiome(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

/** Graph's nodes replaced by the solved biome and its landmarks, its points in world space (McpBiomeGraph.cpp). */
bool WriteGraph(UPCGGraph* Graph, const FSpec& Spec, const FResult& Solved, const TArray<FLandmarkPose>& Landmarks, FString& OutError);
} // namespace McpBiome
#endif
