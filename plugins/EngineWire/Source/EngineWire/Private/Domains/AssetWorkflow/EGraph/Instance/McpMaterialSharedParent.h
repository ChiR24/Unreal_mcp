// Copyright (c) 2025 EngineWire Contributors
//
// Shared parents (manage_asset share_material_parents; T059, plan engine E4): materials that compute the same thing up
// to their constants become one parent material with a material instance each, so they compile one shader map and
// one set of pipeline states instead of one per material. No shader compiler can do this: each material is compiled
// on its own, and two materials that differ in one constant are two shader maps, two sets of PSOs to precache.
//
// A material is lowered as a pattern: every constant it holds is a site, a symbol of its own. The other materials are
// lowered as they are into one e-graph saturated under the material rules, and the pattern is e-matched against each
// one's outputs: a site matches any constant (one value per site across the match), everything else must match a node
// of the same operator and settings, so a material written another way (0.5 + 0.5 * x against x * 0.5 + 0.5) still
// matches through its equal forms. A match is the proof: the material is equal, under the rules, to the pattern with
// its own values at the sites. Sites whose value differs across the group become parameters of the parent; parameters
// the materials already have are matched by name (their defaults left out), so each instance sets its own; static
// parameters keep their defaults, since an instance that sets one compiles a permutation of its own.

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

class UMaterial;

namespace McpMaterialEGraph
{
/** A constant of the pattern material: where it lives and its value there. */
struct FConstantSite
{
	FString Node;
	FString Prop;
	/** The input the constant feeds when it is an unwired input's own value; empty for a Constant expression. */
	FString Pin;
	int32 Component = 0;
	double Value = 0.0;
};

/** A material lowered with its constants as sites. */
struct FSitePattern
{
	FMcpEGraph Graph{&Analysis()};
	McpIrEGraph::FLowering Lowering;
	TArray<FConstantSite> Sites;
	TMap<FName, int32> SiteOfAtom;
};

/** Lowers Document as a pattern over its constants (parameter defaults left out of keys). */
bool LowerPattern(const FMcpIrDocument& Document, const FWidthOf& WidthOf, FSitePattern& Out, FString& OutError);

/** Site values (one per site the outputs reach) that make Pattern compute what Target's outputs compute. */
struct FSiteMatch
{
	bool bMatched = false;
	TMap<int32, double> Values;
	FString Why;
	int64 Steps = 0;
};

/** E-matches every wired material output of Pattern against the same output of Target (lowered into the saturated
 *  Graph); the two must wire the same outputs. */
FSiteMatch MatchPattern(const FSitePattern& Pattern, const FMcpEGraph& Graph, const McpIrEGraph::FLowering& Target, int64 MaxSteps = 2000000);

/** A parameter the shared parent gets where its members' constants differ: a scalar for a Constant or an unwired
 *  input's value, a vector for a Constant2/3/4Vector (every component, whichever differ). */
struct FSharedParameter
{
	FString Name;
	bool bVector = false;
	/** The site of each component (INDEX_NONE where no output reads that component), and the parent's own values. */
	TArray<int32> Sites;
	TArray<double> Default;
	FString Node, Pin;
};

/** The parameters for the sites in Varying, and the ops that make Ir (the pattern's own graph) read them: a constant
 *  expression is replaced by a parameter, an unwired input gets one wired in. */
// The components a material expression output carries (R, G, B, A).
struct FComponents
{
	bool R = false, G = false, B = false, A = false;
	bool operator==(const FComponents& Other) const { return R == Other.R && G == Other.G && B == Other.B && A == Other.A; }
};

// The components an expression class's output (by the name export gives it) carries; an unmasked output its whole value.
bool OutputComponents(UClass& Class, const FString& Pin, FComponents& Out);

// The vector parameter's output that carries these components, if this engine's vector parameter has one.
bool VectorParameterPin(const FComponents& Wanted, FString& OutPin);

bool ParentOps(const FMcpIrGraph& Ir, const FSitePattern& Pattern, const TSet<int32>& Varying, TArray<FSharedParameter>& OutParameters,
	TArray<FMcpIrOp>& OutOps, FString& OutError);

/** A member's value of a parameter: its matched site values, the parent's where a site was not read. */
TArray<double> MemberValue(const FSharedParameter& Parameter, const TMap<int32, double>& Values);
} // namespace McpMaterialEGraph
