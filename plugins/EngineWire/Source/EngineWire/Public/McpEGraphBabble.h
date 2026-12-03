// Copyright (c) 2025 EngineWire Contributors
//
// Library learning over an e-graph, after babble (Cao, Kunkel, Polikarpova et al., "babble: Learning Better
// Abstractions with E-Graphs and Anti-Unification", POPL 2023). A corpus of terms (several materials, several graphs)
// is one e-graph, saturated with the language's rewrites so that equal forms are found before abstracting:
//
// 1. Anti-unification of e-classes: for pairs of classes whose nodes share an operator, the patterns that generalize
//    both (a variable where the two differ, the shared node where they agree), over every node pair of the two classes,
//    so a pattern can match one term in one rewritten form and another term in another. A variable is named by the
//    pair of classes it stands for, so a pair that comes back twice is one variable: (f ?x ?x) is found, not only
//    (f ?x ?y).
// 2. The candidates that save size: matched in the e-graph, each candidate's uses times its body size, less the cost
//    of defining it.
// 3. Rewriting with the library: an application node (Lib:k args...) joins every class a candidate matches.
// 4. Beam extraction (babble's targeted selection): each class keeps up to Beam pairs (libraries used, cost),
//    combining its children's, so the libraries chosen are the ones that pay for their definitions across the whole
//    corpus; the roots' best pair names the library, and a tree extraction with only those applications allowed gives
//    the rewritten corpus.
//
// Costs are tree costs (AST size by default), as in babble; with bDagCost the libraries beam extraction chose are then
// pruned to those that lower the corpus's DAG cost. A library body is a pattern of the language's own nodes:
// it does not call another library (babble's nested abstractions are learned in further rounds; one round here).

#pragma once

#include "CoreMinimal.h"
#include "McpEGraph.h"

struct ENGINEWIRE_API FMcpLibOptions
{
	/** Most variables an abstraction takes. */
	int32 MaxArity = 4;
	/** Fewest distinct classes a candidate must match. */
	int32 MinUses = 2;
	/** Largest body, in nodes that are not variables. */
	int32 MaxBodySize = 24;
	/** Patterns kept for one pair of classes (most specific first). */
	int32 PatternsPerPair = 6;
	/** Class pairs anti-unified at the top, and in all (memoized pairs below them). */
	int32 MaxTopPairs = 20000;
	int32 MaxPairs = 200000;
	/** Nodes the e-matching of one candidate may visit per class, for sites anti-unification did not reach. */
	int64 MatchSteps = 20000;
	/** Candidates that go on to extraction, best estimated saving first. */
	int32 MaxCandidates = 64;
	/** Pairs (libraries, cost) each class keeps in beam extraction, and the most libraries one pair holds. */
	int32 Beam = 8;
	int32 MaxLibraries = 12;
	/** Fewest concrete leaves (constants, names) a body must hold: 0 keeps pure shapes such as x * (y * z), which save
	 *  nodes but name nothing a person would make a function of. */
	int32 MinConcreteLeaves = 0;
	/** A concrete subterm an abstraction may keep where two classes are one (a constant, a swizzle), in nodes. */
	int32 MaxConcreteSize = 3;
	/** The rewrites (and the analysis they read) a chosen body is simplified under before it is costed: anti-unification
	 *  over a saturated e-graph may have taken any of a class's equal forms, (x * -1) * -1 as well as x. None: kept. */
	TArray<FMcpRewrite> BodyRules;
	const IMcpEGraphAnalysis* BodyAnalysis = nullptr;
	/** Programs are graphs (a shared node is one node): the libraries kept are those that lower the corpus's DAG cost,
	 *  extracted greedily by DAG cost. Off: tree cost throughout, as babble. */
	bool bDagCost = false;
	/** A node's own cost (AST size when unset). */
	FMcpNodeCost Cost;
	/** Whether a class may be a variable (an input of the abstraction). Unset: any class that is not a symbol leaf. */
	TFunction<bool(const FMcpEGraph&, FMcpEClassId)> CanAbstract;
};

struct ENGINEWIRE_API FMcpLibrary
{
	/** The application operator in the rewritten corpus: Lib:<index>. */
	FName Op;
	/** The body, with variables ?x0, ?x1, ... in order of first appearance. */
	FMcpTerm Body;
	int32 Arity = 0;
	/** Applications in the rewritten corpus (one shared by several places of a root counted once for it), and the cost
	 *  of the body (what defining it costs). */
	int32 Uses = 0;
	double BodyCost = 0.0;
	/** The roots whose rewritten term applies it. */
	TArray<int32> Roots;
};

struct ENGINEWIRE_API FMcpLibResult
{
	bool bOk = false;
	FString Error;
	TArray<FMcpLibrary> Libraries;
	/** The corpus rewritten with the libraries, one term per root; empty when bRewrittenTruncated. */
	TArray<FMcpTerm> Rewritten;
	/** The rewritten terms would pass the extraction's node budget unfolded (FMcpExtraction::bTermsTruncated). */
	bool bRewrittenTruncated = false;
	/** Tree cost of the corpus without libraries; with them, counting each body once. */
	double CostBefore = 0.0, CostAfter = 0.0;
	/** The same with every distinct subterm paid once (DAG cost: what a shader graph's nodes are). */
	double DagBefore = 0.0, DagAfter = 0.0;
	int32 PairsTried = 0, Candidates = 0;
	/** Where the time went: anti-unification; e-matching the candidates, simplifying bodies and adding applications;
	 *  beam extraction. */
	double Seconds = 0.0, AntiUnifySeconds = 0.0, MatchSeconds = 0.0, BeamSeconds = 0.0;
};

/** Learns a library over the roots of a (saturated, rebuilt) e-graph; adds the application nodes to it. */
ENGINEWIRE_API FMcpLibResult McpLearnLibrary(FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const FMcpLibOptions& Options = FMcpLibOptions());

/** Whether an operator is a library application (Lib:k): an analysis gives it no facts of its own, since its class
 *  already holds the body it stands for. */
ENGINEWIRE_API bool McpIsLibraryOp(FName Op);

/** The body with its variables replaced by the arguments (an application unfolded). */
ENGINEWIRE_API FMcpTerm McpLibInline(const FMcpTerm& Body, TConstArrayView<FMcpTerm> Arguments);
