// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset suggest_material_functions (babble library learning): the subgraphs a set of materials
// repeats, as candidate Material Functions. Every material is lowered into one e-graph and saturated under the material
// rules, so a subgraph written two ways (a * b and b * a, x / 2 and x * 0.5) is one candidate; McpLearnLibrary then
// anti-unifies its classes and keeps, by beam extraction, the abstractions that make the whole set smallest with each
// function's body counted once, pruned to those that lower the set's node count as graphs. Read only: the functions are reported, not made.

#include "Domains/AssetWorkflow/EGraph/Library/McpMaterialLibrary.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Materials/Material.h"

namespace McpMaterialEGraph
{
FMcpLibOptions MaterialLibraryOptions()
{
	FMcpLibOptions Options;
	// A function input is a value of known width (a scalar or a 2- to 4-vector), never a swizzle's letters or a key.
	Options.CanAbstract = [](const FMcpEGraph& G, FMcpEClassId Class)
	{
		const FMcpEClassData& Data = G.Data(Class);
		return Data.Width >= 1 && Data.Width <= 4 && !G.Class(Class).Nodes.ContainsByPredicate([](const FMcpENode& Node) { return Node.IsSym(); });
	};
	Options.MinConcreteLeaves = 1; // a constant, a swizzle, a parameter's or texture's name: a function worth naming
	Options.bDagCost = true; // a material is a graph: a shared expression is one node
	Options.BodyRules = Rules();
	Options.BodyAnalysis = &Analysis();
	return Options;
}

bool LearnMaterialFunctions(const TArray<UMaterial*>& Materials, const FMcpLibOptions& Options, const FMcpRunnerLimits& Limits, FLearned& Out, FString& Error)
{
	// Parameter defaults are not part of a subgraph's shape: a function takes the parameter as an input.
	FLowerOptions Lower;
	Lower.bParameterDefaultsInKey = false;
	ReadAll(Materials, Lower, Limits, Out.Graph, Out.Reads, Out.Report, Out.Skipped);
	TArray<FMcpEClassId> Roots;
	for (int32 Index = 0; Index < Out.Reads.Num(); ++Index)
	{
		for (const McpIrEGraph::FConsumer& Consumer : Out.Reads[Index].Lowering.Consumers)
		{
			Roots.Add(Consumer.Class);
			Out.RootMaterial.Add(Index);
		}
	}
	if (Roots.Num() == 0)
	{
		Error = TEXT("no material given has a wired output");
		return false;
	}
	Out.Library = McpLearnLibrary(Out.Graph, Roots, Options);
	Error = Out.Library.Error;
	return Out.Library.bOk;
}

bool HandleSuggestFunctions(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<UMaterial*> Materials;
	FString Error;
	int32 NotRead = 0;
	if (!Collect(Payload, Materials, Error, NotRead))
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FMcpLibOptions Options = MaterialLibraryOptions();
	double Number = 0.0;
	Options.MinUses = Payload->TryGetNumberField(TEXT("minUses"), Number) ? FMath::Max(2, int32(Number)) : 2;
	Options.MaxArity = Payload->TryGetNumberField(TEXT("maxInputs"), Number) ? FMath::Clamp(int32(Number), 1, 8) : 4;
	Options.MaxLibraries = Payload->TryGetNumberField(TEXT("maxFunctions"), Number) ? FMath::Clamp(int32(Number), 1, 32) : 12;
	FLearned State;
	if (!LearnMaterialFunctions(Materials, Options, LimitsFrom(Payload, 8, 100000, 10.0), State, Error))
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("EGRAPH_FAILED"));
		return true;
	}
	const FMcpLibResult& Learned = State.Library;
	const TArray<FRead>& Reads = State.Reads;
	const TArray<int32>& RootMaterial = State.RootMaterial;
	const FMcpRunReport& Report = State.Report;
	const TArray<FString>& Skipped = State.Skipped;

	TArray<TSharedPtr<FJsonValue>> Functions;
	for (const FMcpLibrary& Library : Learned.Libraries)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("function"), Library.Op.ToString());
		Row->SetStringField(TEXT("body"), Library.Body.ToString());
		Row->SetNumberField(TEXT("inputs"), Library.Arity);
		Row->SetNumberField(TEXT("uses"), Library.Uses);
		Row->SetNumberField(TEXT("bodyNodes"), Library.BodyCost);
		Row->SetNumberField(TEXT("nodesSaved"), Library.Uses * (Library.BodyCost - 1.0) - Library.BodyCost);
		TArray<FString> Paths;
		for (int32 Root : Library.Roots)
		{
			const FString Path = Reads[RootMaterial[Root]].Material->GetPathName();
			if (!Paths.Contains(Path))
			{
				Paths.Add(Path);
			}
		}
		Row->SetArrayField(TEXT("materials"), McpHandlerUtils::ToJsonStringArray(Paths));
		Functions.Add(MakeShared<FJsonValueObject>(Row));
	}
	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetNumberField(TEXT("materialsRead"), Reads.Num());
	ReportNotRead(Out, NotRead);
	Out->SetArrayField(TEXT("skipped"), McpHandlerUtils::ToJsonStringArray(Skipped));
	Out->SetArrayField(TEXT("functions"), Functions);
	Out->SetNumberField(TEXT("nodesBefore"), Learned.CostBefore);
	Out->SetNumberField(TEXT("nodesAfter"), Learned.CostAfter);
	Out->SetNumberField(TEXT("graphNodesBefore"), Learned.DagBefore);
	Out->SetNumberField(TEXT("graphNodesAfter"), Learned.DagAfter);
	Out->SetNumberField(TEXT("pairsAntiUnified"), Learned.PairsTried);
	Out->SetNumberField(TEXT("candidates"), Learned.Candidates);
	Out->SetNumberField(TEXT("seconds"), Learned.Seconds);
	TSharedPtr<FJsonObject> Phases = MakeShared<FJsonObject>();
	Phases->SetNumberField(TEXT("antiUnify"), Learned.AntiUnifySeconds);
	Phases->SetNumberField(TEXT("match"), Learned.MatchSeconds);
	Phases->SetNumberField(TEXT("beam"), Learned.BeamSeconds);
	Out->SetObjectField(TEXT("phaseSeconds"), Phases);
	TSharedPtr<FJsonObject> Saturation = MakeShared<FJsonObject>();
	Saturation->SetStringField(TEXT("stop"), Report.StopText());
	Saturation->SetNumberField(TEXT("eNodes"), Report.Nodes);
	Saturation->SetNumberField(TEXT("eClasses"), Report.Classes);
	Saturation->SetNumberField(TEXT("seconds"), Report.Seconds);
	Out->SetObjectField(TEXT("saturation"), Saturation);
	Bridge->SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("%d material(s): %d function(s) would take the set from %.0f to %.0f graph nodes (%.0f to %.0f as trees; each body counted once)."),
			Reads.Num(), Functions.Num(), Learned.DagBefore, Learned.DagAfter, Learned.CostBefore, Learned.CostAfter), Out);
	return true;
}
} // namespace McpMaterialEGraph
