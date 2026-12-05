// Copyright (c) 2025 EngineWire Contributors
//
// The simplify_material_graph pipeline: export the graph IR, lower it, saturate under the material rules, extract the
// cheapest graph under the cost model and write it back as ops; and the transient twin the ops are checked on.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Materials/Material.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace McpMaterialEGraph
{
bool ParseMode(const FString& Text, EMcpExtractMode& Out)
{
	if (Text.IsEmpty() || Text == TEXT("exact_dag"))
	{
		Out = EMcpExtractMode::ExactDag;
	}
	else if (Text == TEXT("greedy_dag"))
	{
		Out = EMcpExtractMode::GreedyDag;
	}
	else if (Text == TEXT("tree"))
	{
		Out = EMcpExtractMode::Tree;
	}
	else
	{
		return false;
	}
	return true;
}

TArray<TSharedPtr<FJsonValue>> AppliedJson(const FMcpRunReport& Report)
{
	TArray<TPair<FString, int32>> Items;
	for (const TPair<FString, int32>& Item : Report.Applied)
	{
		Items.Add(Item);
	}
	Items.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B) { return A.Value > B.Value; });
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const TPair<FString, int32>& Item : Items)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("rule"), Item.Key);
		Row->SetNumberField(TEXT("unions"), Item.Value);
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}

// The value each wired material output computes, before and after, as e-graph terms (cut when long). Terms are per
// root, and the roots are every consumer in order; the material's own outputs are the ones shown.
TArray<TSharedPtr<FJsonValue>> OutputsJson(const McpIrEGraph::FLowering& Lowering, const FMcpExtraction& Extraction, const FMcpExtraction& Original)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	auto Cut = [](const FString& Text) { return Text.Len() > 600 ? Text.Left(600) + TEXT(" ...") : Text; };
	for (int32 Index = 0; Index < Lowering.Consumers.Num(); ++Index)
	{
		const McpIrEGraph::FConsumer& Consumer = Lowering.Consumers[Index];
		if (Consumer.Node != TEXT("Material"))
		{
			continue;
		}
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("output"), Consumer.Pin);
		if (Original.Terms.IsValidIndex(Index))
		{
			Row->SetStringField(TEXT("before"), Cut(Original.Terms[Index].ToString()));
		}
		if (Extraction.Terms.IsValidIndex(Index))
		{
			Row->SetStringField(TEXT("after"), Cut(Extraction.Terms[Index].ToString()));
		}
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}

// The term the material computes now: extraction over the e-graph as lowered, before any rule ran.
FMcpExtraction ExtractAsIs(const FMcpEGraph& Lowered, const TArray<FMcpEClassId>& Roots, const FMcpNodeCost& Cost)
{
	return McpExtract(Lowered, Roots, Cost, EMcpExtractMode::GreedyDag, 1.0);
}


