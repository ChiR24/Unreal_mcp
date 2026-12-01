// Copyright (c) 2025 EngineWire Contributors
//
// The steps of share_material_parents (McpMaterialSharedParentHandler.cpp): grouping materials by e-matching, then for
// each group making the parent, its instances, and the measurements before and after.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParent.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEquivalence.h"

class UMaterial;
class UMaterialInterface;

namespace McpMaterialEGraph
{
struct FGroup
{
	int32 First = INDEX_NONE;
	TArray<int32> Members;
	TArray<FSiteMatch> Matches;
};

struct FShareOptions
{
	bool bApply = false;
	bool bMeasure = false;
	bool bSave = false;
	FString Destination; // empty: the first member's folder when under /Game, else /Game/SharedMaterials
};

struct FShareTotals
{
	int32 MapsBefore = 0;
	int32 MapsAfter = 0;
	int32 ShadersBefore = 0;
	int32 ShadersAfter = 0;
};

/** Groups: the first material left is the pattern; the others with its shader settings that it matches join it. */
void GroupMaterials(const TArray<FRead>& Reads, const FMcpEGraph& Graph, bool bExplain, TArray<FGroup>& OutGroups, TArray<FString>& OutUnmatched,
	TArray<FString>& OutSkipped, int64& OutSteps);

/** One group's parent (with apply: made, its instances made, measured, saved); its row is filled in Row. */
void ShareGroup(const FGroup& Group, const TArray<FRead>& Reads, const FMcpEGraph& Graph, const FShareOptions& Options, FShareTotals& Totals,
	FJsonObject& Row, TArray<TSharedPtr<FJsonValue>>& OutChanged);

/** One instance of Parent per member, setting the member's values; false (and an error in Row) when one is not made. */
bool MakeInstances(const FGroup& Group, const TArray<FRead>& Reads, UMaterial& Parent, const TArray<FSharedParameter>& Parameters,
	const TArray<FSiteMatch>& Matches, const FString& Folder, FJsonObject& Row, TArray<TSharedPtr<FJsonValue>>& OutInstances,
	TArray<TSharedPtr<FJsonValue>>& OutChanged, int32& OutOwnPermutations);

/** Shaders the material's shader map holds for this editor's shader platform, once compiled; 0 when it has none. */
int32 ShaderCount(UMaterialInterface& Material);
} // namespace McpMaterialEGraph
