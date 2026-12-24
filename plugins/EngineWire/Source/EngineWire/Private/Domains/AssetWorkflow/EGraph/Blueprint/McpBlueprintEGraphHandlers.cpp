// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset simplify_blueprint_graph: the Blueprint e-graph (McpBlueprintEGraph.h) on a live Blueprint. Each graph's
// pure math is lowered, saturated, extracted with one VM call per node and written back as graph IR ops. The ops are
// applied to a transient copy first, which must compile; a function graph whose parameters are plain values is then
// called before and after on the same inputs, and its rewrite is kept only when every output agrees. Fast-math rules
// are used only on graphs checked that way; the others get the rules that are exact for every value.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraphHandlers.h"

#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraphLive.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpBlueprintEGraph
{
namespace
{
TSharedPtr<FJsonObject> GraphJson(const FGraphResult& Result, double CostBefore)
{
	TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("graph"), Result.Graph);
	Row->SetNumberField(TEXT("pureNodesModelled"), Result.Lowering.Reachable.Num() - Result.Lowering.Knots.Num());
	Row->SetNumberField(TEXT("mathNodes"), Result.Lowering.MathNodes);
	Row->SetNumberField(TEXT("opaqueNodes"), Result.Lowering.OpaqueNodes);
	Row->SetBoolField(TEXT("fastMath"), Result.bFastMath);
	TSharedPtr<FJsonObject> Saturation = MakeShared<FJsonObject>();
	Saturation->SetStringField(TEXT("stop"), Result.Report.StopText());
	Saturation->SetNumberField(TEXT("iterations"), Result.Report.Iterations);
	Saturation->SetNumberField(TEXT("eNodes"), Result.Report.Nodes);
	Saturation->SetNumberField(TEXT("seconds"), Result.Report.Seconds);
	Saturation->SetNumberField(TEXT("searchSeconds"), Result.Report.SearchSeconds);
	Saturation->SetNumberField(TEXT("applySeconds"), Result.Report.ApplySeconds);
	Saturation->SetNumberField(TEXT("rebuildSeconds"), Result.Report.RebuildSeconds);
	Saturation->SetNumberField(TEXT("analysisConflicts"), Result.Report.Conflicts);
	Saturation->SetArrayField(TEXT("rules"), McpMaterialEGraph::AppliedJson(Result.Report));
	Row->SetObjectField(TEXT("saturation"), Saturation);
	Row->SetNumberField(TEXT("pureCallsBefore"), CostBefore);
	Row->SetNumberField(TEXT("pureCallsAfter"), Result.After.DagCost);
	Row->SetBoolField(TEXT("provenOptimal"), Result.After.bOptimal);
	Row->SetNumberField(TEXT("optimalWithin"), Result.After.OptimalWithin);
	Row->SetNumberField(TEXT("nodesKept"), Result.Write.Kept);
	Row->SetNumberField(TEXT("nodesAdded"), Result.Write.Added);
	Row->SetNumberField(TEXT("nodesRemoved"), Result.Write.Removed);
	Row->SetArrayField(TEXT("ops"), McpGraphIr::OpsJson(Result.Ops));
	return Row;
}
} // namespace