bool Simplify(UObject& Asset, const IMcpGraphIrAdapter& Adapter, const TSharedPtr<FJsonObject>& Payload, FMcpEGraph& Graph, FSimplifyResult& Out)
{
	FMcpIrDocument Document;
	if (!Adapter.Export(Asset, Document, Out.Error))
	{
		Out.Code = TEXT("EXPORT_FAILED");
		return false;
	}
	if (const FMcpIrGraph* Expressions = Document.FindGraph(TEXT("Expressions")))
	{
		Out.IrNodesBefore = Expressions->Nodes.Num();
	}
	if (!Lower(Document, LiveWidths(Asset), Graph, Out.Lowering, Out.Error))
	{
		Out.Code = TEXT("NOT_A_MATERIAL_GRAPH");
		return false;
	}
	TArray<FMcpEClassId> Roots;
	for (const McpIrEGraph::FConsumer& Consumer : Out.Lowering.Consumers)
	{
		Roots.Add(Consumer.Class);
	}
	if (Roots.Num() == 0)
	{
		Out.Error = TEXT("nothing is wired to the material's outputs");
		Out.Code = TEXT("NOTHING_TO_SIMPLIFY");
		return false;
	}
	Out.Costs = LoadCosts();
	const FMcpNodeCost Cost = CostFunction(Out.Costs);
	Out.Before = ExtractAsIs(Graph, Roots, Cost);
	EMcpExtractMode Mode = EMcpExtractMode::ExactDag;
	if (!ParseMode(GetJsonStringField(Payload, TEXT("extraction")), Mode))
	{
		Out.Error = TEXT("extraction is tree, greedy_dag or exact_dag");
		Out.Code = TEXT("INVALID_ARGUMENT");
		return false;
	}
	const double ExtractSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("extractSeconds"), 5.0), 0.1, 120.0);
	const FMcpRunnerLimits Limits = LimitsFrom(Payload, 16, 20000, 4.0);

	// The baseline: the same graph lowered again and saturated under only what the compiler does itself, extracted the
	// same way. The gain of a rewrite is against this, not against the graph as drawn.
	{
		FMcpEGraph AsCompiled(&Analysis());
		McpIrEGraph::FLowering Again;
		FString Ignored;
		if (Lower(Document, LiveWidths(Asset), AsCompiled, Again, Ignored))
		{
			TArray<FMcpEClassId> CompiledRoots;
			for (const McpIrEGraph::FConsumer& Consumer : Again.Consumers)
			{
				CompiledRoots.Add(Consumer.Class);
			}
			McpRunEqualitySaturation(AsCompiled, CompilerRules(), Limits);
			Out.Compiled = McpExtract(AsCompiled, CompiledRoots, Cost, Mode, ExtractSeconds);
		}
	}

	FRuleOptions RuleOptions;
	RuleOptions.bFastMath = GetJsonBoolField(Payload, TEXT("fastMath"), true);
	const TArray<FMcpRewrite> RuleSet = Rules(RuleOptions);
	Out.Report = McpRunEqualitySaturation(Graph, RuleSet, Limits);
	Out.Extraction = McpExtract(Graph, Roots, Cost, Mode, ExtractSeconds);
	if (!Out.Extraction.bOk)
	{
		Out.Error = Out.Extraction.Error;
		Out.Code = TEXT("EXTRACTION_FAILED");
		return false;
	}
	FWriteOptions WriteOptions;
	WriteOptions.bKeepParameters = GetJsonBoolField(Payload, TEXT("keepParameters"), true);
	// Per-pixel math that interpolates exactly goes to the vertex shader: surface materials only (other domains have
	// no vertex stage of their own to interpolate from).
	const UMaterial* Surface = Cast<UMaterial>(&Asset);
	if (GetJsonBoolField(Payload, TEXT("interpolate"), true) && Surface && Surface->MaterialDomain == MD_Surface)
	{
		Out.Interpolation = PlanInterpolation(*Document.FindGraph(TEXT("Expressions")), Graph, Out.Lowering, Out.Extraction, Cost);
		WriteOptions.Interpolate = Out.Interpolation.Classes;
	}
	if (!Write(Document, Graph, Out.Lowering, Out.Extraction, WriteOptions, Out.Ops, Out.Write, Out.Error))
	{
		Out.Code = TEXT("WRITE_FAILED");
		return false;
	}
	return true;
}

// The ops applied to a transient twin of the material, held against garbage collection (applying recompiles, which
// collects garbage, and nothing else references the twin); null with why when they do not apply.
TStrongObjectPtr<UMaterial> Twin(UMaterial& Material, const IMcpGraphIrAdapter& Adapter, const TArray<FMcpIrOp>& Ops, FString& OutError)
{
	TStrongObjectPtr<UMaterial> Copy(DuplicateObject<UMaterial>(&Material, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), FName(*(Material.GetName() + TEXT("_EGraph"))))));
	if (!Copy)
	{
		OutError = TEXT("the material could not be copied");
		return Copy;
	}
	Copy->SetFlags(RF_Transient);
	FMcpIrApplyResult Result;
	if (!Adapter.Apply(*Copy, Ops, Result))
	{
		OutError = FString::Printf(TEXT("op %d did not apply: %s"), Result.FailedOp, *Result.Error);
		Copy->MarkAsGarbage();
		Copy.Reset();
	}
	return Copy;
}
} // namespace McpMaterialEGraph
