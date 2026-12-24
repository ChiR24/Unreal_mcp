// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// inspect audit_rendering: the project's rendering set up judged where it costs frames or hitches.
// lumen: Lumen on without what it traces (mesh distance fields for software tracing, ray tracing for hardware), and
// meshes built without a distance field; nanite: dense meshes Nanite does not draw, and Nanite meshes with translucent or
// programmable (masked, world position offset) materials; pso: PSO precaching and a bundled pipeline cache, without
// which first draws hitch; shader_complexity: materials over the instruction budget; permutations: parent materials
// whose instances' static switches and usage flags multiply the shaders compiled. Read only.
namespace McpRenderingAudit
{
struct FFinding
{
    FString Check;
    FString Kind;
    FString Subject;
    FString Detail;
    bool bDefect = true;
};

// What the readers found, as facts for rule set rendering (Resources/Rules/rendering.dl), with what the findings name.
struct FRead
{
    McpDatalog::FFactSet Facts;
    TArray<FString> LumenMeshes;
    TArray<FString> Meshes;
    TArray<int64> Triangles;
    // (mesh, slot): the first material found there that Nanite does not draw, and the first it draws on its slower path
    // (masked, or moved by world position offset). Two components may give one mesh's slot two materials.
    TMap<TPair<int32, int32>, FString> UndrawnMaterial;
    TMap<TPair<int32, int32>, FString> SlowMaterial;
    TSet<TPair<int32, int32>> MaskedSlots;
    TArray<FString> Materials;
    TArray<FIntVector> MaterialStats;                // pixel, vertex instructions, samplers
    TArray<FString> Parents;
    TArray<int32> ParentFlags;                       // usage flags, at least 1
    int32 Precaching = INDEX_NONE;
    TArray<TPair<FString, int32>> Ships;            // (platform, BothCaches index) the project ships on
    int32 MaxInstructions = 512;
    int32 MaxPermutations = 64;
};

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

// The RHIs that skip a bundled pipeline cache while PSO precaching is on, unless their variable lets both run:
// pipeline_cache_ignored's index.
inline const TCHAR* const BothCaches[] = {TEXT("r.Vulkan.EnablePSOFileCacheWhenPrecachingActive"),
                                          TEXT("r.OpenGL.EnablePSOFileCacheWhenPrecachingActive"),
                                          TEXT("r.Metal.EnablePSOFileCacheWhenPrecachingActive")};

// McpRenderingAudit.cpp: project settings.
void ReadLumen(UWorld* World, FRead& Read, const TSharedPtr<FJsonObject>& Facts);
void ReadPso(FRead& Read, const TSharedPtr<FJsonObject>& Facts);

// McpRenderingAssets.cpp: the level's meshes and the materials under Root.
void ReadNanite(UWorld* World, int64 CandidateTriangles, FRead& Read, const TSharedPtr<FJsonObject>& Facts);
/** The materials under Root by path, Limit of them from Offset on (each is loaded to be measured): facts materialsTotal,
 *  materialsOffset, materialsConsidered and materialsTruncated (more come after them). */
void ReadShaders(const FString& Root, int32 Offset, int32 Limit, bool bComplexity, bool bPermutations, FRead& Read, const TSharedPtr<FJsonObject>& Facts);
/** The most materials one audit loads and measures (materialLimit's default and its ceiling). */
constexpr int32 DefaultMaterialLimit = 300;
constexpr int32 MaxMaterialLimit = 2000;

// McpRenderingJudge.cpp: the findings, judged by rule set rendering (engine E5); none, with OutError, when it does not
// load. The parents' permutation counts the rules derive go into Facts.
TArray<FFinding> Judge(const FRead& Read, const TSharedPtr<FJsonObject>& Facts, FString* OutError = nullptr);
} // namespace McpRenderingAudit
