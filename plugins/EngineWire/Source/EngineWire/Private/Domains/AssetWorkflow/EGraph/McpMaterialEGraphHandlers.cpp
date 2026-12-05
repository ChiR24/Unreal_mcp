// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset simplify_material_graph, calibrate_material_costs and find_equivalent_materials: the e-graph material
// simplifier (McpMaterialEGraph.h) run on live assets.
//
// simplify_material_graph lowers the material's graph IR into an e-graph, saturates it under the material rules,
// extracts the cheapest equivalent graph under the cost model (measured shader instruction costs once calibrated), and
// writes it back as graph IR ops. Before anything touches the asset the ops are applied to a transient copy and both
// are compiled for this editor's shader platform: the rewrite is kept only when the copy compiles and its pixel and
// vertex shaders have no more instructions and the material no more texture samples than the original. So the cost
// model only steers the search; what is accepted is what the shader compiler measured.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"

#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"
#include "Materials/Material.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/StrongObjectPtr.h"

namespace McpMaterialEGraph
{
bool HandleSimplify(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UObject* Asset = nullptr;
	IMcpGraphIrAdapter* Adapter = nullptr;
	if (!McpGraphIr::LoadAsset(Bridge, RequestId, Payload, TEXT("assetPath"), Socket, Asset, Adapter))
	{
		return true;
	}
	if (Adapter->Family() != TEXT("material"))
	{
		Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is a %s graph: simplify_material_graph takes a Material or Material Function."), *Asset->GetName(), *Adapter->Family()), TEXT("UNSUPPORTED_ASSET_TYPE"));
		return true;
	}
	const bool bApply = GetJsonBoolField(Payload, TEXT("apply"), false);
	if (bApply && McpGraphIr::RefuseEngineContent(Bridge, RequestId, Socket, *Asset))
	{
		return true;
	}
	const bool bMeasure = GetJsonBoolField(Payload, TEXT("measure"), true);
	UMaterial* Material = Cast<UMaterial>(Asset);
	// A Material Function compiles only inside the material that calls it, with that call's inputs, so there is no shader
	// of its own to measure: applying one goes by the cost model, and only when the request says so.
	if (!Material && bApply && bMeasure)
	{
		Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is a Material Function, which compiles only inside a material, so the rewrite cannot be measured: pass measure false to apply it on the cost model alone."), *Asset->GetName()), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FMcpEGraph Graph(&Analysis());
	FSimplifyResult Result;
	if (!Simplify(*Asset, *Adapter, Payload, Graph, Result))
	{
		Bridge->SendAutomationError(Socket, RequestId, Result.Error, Result.Code);
		return true;
	}

	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetNumberField(TEXT("expressionsModelled"), Result.Lowering.Reachable.Num());
	Out->SetNumberField(TEXT("mathExpressions"), Result.Lowering.MathNodes);
	Out->SetNumberField(TEXT("opaqueExpressions"), Result.Lowering.OpaqueNodes);
	TSharedPtr<FJsonObject> Saturation = MakeShared<FJsonObject>();
	Saturation->SetStringField(TEXT("stop"), Result.Report.StopText());
	Saturation->SetNumberField(TEXT("iterations"), Result.Report.Iterations);
	Saturation->SetNumberField(TEXT("eNodes"), Result.Report.Nodes);
	Saturation->SetNumberField(TEXT("eClasses"), Result.Report.Classes);
	Saturation->SetNumberField(TEXT("seconds"), Result.Report.Seconds);
	Saturation->SetNumberField(TEXT("searchSeconds"), Result.Report.SearchSeconds);
	Saturation->SetNumberField(TEXT("applySeconds"), Result.Report.ApplySeconds);
	Saturation->SetNumberField(TEXT("rebuildSeconds"), Result.Report.RebuildSeconds);
	Saturation->SetNumberField(TEXT("analysisConflicts"), Result.Report.Conflicts);
	Saturation->SetArrayField(TEXT("rules"), AppliedJson(Result.Report));
	Out->SetObjectField(TEXT("saturation"), Saturation);
	TSharedPtr<FJsonObject> Extraction = MakeShared<FJsonObject>();
	Extraction->SetStringField(TEXT("mode"), Result.Extraction.Mode == EMcpExtractMode::ExactDag ? TEXT("exact_dag") : Result.Extraction.Mode == EMcpExtractMode::GreedyDag ? TEXT("greedy_dag") : TEXT("tree"));
	Extraction->SetNumberField(TEXT("modelCostBefore"), Result.Before.DagCost);
	Extraction->SetNumberField(TEXT("modelCostAfter"), Result.Extraction.DagCost);
	// What the compiler makes of the graph on its own, and the gain the model predicts beyond it (vertex hoisting's
	// saving included): the number to trust before measuring.
	const double AsCompiled = Result.Compiled.bOk ? FMath::Min(Result.Compiled.DagCost, Result.Before.DagCost) : Result.Before.DagCost;
	const double Predicted = AsCompiled - Result.Extraction.DagCost + Result.Interpolation.Saving;
	Extraction->SetNumberField(TEXT("modelCostAsCompiled"), AsCompiled);
	Extraction->SetNumberField(TEXT("predictedPixelGain"), Predicted);
	Extraction->SetBoolField(TEXT("provenOptimal"), Result.Extraction.bOptimal);
	// The solver's costs are rounded to integers: the true optimum can lie this far below modelCostAfter.
	Extraction->SetNumberField(TEXT("optimalWithin"), Result.Extraction.OptimalWithin);
	Extraction->SetNumberField(TEXT("seconds"), Result.Extraction.Seconds);
	Extraction->SetStringField(TEXT("costModel"), Result.Costs.Source);
	if (!Result.Extraction.Error.IsEmpty())
	{
		Extraction->SetStringField(TEXT("note"), Result.Extraction.Error);
	}
	Out->SetObjectField(TEXT("extraction"), Extraction);
	Out->SetArrayField(TEXT("outputs"), OutputsJson(Result.Lowering, Result.Extraction, Result.Before));
	Out->SetNumberField(TEXT("expressionsKept"), Result.Write.Kept);
	Out->SetNumberField(TEXT("expressionsAdded"), Result.Write.Added);
	Out->SetNumberField(TEXT("expressionsRemoved"), Result.Write.Removed);
	TSharedPtr<FJsonObject> Interpolated = MakeShared<FJsonObject>();
	Interpolated->SetNumberField(TEXT("values"), Result.Interpolation.Classes.Num());
	Interpolated->SetNumberField(TEXT("components"), Result.Interpolation.Components);
	Interpolated->SetNumberField(TEXT("modelPixelSaving"), Result.Interpolation.Saving);
	Interpolated->SetArrayField(TEXT("considered"), McpHandlerUtils::ToJsonStringArray(Result.Interpolation.Considered));
	Out->SetObjectField(TEXT("interpolated"), Interpolated);
	Out->SetArrayField(TEXT("ops"), McpGraphIr::OpsJson(Result.Ops));

	// Measure the original and the rewritten twin; accept only what the shader compiler says is no worse.
	bool bAccept = Result.Ops.Num() > 0;
	FString Verdict = Result.Ops.Num() == 0 ? TEXT("the graph is already the cheapest the rules find") : FString();
	if (bMeasure && Material && Result.Ops.Num() > 0)
	{
		const FStats Before = Measure(*Material);
		FString TwinError;
		TStrongObjectPtr<UMaterial> Copy = Twin(*Material, *Adapter, Result.Ops, TwinError);
		if (!Copy)
		{
			Bridge->SendAutomationError(Socket, RequestId, TwinError, TEXT("WRITE_FAILED"));
			return true;
		}
		const FStats After = Measure(*Copy);
		Copy->MarkAsGarbage();
		Copy.Reset();
		TSharedPtr<FJsonObject> Shader = MakeShared<FJsonObject>();
		Shader->SetStringField(TEXT("platform"), PlatformName());
		Shader->SetObjectField(TEXT("before"), StatsJson(Before));
		Shader->SetObjectField(TEXT("after"), StatsJson(After));
		Out->SetObjectField(TEXT("shader"), Shader);
		if (!After.bCompiled)
		{
			bAccept = false;
			Verdict = TEXT("the rewritten material does not compile");
		}
		// Work moved to the vertex shader may add vertex instructions: worth it only for fewer pixel instructions. Texture
		// samples are compared in total: the statistics move samples between the stages when an interpolator is added (on
		// SF_VULKAN_SM5 a material with no texture went from 3 vertex and 0 pixel samples to 0 and 3).
		else if (Before.bCompiled && (After.Pixel > Before.Pixel || After.PixelSamples + After.VertexSamples > Before.PixelSamples + Before.VertexSamples
			|| After.Samplers > Before.Samplers
			|| (After.Vertex > Before.Vertex && !(Result.Interpolation.Classes.Num() > 0 && After.Pixel < Before.Pixel))))
		{
			bAccept = false;
			Verdict = FString::Printf(TEXT("the compiler measured no gain (pixel %d -> %d, vertex %d -> %d)"), Before.Pixel, After.Pixel, Before.Vertex, After.Vertex);
		}
		else if (Before.bCompiled && After.Pixel == Before.Pixel && After.Vertex == Before.Vertex && Result.Write.Added >= Result.Write.Removed)
		{
			bAccept = false;
			Verdict = TEXT("same instruction counts and no fewer expressions");
		}
		else
		{
			Verdict = FString::Printf(TEXT("pixel shader %d -> %d instructions, vertex %d -> %d, texture samples %d -> %d"),
				Before.Pixel, After.Pixel, Before.Vertex, After.Vertex, Before.PixelSamples, After.PixelSamples);
		}
	}
	else if (Result.Ops.Num() > 0)
	{
		Verdict = Material ? TEXT("not measured: the model cost is the only evidence")
			: TEXT("not measured (a Material Function compiles only inside a material): the model cost is the only evidence");
		bAccept = Predicted > Result.Costs.PerNode;
	}
	Out->SetBoolField(TEXT("improves"), bAccept);
	Out->SetStringField(TEXT("verdict"), Verdict);

	bool bApplied = false, bSaved = false;
	if (bApply && bAccept)
	{
		FMcpIrApplyResult Applied;
		const McpGraphIr::EMcpApplyEnd End = McpGraphIr::ApplyAllOrNone(*Adapter, *Asset, Result.Ops, Applied);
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
	const FString Message = bApplied ? FString::Printf(TEXT("Simplified %s: %s."), *Asset->GetName(), *Verdict)
		: FString::Printf(TEXT("%s: %s%s."), *Asset->GetName(), *Verdict, bAccept && !bApply ? TEXT(" (dry run: pass apply true to make the change)") : TEXT(""));
	Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Out);
	return true;
}
} // namespace McpMaterialEGraph
