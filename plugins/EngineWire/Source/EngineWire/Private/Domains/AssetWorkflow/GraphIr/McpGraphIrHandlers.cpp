// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset export_graph_ir and diff_graph_ir (McpGraphIrCore.h). The side a diff is taken against is another asset
// of the same family (targetPath), an IR document (target), or by default the asset's own saved file, loaded read-only
// as diff_asset loads it: the ops then say what changed since the save, and applying them to the saved copy's twin
// would redo it.

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"

#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetDiff.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "ScopedTransaction.h"

namespace McpGraphIr
{
FSide::~FSide()
{
	McpAssetDiff::ReleaseSaved(SavedPackage, SavedDir);
}

bool LoadAsset(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field,
	TSharedPtr<FMcpBridgeWebSocket> Socket, UObject*& OutAsset, IMcpGraphIrAdapter*& OutAdapter)
{
	const FString Given = GetJsonStringField(Payload, Field);
	const FString Safe = SanitizeProjectRelativePath(Given);
	if (Safe.IsEmpty())
	{
		Bridge->SendAutomationError(Socket, RequestId, McpPathRefusalMessage(Field, Given), TEXT("INVALID_PATH"));
		return false;
	}
	OutAsset = McpLoadAsset(Safe);
	OutAdapter = OutAsset ? IMcpGraphIrAdapter::Find(*OutAsset) : nullptr;
	if (!OutAsset || !OutAdapter)
	{
		Bridge->SendAutomationError(Socket, RequestId,
			OutAsset ? FString::Printf(TEXT("%s is a %s: the graph IR reads Blueprints (any kind), Materials and Material Functions, Control Rigs, MetaSounds, Niagara systems and scripts, and PCG graphs."), *Safe, *OutAsset->GetClass()->GetName())
					 : FString::Printf(TEXT("Asset not found: %s"), *Safe),
			OutAsset ? TEXT("UNSUPPORTED_ASSET_TYPE") : TEXT("ASSET_NOT_FOUND"));
		return false;
	}
	return true;
}

bool LoadTarget(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
	UObject& Asset, const IMcpGraphIrAdapter& Adapter, FSide& Out)
{
	FString Error, Code = TEXT("INVALID_ARGUMENT");
	const TSharedPtr<FJsonObject>* Document = nullptr;
	if (Payload->HasField(TEXT("targetPath")))
	{
		IMcpGraphIrAdapter* Other = nullptr;
		if (!LoadAsset(Bridge, RequestId, Payload, TEXT("targetPath"), Socket, Out.Asset, Other))
		{
			return false;
		}
		if (Other != &Adapter)
		{
			Error = FString::Printf(TEXT("%s is %s and %s is %s: a diff is between graphs of one family."), *Asset.GetPathName(), *Adapter.Family(), *Out.Asset->GetPathName(), *Other->Family());
			Code = TEXT("KIND_MISMATCH");
		}
		Out.Label = Out.Asset->GetPathName();
	}
	else if (Payload->TryGetObjectField(TEXT("target"), Document))
	{
		Out.Label = TEXT("the given IR");
		if (FromJson(*Document, Out.Document, Error) && !Out.Document.Family.IsEmpty() && Out.Document.Family != Adapter.Family())
		{
			Error = FString::Printf(TEXT("the target IR is %s and %s is %s"), *Out.Document.Family, *Asset.GetPathName(), *Adapter.Family());
		}
		if (Error.IsEmpty())
		{
			return true;
		}
	}
	else
	{
		Out.Asset = McpAssetDiff::LoadSaved(&Asset, Out.SavedPackage, Out.SavedDir, Code, Error);
		Out.Label = TEXT("its saved file");
	}
	if (Error.IsEmpty() && Out.Asset && !Adapter.Export(*Out.Asset, Out.Document, Error))
	{
		Code = TEXT("EXPORT_FAILED");
	}
	if (!Error.IsEmpty())
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, Code);
		return false;
	}
	return true;
}

TArray<TSharedPtr<FJsonValue>> OpsJson(const TArray<FMcpIrOp>& Ops)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FMcpIrOp& Op : Ops)
	{
		Out.Add(MakeShared<FJsonValueObject>(OpToJson(Op)));
	}
	return Out;
}

void DiffInto(const IMcpGraphIrAdapter& Adapter, const FMcpIrDocument& From, FSide& To, bool bPositions, TArray<FMcpIrOp>& OutOps, FDiffStats& OutStats)
{
	Diff(From, To.Document, OutOps, OutStats,
		[&](const FString& Graph, const FString& Node) { return To.Asset ? Adapter.CopyText(*To.Asset, Graph, Node) : FString(); }, bPositions);
}

