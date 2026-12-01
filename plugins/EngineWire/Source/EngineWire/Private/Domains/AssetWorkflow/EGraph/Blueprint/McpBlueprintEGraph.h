// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpIrEGraph.h"
#include "McpEGraph.h"
#include "McpGraphIr.h"

/**
 * Blueprint pure graphs as e-graph terms (plan engine E4, Blueprint graph cleanup), lowered from the graph IR of one
 * Blueprint graph and written back to it as IR ops.
 *
 * What is modelled: calls to KismetMathLibrary's double, integer and boolean operators (plain or promotable call
 * nodes), with Kismet's own semantics, checked against its source: a divide by zero is 0, a square root of a negative
 * number is 0, integer arithmetic wraps at 32 bits, FClamp and Clamp are FMath::Clamp, Lerp is A + Alpha * (B - A).
 * Reroute knots are the value they route. An unwired input is its literal default.
 *
 * Everything else that produces a value is an opaque node over a key and its inputs, so its inputs are still
 * simplified. A pure node runs again for every impure node that reads it, so two pure nodes with the same key and
 * inputs give the same value and may be one node, but only when the node is deterministic: variable reads, self and
 * the modelled math. Any other pure call (a random number, a clock read, a call into user code) keeps its node id in
 * its key and is never merged. Impure nodes are boundaries: their outputs are opaque, their wired inputs are roots.
 */
namespace McpBlueprintEGraph
{
enum EFlag : uint32
{
	TypeDouble = 1u << 0,
	TypeInt = 1u << 1,
	TypeBool = 1u << 2,
};

class FAnalysis final : public IMcpEGraphAnalysis
{
public:
	virtual void Make(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out) const override;
};

const FAnalysis& Analysis();

/** A KismetMathLibrary function the e-graph models: its operator, input pins in order, and the pin type it returns. */
struct FMathFunction
{
	FName Op;
	const TCHAR* Function = nullptr;
	TArray<const TCHAR*, TInlineAllocator<3>> Inputs;
	uint32 Type = 0;
};

/** The modelled function a call node's kind names, or null. */
const FMathFunction* FunctionForKind(const FString& Kind);
/** The modelled function computing Op, or null. */
const FMathFunction* FunctionForOp(FName Op);
/** The node kind that adds a plain call to Function. */
FString CallKind(const FMathFunction& Function);
/** Input Index's type flag (an operand's type, or bool for a select's bPickA). */
uint32 InputType(const FMathFunction& Function, int32 Index);
/** A pin default as the Blueprint editor reads it back exactly ("true", "7", "0.10000000000000001"). */
FString LiteralText(double Value, uint32 Type);

/** One lowered graph: RoutedFrom maps each wired (node, input pin) to the producer its wire reaches through knots,
 *  so a writer can leave a wire (and its knots) alone when it already brings the chosen value. */
struct FBlueprintLowering : McpIrEGraph::FLowering
{
	TMap<TPair<FString, FString>, TPair<FString, FString>> RoutedFrom;
	TSet<FString> Knots;
};

bool Lower(const FMcpIrDocument& Document, const FString& GraphName, FMcpEGraph& Graph, FBlueprintLowering& Out, FString& OutError);

struct FRuleOptions
{
	/** Identities exact in real arithmetic but not for every double (x * 0 = 0 fails for infinities and NaN, x + 0 = x
	 *  for -0, reassociation rounds differently). Off for graphs whose function cannot be run to check the result. */
	bool bFastMath = false;
};

TArray<FMcpRewrite> Rules(const FRuleOptions& Options = FRuleOptions());

/** One Blueprint VM call per modelled node, nothing for a literal, one per kept opaque node. */
FMcpNodeCost CostFunction();

bool Write(const FMcpIrDocument& Document, const FString& GraphName, const FMcpEGraph& Graph, const FBlueprintLowering& Lowering,
	const FMcpExtraction& Extraction, TArray<FMcpIrOp>& OutOps, McpIrEGraph::FWriteStats& OutStats, FString& OutError);

/** (X:Kind key inputs...): one unmodelled node; Value 1 when it is impure. Its outputs are (Out call index). */
FName OpaqueOp(const FString& Kind);
bool IsOpaqueOp(FName Op);
FName ProjOp();
/** KismetSystemLibrary MakeLiteralInt, Float, Double or Bool: its value is its Value input. */
bool IsLiteralCall(const FString& Kind);
/** Two nodes of this kind with the same inputs give the same value wherever they are read (VariableGet, Self, math). */
bool IsDeterministic(const FString& Kind);
} // namespace McpBlueprintEGraph
