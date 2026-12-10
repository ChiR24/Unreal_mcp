// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The compiled DAG as a Texture Graph asset, the checks on what the engine holds, and its export.

#include "TexGraph/McpTexGraph.h"

#if MCP_HAS_TEXTURE_GRAPH
class UTextureGraph;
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

/** Writes the graph at AssetPath (replacing a texture graph there), its outputs exporting to ExportFolder as
 *  T_<graph>_<output>. False with Code (UNKNOWN_TYPE, UNKNOWN_PIN, INVALID_ARGUMENT, ASSET_NOT_FOUND, TYPE_MISMATCH)
 *  and the reason. */
bool Build(const FCompiled& Compiled, const FString& AssetPath, const FString& ExportFolder, FBuilt& Out, FString& Code, FString& Why);

/** The rules on the graph the engine holds: nodes (one per compiled node), edges (exactly the compiled wiring),
 *  order (the engine's own evaluation order puts every source before its users), outputs (its output parameters are
 *  the outputs asked for), params (each literal read back from its pin, where the pin type can be read). */
TSharedPtr<FJsonObject> Prove(const FCompiled& Compiled, const FBuilt& Built, int32& OutFailed, const TSharedPtr<FJsonObject>& Report);

/** Renders and saves every output through the Texture Graph engine (false, EXPORT_UNAVAILABLE, without a running
 *  Texture Graph engine, as under -nullrhi); Report gets exports [{name, path, width, height, mean}]. */
bool Export(const FBuilt& Built, const FCompiled& Compiled, const FString& ExportFolder, const TSharedPtr<FJsonObject>& Report, int32& OutFailed, FString& Code, FString& Why);
} // namespace McpTexGraph
#endif