bool HandleSimplify(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UObject* Asset = nullptr;
	IMcpGraphIrAdapter* Adapter = nullptr;
	if (!McpGraphIr::LoadAsset(Bridge, RequestId, Payload, TEXT("assetPath"), Socket, Asset, Adapter)
		|| (GetJsonBoolField(Payload, TEXT("apply"), false) && McpGraphIr::RefuseEngineContent(Bridge, RequestId, Socket, *Asset)))
	{
		return true;
	}
	UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
	FMcpIrDocument Document;
	FString Error;
	if (!Blueprint || Adapter->Family() != TEXT("blueprint") || !Adapter->Export(*Asset, Document, Error) || !Blueprint->GeneratedClass)
	{
		Bridge->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString::Printf(TEXT("%s is not a compiled Blueprint"), *Asset->GetName()) : Error, TEXT("UNSUPPORTED_ASSET_TYPE"));
		return true;
	}
	TArray<FString> Names = McpGetStringListField(Payload, TEXT("graphs"), TEXT("graph"));
	if (Names.Num() == 0)
	{
		for (const FMcpIrGraph& Graph : Document.Graphs)
		{
			Names.Add(Graph.Name);
		}
	}
	EMcpExtractMode Mode = EMcpExtractMode::ExactDag;
	if (!McpMaterialEGraph::ParseMode(GetJsonStringField(Payload, TEXT("extraction")), Mode))
	{
		Bridge->SendAutomationError(Socket, RequestId, TEXT("extraction is exact_dag, greedy_dag or tree"), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FMcpRunnerLimits Limits = McpMaterialEGraph::LimitsFrom(Payload, 16, 20000, 4.0);
	const bool bFastMath = GetJsonBoolField(Payload, TEXT("fastMath"), true);
	const int32 Samples = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("samples"), 64)), 8, 4096);

	// Simplify each graph; fast math only where the function can be run to check it.
	TArray<FGraphResult> Results;
	TArray<FMcpIrOp> All;
	for (const FString& Name : Names)
	{
		FString Why;
		const bool bRunnable = IsRunnable(*Blueprint, FName(*Name), Why);
		FRuleOptions Rules;
		Rules.bFastMath = bFastMath && bRunnable;
		FGraphResult& Result = Results.AddDefaulted_GetRef();
		if (!SimplifyGraph(Document, Name, Rules, Limits, Mode, GetJsonNumberField(Payload, TEXT("extractSeconds"), 5.0), Result))
		{
			continue;
		}
		All.Append(Result.Ops);
	}

	// The twin: every graph's ops, compiled; each function graph run before and after. "Before" runs on a second twin
	// with no ops, so no sample touches the asset's own class defaults.
	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<FMcpIrOp> Accepted;
	TArray<const FGraphResult*> Ran; // the accepted graphs that were run
	FString TwinError, BaselineError;
	TStrongObjectPtr<UBlueprint> Copy = All.Num() ? Twin(*Blueprint, *Adapter, All, TwinError) : TStrongObjectPtr<UBlueprint>();
	const bool bCompiles = Copy && Copy->Status != BS_Error && Copy->GeneratedClass;
	TStrongObjectPtr<UBlueprint> Baseline = bCompiles ? Twin(*Blueprint, *Adapter, {}, BaselineError) : TStrongObjectPtr<UBlueprint>();
	const bool bBaseline = Baseline && Baseline->Status != BS_Error && Baseline->GeneratedClass;
	for (const FGraphResult& Result : Results)
	{
		const double CostBefore = Result.Lowering.Reachable.Num() - Result.Lowering.Knots.Num();
		TSharedPtr<FJsonObject> Row = GraphJson(Result, CostBefore);
		FString Verdict = Result.Error;
		bool bAccept = Result.Error.IsEmpty() && Result.Ops.Num() > 0 && bCompiles;
		if (Result.Error.IsEmpty() && Result.Ops.Num() == 0)
		{
			Verdict = TEXT("already the cheapest the rules find");
		}
		else if (Result.Error.IsEmpty() && !bCompiles)
		{
			Verdict = TwinError.IsEmpty() ? TEXT("the rewritten Blueprint does not compile") : TwinError;
		}
		FString Why;
		const bool bRun = bAccept && IsRunnable(*Blueprint, FName(*Result.Graph), Why);
		if (bRun && !bBaseline)
		{
			bAccept = false;
			Verdict = FString::Printf(TEXT("the unchanged copy to run against does not compile (%s)"), BaselineError.IsEmpty() ? TEXT("compile errors") : *BaselineError);
		}
		else if (bRun)
		{
			const FRunCheck Check = CompareFunction(*Baseline->GeneratedClass.Get(), *Copy->GeneratedClass.Get(), FName(*Result.Graph), Samples, Result.bFastMath);
			TSharedPtr<FJsonObject> Run = MakeShared<FJsonObject>();
			Run->SetNumberField(TEXT("samples"), Check.Samples);
			Run->SetNumberField(TEXT("mismatches"), Check.Mismatches);
			Run->SetStringField(TEXT("tolerance"), Result.bFastMath ? TEXT("1e-9 relative") : TEXT("bit for bit"));
			Row->SetObjectField(TEXT("runCheck"), Run);
			bAccept = Check.Mismatches == 0;
			if (bAccept)
			{
				Ran.Add(&Result);
			}
			Verdict = bAccept ? FString::Printf(TEXT("%g -> %g pure calls, same outputs on %d runs"), CostBefore, Result.After.DagCost, Check.Samples)
				: FString::Printf(TEXT("outputs differ (%s)"), *Check.FirstMismatch);
		}
		else if (bAccept)
		{
			Verdict = FString::Printf(TEXT("%g -> %g pure calls with exact rules; compiles; not run (%s)"), CostBefore, Result.After.DagCost, *Why);
		}
		Row->SetBoolField(TEXT("accepted"), bAccept);
		Row->SetStringField(TEXT("verdict"), Verdict);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
		if (bAccept)
		{
			Accepted.Append(Result.Ops);
		}
	}
	McpLetGoBlueprint(Copy.Get());
	Copy.Reset();
	// The twin compiled and ran every graph's ops together; when only some graphs were accepted, the set that would be
	// written is compiled and run on its own before it is: a graph may call one whose rewrite was turned down.
	if (Accepted.Num() > 0 && Accepted.Num() != All.Num())
	{
		FString SubsetError;
		TStrongObjectPtr<UBlueprint> Subset = Twin(*Blueprint, *Adapter, Accepted, SubsetError);
		const bool bSubsetCompiles = Subset && Subset->Status != BS_Error && Subset->GeneratedClass;
		FString Wrong = bSubsetCompiles ? FString() : SubsetError.IsEmpty() ? FString(TEXT("the accepted graphs' rewrite does not compile without the others")) : SubsetError;
		for (int32 Index = 0; Index < Ran.Num() && Wrong.IsEmpty(); ++Index)
		{
			const FRunCheck Check = CompareFunction(*Baseline->GeneratedClass.Get(), *Subset->GeneratedClass.Get(), FName(*Ran[Index]->Graph), Samples, Ran[Index]->bFastMath);
			if (Check.Mismatches > 0)
			{
				Wrong = FString::Printf(TEXT("without the graphs turned down, the outputs of %s differ (%s)"), *Ran[Index]->Graph, *Check.FirstMismatch);
			}
		}
		McpLetGoBlueprint(Subset.Get());
		Subset.Reset();
		Out->SetBoolField(TEXT("acceptedSetCompiles"), bSubsetCompiles);
		if (!Wrong.IsEmpty())
		{
			Out->SetStringField(TEXT("acceptedSetError"), Wrong);
			Accepted.Reset();
		}
	}
	McpLetGoBlueprint(Baseline.Get());
	Baseline.Reset();
	Out->SetArrayField(TEXT("graphs"), Rows);
	Out->SetBoolField(TEXT("improves"), Accepted.Num() > 0);

	bool bApplied = false, bSaved = false;
	if (GetJsonBoolField(Payload, TEXT("apply"), false) && Accepted.Num() > 0)
	{
		FMcpIrApplyResult Applied;
		const McpGraphIr::EMcpApplyEnd End = McpGraphIr::ApplyAllOrNone(*Adapter, *Asset, Accepted, Applied);
		bApplied = End == McpGraphIr::EMcpApplyEnd::Applied;
		if (!bApplied)
		{
			Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("op %d did not apply to %s: %s (%s)"), Applied.FailedOp, *Asset->GetName(), *Applied.Error,
				End == McpGraphIr::EMcpApplyEnd::RolledBack ? TEXT("nothing was kept") : TEXT("the ops before it were not undone here")), TEXT("APPLY_FAILED"));
			return true;
		}
		bSaved = GetJsonBoolField(Payload, TEXT("save"), false) && McpSafeAssetSave(Asset);
	}
	Out->SetBoolField(TEXT("applied"), bApplied);
	Out->SetBoolField(TEXT("saved"), bSaved);
	Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d of %d graphs have an accepted rewrite%s."), *Asset->GetName(),
		Accepted.Num() ? Rows.FilterByPredicate([](const TSharedPtr<FJsonValue>& R) { return R->AsObject()->GetBoolField(TEXT("accepted")); }).Num() : 0, Rows.Num(),
		bApplied ? TEXT(", applied") : Accepted.Num() ? TEXT(" (dry run: pass apply true to make the change)") : TEXT("")), Out);
	return true;
}

