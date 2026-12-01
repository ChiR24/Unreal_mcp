// Copyright (c) 2025 EngineWire Contributors
//
// Shared pieces of library learning (Public/McpEGraphBabble.h): pattern helpers, anti-unification and beam extraction.

#pragma once

#include "CoreMinimal.h"
#include "McpEGraphBabble.h"

namespace McpEGraphBabbleDetail
{
bool IsVar(const FMcpTerm& Term);
/** Nodes of the pattern that are not variables. */
int32 BodySize(const FMcpTerm& Pattern);
/** Leaves of the pattern that are not variables (constants, names). */
int32 ConcreteLeaves(const FMcpTerm& Pattern);
/** The pattern with its variables renamed ?x0, ?x1, ... in order of first appearance; OutArity is their number, and
 *  OutNames (when given) the names they had. */
FMcpTerm Canonical(const FMcpTerm& Pattern, int32& OutArity, TArray<FName>* OutNames = nullptr);

/** Sum of the node costs of a term (variables free). */
double TermCost(const FMcpTerm& Term, const FMcpNodeCost& Cost, const FMcpEGraph& Graph);

/** Every class reachable from the roots through any node. */
TSet<FMcpEClassId> Reachable(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots);

struct FCandidate
{
	FMcpTerm Body;
	int32 Arity = 0;
	int32 Size = 0;
	/** Distinct classes it is known to match (from anti-unification, then e-matching), and its saving: uses x
	 *  (size - 1) - size. */
	int32 Uses = 0;
	double Saving = 0.0;
	/** Where it applies and with what inputs: from anti-unification (both classes of every pair it came from). */
	TMap<FMcpEClassId, FMcpSubst> Sites;
};

/** Anti-unifies pairs of reachable classes that share an operator; the distinct canonical patterns it finds. */
TArray<FCandidate> AntiUnify(const FMcpEGraph& Graph, const TSet<FMcpEClassId>& Classes, const FMcpLibOptions& Options, int32& OutPairs);

/** Babble's beam extraction: the libraries (indices into Defs) whose use minimizes the roots' tree cost plus each
 *  used library's definition cost. LibOf maps an application operator to its index. */
TArray<int32> BeamSelect(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TSet<FMcpEClassId>& Classes,
	const TMap<FName, int32>& LibOf, TConstArrayView<double> Defs, TConstArrayView<int32> EstimatedUses, const FMcpLibOptions& Options);

/** Extracts the corpus with the chosen libraries (Result.Libraries indexed by LibOf), and with bDagCost first drops
 *  each library whose removal does not make the corpus's DAG cost worse; fills the costs, uses and rewritten terms. */
bool Finish(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FName, int32>& LibOf, TArray<int32>& Chosen,
	const FMcpNodeCost& Base, const FMcpLibOptions& Options, FMcpLibResult& Result);
} // namespace McpEGraphBabbleDetail
