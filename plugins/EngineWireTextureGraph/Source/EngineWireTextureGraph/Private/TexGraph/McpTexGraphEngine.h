// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The compiled DAG as a Texture Graph asset, the checks on what the engine holds, and its export.

#include "TexGraph/McpTexGraph.h"

#if MCP_HAS_TEXTURE_GRAPH
class UClass;
class UTextureGraph;
class UTG_Graph;
class UTG_Node;

namespace McpTexGraph
{
struct FBuilt
{
	UTextureGraph* Asset = nullptr;
	bool bReplaced = false;
	/** The engine node of each compiled node, by id. */
	TMap<FString, UTG_Node*> Nodes;
	/** Each wired edge as from.Pin->to.Pin, with the pin names the engine resolved. */
	TArray<FString> Edges;
	/** Literal values set: node.Pin = text, and those the pin let us read back. */
	TArray<TPair<FString, FString>> Params;
};

/** The node class of every compiled node, by id; false (UNKNOWN_TYPE) naming the types this engine has. */
bool ResolveTypes(const FCompiled& Compiled, TMap<FString, UClass*>& Classes, FString& Code, FString& Why);

/** Graph's nodes replaced by the compiled ones: each made, its settings and literals set and its inputs wired, its
 *  outputs exporting to ExportFolder as T_<GraphName>_<output>. False at the first refusal (UNKNOWN_PIN,
 *  INVALID_ARGUMENT, ASSET_NOT_FOUND, TYPE_MISMATCH), with the graph left part-written. */
bool Populate(UTG_Graph& Graph, const FCompiled& Compiled, const TMap<FString, UClass*>& Classes, const FString& GraphName, const FString& ExportFolder, FBuilt& Out, FString& Code,
	FString& Why);

/** Writes the graph at AssetPath: Existing (the texture graph there, which the path gate found) replaced in one undo
 *  step that Report's undo block describes, or a new graph in a new package. The whole write is tried on a scratch graph
 *  first, so a refusal (Populate's codes, UNKNOWN_TYPE) leaves the target untouched; a write that still fails is undone,
 *  and a new graph is not kept. */
bool Build(const FCompiled& Compiled, const FString& AssetPath, UTextureGraph* Existing, const FString& ExportFolder, const TSharedPtr<FJsonObject>& Report, FBuilt& Out, FString& Code,
	FString& Why);

/** A graph this call made, given up: deleted as the editor deletes an asset and moved out of its package, which is left
 *  clean, so nothing of it is saved and its path is free. */
void Discard(UTextureGraph* Graph);

/** The rules on the graph the engine holds: nodes (one per compiled node), edges (exactly the compiled wiring),
 *  order (the engine's own evaluation order puts every source before its users), outputs (its output parameters are
 *  the outputs asked for), params (each literal read back from its pin, where the pin type can be read). */
TSharedPtr<FJsonObject> Prove(const FCompiled& Compiled, const FBuilt& Built, int32& OutFailed, const TSharedPtr<FJsonObject>& Report);

/** Renders and saves every output through the Texture Graph engine (false, EXPORT_UNAVAILABLE, without a running
 *  Texture Graph engine, as under -nullrhi); Report gets exports [{name, path, width, height, mean}]. */
bool Export(const FBuilt& Built, const FCompiled& Compiled, const FString& ExportFolder, const TSharedPtr<FJsonObject>& Report, int32& OutFailed, FString& Code, FString& Why);
} // namespace McpTexGraph
#endif