bool SimplifyGraph(const FMcpIrDocument& Document, const FString& GraphName, const FRuleOptions& Rules, const FMcpRunnerLimits& Limits,
	EMcpExtractMode Mode, double ExtractSeconds, FGraphResult& Out)
{
	Out.Graph = GraphName;
	Out.bFastMath = Rules.bFastMath;
	FMcpEGraph Graph(&Analysis());
	if (!Lower(Document, GraphName, Graph, Out.Lowering, Out.Error))
	{
		return false;
	}
	if (Out.Lowering.Consumers.Num() == 0)
	{
		return true;
	}
	Out.Report = McpRunEqualitySaturation(Graph, McpBlueprintEGraph::Rules(Rules), Limits);
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : Out.Lowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	Out.After = McpExtract(Graph, Roots, CostFunction(), Mode, ExtractSeconds);
	if (!Out.After.bOk)
	{
		Out.Error = Out.After.Error;
		return false;
	}
	// Only a choice with fewer pure calls than the graph has now is written.
	if (Out.After.DagCost >= Out.Lowering.Reachable.Num() - Out.Lowering.Knots.Num())
	{
		return true;
	}
	return Write(Document, GraphName, Graph, Out.Lowering, Out.After, Out.Ops, Out.Write, Out.Error);
}
} // namespace McpBlueprintEGraph
