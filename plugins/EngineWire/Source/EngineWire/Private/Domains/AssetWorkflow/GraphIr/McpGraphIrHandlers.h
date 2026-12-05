// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"

class UPackage;

// What the graph IR actions share: the asset they act on, and the side a diff or an apply is taken against.
namespace McpGraphIr
{
/** The other side: an asset (another, or a read-only copy of the saved file, released with this) or an IR document. */
struct FSide
{
	UObject* Asset = nullptr;
	FMcpIrDocument Document;
	FString Label;
	UPackage* SavedPackage = nullptr;
	FString SavedDir;
	~FSide();
};

/** The asset at Payload[Field] and its adapter; false after answering the refusal. */
bool LoadAsset(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field,
	TSharedPtr<FMcpBridgeWebSocket> Socket, UObject*& OutAsset, IMcpGraphIrAdapter*& OutAdapter);
/** targetPath, target or (neither given) the saved file, exported; false after answering the refusal. */
bool LoadTarget(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
	UObject& Asset, const IMcpGraphIrAdapter& Adapter, FSide& Out);
/** Diff with the target's copy text where it is an asset. */
void DiffInto(const IMcpGraphIrAdapter& Adapter, const FMcpIrDocument& From, FSide& To, bool bPositions, TArray<FMcpIrOp>& OutOps, FDiffStats& OutStats);
TArray<TSharedPtr<FJsonValue>> OpsJson(const TArray<FMcpIrOp>& Ops);
/** Answers ENGINE_CONTENT for an asset under /Engine (or an engine plugin) and returns true; an edit of one changed it in
 *  memory for the rest of the session, and only its save was refused. */
bool RefuseEngineContent(UEngineWireSubsystem* Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const UObject& Asset);
/** How an apply ended. RolledBack: it failed and the ops it had applied were undone, so the asset is as it was. */
enum class EMcpApplyEnd : uint8 { Applied, RolledBack, KeptPartial };
/** Applies Ops all or none: as one undo step, and when an op fails the step is undone and the asset's dirty flag put
 *  back. Inside a caller's own transaction (a batch) nothing is undone here: that transaction's rollback owns it, and
 *  the answer is KeptPartial. */
EMcpApplyEnd ApplyAllOrNone(const IMcpGraphIrAdapter& Adapter, UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out);
} // namespace McpGraphIr