bool HandleExport(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UObject* Asset = nullptr;
	IMcpGraphIrAdapter* Adapter = nullptr;
	if (!LoadAsset(Bridge, RequestId, Payload, TEXT("assetPath"), Socket, Asset, Adapter))
	{
		return true;
	}
	FMcpIrDocument Document;
	FString Error;
	if (!Adapter->Export(*Asset, Document, Error))
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("EXPORT_FAILED"));
		return true;
	}
	// Each graph's name and size: what to name in graph when the whole asset is too large to answer at once.
	TArray<TSharedPtr<FJsonValue>> Outline;
	TArray<FString> Names;
	for (const FMcpIrGraph& Graph : Document.Graphs)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), Graph.Name);
		Row->SetNumberField(TEXT("nodes"), Graph.Nodes.Num());
		Row->SetNumberField(TEXT("edges"), Graph.Edges.Num());
		Outline.Add(MakeShared<FJsonValueObject>(Row));
		Names.Add(Graph.Name);
	}
	const FString Only = GetJsonStringField(Payload, TEXT("graph"));
	if (!Only.IsEmpty() && !Names.Contains(Only))
	{
		Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no graph %s; it has: %s."), *Asset->GetName(), *Only, *FString::Join(Names, TEXT(", "))), TEXT("GRAPH_NOT_FOUND"));
		return true;
	}
	if (!Only.IsEmpty())
	{
		Document.Graphs.RemoveAll([&](const FMcpIrGraph& Graph) { return Graph.Name != Only; });
	}
	int32 Nodes = 0, Edges = 0;
	for (const FMcpIrGraph& Graph : Document.Graphs)
	{
		Nodes += Graph.Nodes.Num();
		Edges += Graph.Edges.Num();
	}
	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetArrayField(TEXT("graphs"), Outline);
	if (!GetJsonBoolField(Payload, TEXT("outline"), false))
	{
		Out->SetObjectField(TEXT("ir"), ToJson(Document));
	}
	Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s (%s): %d graph(s), %d node(s), %d edge(s)."),
		*Asset->GetName(), *Document.Family, Document.Graphs.Num(), Nodes, Edges), Out);
	return true;
}

bool HandleDiff(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UObject* Asset = nullptr;
	IMcpGraphIrAdapter* Adapter = nullptr;
	FSide Target;
	FMcpIrDocument From;
	FString Error;
	if (!LoadAsset(Bridge, RequestId, Payload, TEXT("assetPath"), Socket, Asset, Adapter) || !LoadTarget(Bridge, RequestId, Payload, Socket, *Asset, *Adapter, Target))
	{
		return true;
	}
	if (!Adapter->Export(*Asset, From, Error))
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("EXPORT_FAILED"));
		return true;
	}
	TArray<FMcpIrOp> Ops;
	FDiffStats Stats;
	DiffInto(*Adapter, From, Target, GetJsonBoolField(Payload, TEXT("positions"), false), Ops, Stats);
	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetStringField(TEXT("family"), Adapter->Family());
	Out->SetStringField(TEXT("against"), Target.Label);
	Out->SetBoolField(TEXT("identical"), Ops.Num() == 0 && Stats.GraphsOnlyInFrom.Num() == 0 && Stats.GraphsOnlyInTo.Num() == 0);
	Out->SetArrayField(TEXT("ops"), OpsJson(Ops));
	Out->SetNumberField(TEXT("matchedById"), Stats.MatchedById);
	Out->SetNumberField(TEXT("matchedByShape"), Stats.MatchedByShape);
	Out->SetNumberField(TEXT("added"), Stats.Added);
	Out->SetNumberField(TEXT("removed"), Stats.Removed);
	Out->SetArrayField(TEXT("graphsOnlyInAsset"), McpHandlerUtils::ToJsonStringArray(Stats.GraphsOnlyInFrom));
	Out->SetArrayField(TEXT("graphsOnlyInTarget"), McpHandlerUtils::ToJsonStringArray(Stats.GraphsOnlyInTo));
	Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d op(s) turn %s into %s: %d node(s) added, %d removed, %d matched by id and %d by shape."),
		Ops.Num(), *Asset->GetName(), *Target.Label, Stats.Added, Stats.Removed, Stats.MatchedById, Stats.MatchedByShape), Out);
	return true;
}
bool RefuseEngineContent(UEngineWireSubsystem* Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const UObject& Asset)
{
	if (!McpSafeOperations::IsEngineContentPackage(Asset.GetOutermost()->GetName()))
	{
		return false;
	}
	Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is engine content, which is never changed: duplicate it into /Game and edit the copy."),
		*Asset.GetPathName()), TEXT("ENGINE_CONTENT"));
	return true;
}

EMcpApplyEnd ApplyAllOrNone(const IMcpGraphIrAdapter& Adapter, UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out)
{
	UTransactor* Trans = nullptr;
	if (GEditor)
	{
		Trans = GEditor->Trans;
	}
	const bool bOutermost = Trans && !GEditor->IsTransactionActive();
	UPackage* Package = Asset.GetOutermost();
	const bool bWasDirty = Package->IsDirty();
	const FText Title = NSLOCTEXT("EngineWire", "ApplyGraphIrAllOrNone", "Apply graph IR");
	bool bApplied = false;
	{
		const FScopedTransaction Transaction(Title);
		Asset.SetFlags(RF_Transactional);
		Asset.Modify();
		bApplied = Adapter.Apply(Asset, Ops, Out);
	}
	if (bApplied)
	{
		return EMcpApplyEnd::Applied;
	}
	// Our step is undone only while it is still the editor's last one (no redo above it): anything else would undo
	// another edit.
	const int32 Last = bOutermost ? Trans->GetQueueLength() - 1 : INDEX_NONE;
	const FTransaction* Top = Last >= 0 ? Trans->GetTransaction(Last) : nullptr;
	if (!Top || Trans->GetUndoCount() != 0 || !Top->GetTitle().EqualTo(Title) || !GEditor->UndoTransaction(false))
	{
		return EMcpApplyEnd::KeptPartial;
	}
	Adapter.Refresh(Asset);
	Package->SetDirtyFlag(bWasDirty);
	return EMcpApplyEnd::RolledBack;
}
} // namespace McpGraphIr
