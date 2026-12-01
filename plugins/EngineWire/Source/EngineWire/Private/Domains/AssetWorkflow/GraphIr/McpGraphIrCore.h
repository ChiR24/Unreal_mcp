// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "McpGraphIr.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// The family-independent half of the graph IR (Public/McpGraphIr.h): its JSON form, the diff that turns one document
// into ops that make another, and manage_asset's export_graph_ir, diff_graph_ir and apply_graph_ir.
namespace McpGraphIr
{
TSharedPtr<FJsonObject> ToJson(const FMcpIrDocument& Document);
bool FromJson(const TSharedPtr<FJsonObject>& Json, FMcpIrDocument& Out, FString& OutError);
TSharedPtr<FJsonObject> OpToJson(const FMcpIrOp& Op);
bool OpFromJson(const TSharedPtr<FJsonObject>& Json, FMcpIrOp& Out, FString& OutError);
const TCHAR* OpName(EMcpIrOp Op);

struct FDiffStats
{
	int32 MatchedById = 0;
	int32 MatchedByShape = 0;
	int32 Added = 0;
	int32 Removed = 0;
	/** Graphs only one side has: ops do not make or delete whole graphs. */
	TArray<FString> GraphsOnlyInFrom, GraphsOnlyInTo;
};

/**
 * Ops that turn From into To. Nodes match by id where both have it with the same kind (two versions of one asset),
 * then by kind and wiring: candidates of one kind are scored by title, defaults, props and the kinds wired to each pin,
 * and assigned best score first. An added node gets the caller id "new:<its id in To>". CopyTextOf, when set, gives
 * To's copy text for a node; such an add carries it, and its defaults and props are not repeated as ops.
 * Positions are left out unless bPositions.
 */
void Diff(const FMcpIrDocument& From, const FMcpIrDocument& To, TArray<FMcpIrOp>& OutOps, FDiffStats& OutStats,
	TFunctionRef<FString(const FString& Graph, const FString& NodeId)> CopyTextOf, bool bPositions = false);

/** A loaded class by its short name (an IR kind names node and expression classes so), derived from Base; null when
 *  none is. Short-name lookups through UClass::TryFindTypeSlow warn with a call stack on every call from 5.1. */
UClass* FindClass(const FString& ShortName, const UClass* Base);

void RegisterCoreAdapters();
void UnregisterCoreAdapters();

bool HandleExport(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDiff(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleApply(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpGraphIr
