// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "McpEGraphRewrite.h"
#include "McpEGraphTerms.h"
#include "Templates/Function.h"

/**
 * An e-graph with equality saturation, after egg (Willsey et al., POPL 2021): a set of terms closed under rewrites,
 * kept as e-classes of equivalent e-nodes, so every rewrite adds facts and none destroys a form an earlier one found.
 *
 * - Hash-consing: an e-node (operator, leaf value, child e-classes) is stored once; adding it again returns its class.
 * - Union-find over e-class ids, with deferred rebuilding: Union only records the merge, Rebuild restores the
 *   congruence invariant (equal children make equal parents) and the hash-cons in one pass, as egg's rebuild does.
 * - E-class analysis: every class carries data merged as a semilattice (a constant value, a vector width, a list
 *   length; IMcpEGraphAnalysis), and an analysis may add nodes to a class (constant folding).
 * - E-matching: a pattern compiles to a small program of bind and compare instructions run over candidate classes
 *   (the e-matching machine of de Moura and Bjorner that egg uses), giving every substitution of its variables.
 * - Rewrites: pattern to pattern with an optional condition, pattern to a computed class (a dynamic applier), or a
 *   searcher and applier of the caller's own (set-level rules such as Szalinski's list solvers).
 * - Runner: search all rules, then apply all matches, then rebuild, until saturation or a limit (iterations, nodes,
 *   seconds), with egg's backoff scheduler banning a rule that matches too often so the others still get to run.
 * - Extraction: the cheapest term of a class by a cost function, by tree cost (egg's fixpoint extractor), by DAG cost
 *   where a shared subterm is paid once (greedy over cost sets), or exactly by DAG cost with an answer-set solver.
 * - Explanations: every union keeps its reason (a rule name or congruence) in a proof forest, so the chain of
 *   rewrites that made two terms equal can be read back.
 *
 * Game thread or any one thread at a time; nothing here touches UObjects.
 */
class ENGINEWIRE_API FMcpEGraph
{
public:
	/** Analysis may be null (the default: numbers only). The graph does not own it; it must outlive the graph. */
	explicit FMcpEGraph(const IMcpEGraphAnalysis* InAnalysis = nullptr);
	// A graph is moved, never copied: its classes are held by unique pointers. Said outright because MSVC generates an
	// exported class's copy operations whether or not anything calls them, and these did not compile.
	FMcpEGraph(const FMcpEGraph&) = delete;
	FMcpEGraph& operator=(const FMcpEGraph&) = delete;
	FMcpEGraph(FMcpEGraph&&) = default;
	FMcpEGraph& operator=(FMcpEGraph&&) = default;

	FMcpEClassId Add(FMcpENode Node);
	FMcpEClassId AddTerm(const FMcpTerm& Term);
	FMcpEClassId AddNum(double Value);
	FMcpEClassId AddSym(FName Atom);
	FMcpEClassId AddOp(FName Op, TConstArrayView<FMcpEClassId> Children);
	/** The class a node already lives in (children canonicalized first), or INDEX_NONE. Does not add. */
	FMcpEClassId Lookup(FMcpENode Node) const;
	FMcpEClassId LookupTerm(const FMcpTerm& Term) const;

	/** Records that A and B are equal; true when they were not yet. Call Rebuild before searching again. */
	bool Union(FMcpEClassId A, FMcpEClassId B, FName Reason = NAME_None);
	/** Restores congruence and the hash-cons after unions (egg's rebuild); returns the unions it made. */
	int32 Rebuild();

	FMcpEClassId Find(FMcpEClassId Id) const;
	bool Equivalent(FMcpEClassId A, FMcpEClassId B) const { return Find(A) == Find(B); }
	const FMcpEClass& Class(FMcpEClassId Id) const;
	const FMcpEClassData& Data(FMcpEClassId Id) const { return Class(Id).Data; }
	/** Mutable data for an analysis' Modify; changes reach parents at the next rebuild through MarkChanged. */
	FMcpEClassData& MutableData(FMcpEClassId Id);
	void MarkChanged(FMcpEClassId Id);
	const IMcpEGraphAnalysis& Analysis() const { return *ActiveAnalysis; }

	/** Canonical class ids, in id order. */
	TArray<FMcpEClassId> Classes() const;
	/** Classes holding a node with this operator (valid after a rebuild). */
	const TArray<FMcpEClassId>& ClassesWithOp(FName Op) const;
	int32 NumClasses() const { return LiveClasses; }
	int32 NumNodes() const { return TotalNodes; }
	/** Unions the analysis found contradictory (two different constants made equal). */
	int32 Conflicts() const { return ConflictCount; }
	/** The same, by the reason of the union that made each ("analysis" for a class whose own data contradicted a
	 *  child's), so a wrong rule is named. */
	const TMap<FName, int32>& ConflictsByReason() const { return ConflictReasons; }
	/** The first conflicts in words: the reason, and the two sides' data and a node of each. */
	const TArray<FString>& ConflictNotes() const { return ConflictText; }
	/** True when the last change is not yet rebuilt. */
	bool IsDirty() const { return Pending.Num() > 0 || AnalysisPending.Num() > 0; }

	/** Explanations as egg's explain mode keeps them: off by default. On, a rewrite instantiates its left-hand side
	 *  as the e-nodes it matched, so the proof of a rule application also names the rules its match relied on. */
	void SetExplanations(bool bOn) { bExplain = bOn; }
	bool Explaining() const { return bExplain; }
	/** An e-node as a rule instantiates it: Add when explanations are off; on, the node with exactly these children
	 *  keeps an id of its own, joined to an existing node of the same canonical shape by congruence. */
	FMcpEClassId AddInstantiation(FMcpENode Node);

	/** Why A equals B, as egg explains it: the rewrites (rule names, "given" for a caller's union) on the path between
	 *  the two e-nodes in the proof forest, with each congruence step replaced by the explanations of its children
	 *  (f(a) = f(b) because a = b). Empty when they are not equal. */
	TArray<FName> Explain(FMcpEClassId A, FMcpEClassId B) const;

	/** Debug text: every class and its nodes. */
	FString Dump() const;

private:
	FMcpENode Canonical(FMcpENode Node) const;
	FMcpEClass& MutableClass(FMcpEClassId Id);
	void RebuildClasses();
	void RunAnalysis(FMcpEClassId Class);
	void ExplainInto(FMcpEClassId A, FMcpEClassId B, TArray<FName>& Out, TSet<TPair<FMcpEClassId, FMcpEClassId>>& Seen) const;

	const IMcpEGraphAnalysis* ActiveAnalysis;
	mutable TArray<FMcpEClassId> Parent;
	TArray<TUniquePtr<FMcpEClass>> Storage;
	TMap<FMcpENode, FMcpEClassId> Memo;
	TArray<TPair<FMcpENode, FMcpEClassId>> Pending;
	TArray<TPair<FMcpENode, FMcpEClassId>> AnalysisPending;
	TMap<FName, TArray<FMcpEClassId>> ByOp;
	int32 LiveClasses = 0;
	int32 TotalNodes = 0;
	int32 ConflictCount = 0;
	TMap<FName, int32> ConflictReasons;
	TArray<FString> ConflictText;
	void NoteConflict(FName Reason, const FMcpEClassData& A, const FMcpEClassData& B, const FMcpENode* NodeA, const FMcpENode* NodeB);

	// Every id is one e-node, kept as it was added (its children are the ids they were then), so a congruence edge of
	// the proof forest can be justified by its children. Memo maps a canonical node to the id of a node of that shape,
	// and a class's Parents hold each parent's own node id.
	TArray<FMcpENode> NodeOf;
	TMap<FMcpENode, FMcpEClassId> Exact;
	bool bExplain = false;

	// Proof forest over e-node ids: an undirected tree, edge reason per link.
	struct FProofEdge
	{
		FMcpEClassId To;
		FName Reason;
	};
	TArray<TArray<FProofEdge>> Proof;
};

enum class EMcpStopReason : uint8
{
	Saturated,
	IterationLimit,
	NodeLimit,
	TimeLimit,
};

struct ENGINEWIRE_API FMcpRunnerLimits
{
	int32 MaxIterations = 30;
	int32 MaxNodes = 20000;
	double MaxSeconds = 5.0;
	/** egg's BackoffScheduler: a rule whose matches pass MatchLimit << bans is banned for BanLength << bans iterations. */
	bool bBackoff = true;
	int32 MatchLimit = 1000;
	int32 BanLength = 5;
};

struct ENGINEWIRE_API FMcpRunReport
{
	EMcpStopReason Stop = EMcpStopReason::Saturated;
	int32 Iterations = 0;
	int32 Nodes = 0;
	int32 Classes = 0;
	double Seconds = 0.0;
	/** Where the time went, as egg's runner reports it: matching, applying matches, and rebuilding. */
	double SearchSeconds = 0.0, ApplySeconds = 0.0, RebuildSeconds = 0.0;
	/** Unions each rule made that changed the graph. */
	TMap<FString, int32> Applied;
	int32 Conflicts = 0;
	TMap<FName, int32> ConflictsByReason;
	FString StopText() const;
};

/** Equality saturation: search all rules, apply all matches, rebuild, until nothing changes or a limit is hit. */
ENGINEWIRE_API FMcpRunReport McpRunEqualitySaturation(FMcpEGraph& Graph, TConstArrayView<FMcpRewrite> Rules, const FMcpRunnerLimits& Limits = FMcpRunnerLimits());

/** A node's own cost (not counting its children). Return a negative value for a node never to choose. */
using FMcpNodeCost = TFunction<double(const FMcpEGraph&, const FMcpENode&)>;

/** AST size: every node costs 1. */
ENGINEWIRE_API FMcpNodeCost McpAstSizeCost();

enum class EMcpExtractMode : uint8
{
	/** Sum of node costs over the tree: a subterm used twice is paid twice (egg's Extractor). */
	Tree,
	/** Every distinct chosen node paid once, greedy over cost sets (extraction-gym's faster-greedy-dag). */
	GreedyDag,
	/** Every distinct chosen node paid once, minimal by an answer-set solver (one node per needed class, acyclic,
	 *  #minimize): proven optimal unless the budget ran out, then the best found, never worse than GreedyDag. */
	ExactDag,
};

struct ENGINEWIRE_API FMcpExtraction
{
	bool bOk = false;
	FString Error;
	/** One term per root, sharing subterms in value only (a term is a tree); empty when bTermsTruncated. */
	TArray<FMcpTerm> Terms;
	/** The terms would pass a million nodes unfolded (a shared subterm repeats in every tree that uses it), so none was
	 *  built: Choice is the result, and Error says so. */
	bool bTermsTruncated = false;
	/** The chosen node of every class the result uses. */
	TMap<FMcpEClassId, FMcpENode> Choice;
	/** Cost under the mode's own measure (tree or DAG). */
	double Cost = 0.0;
	/** DAG cost of the choice, whatever the mode. */
	double DagCost = 0.0;
	/** ExactDag: true when the solver proved its choice cheapest in its integer costs. The choice kept is that one, or
	 *  the greedy one when it costs less in the real costs; either way no choice is cheaper than Cost by more than
	 *  OptimalWithin. */
	bool bOptimal = false;
	/** ExactDag: how far below Cost the true optimum can lie from the integer rounding of the costs. */
	double OptimalWithin = 0.0;
	EMcpExtractMode Mode = EMcpExtractMode::Tree;
	double Seconds = 0.0;
};

ENGINEWIRE_API FMcpExtraction McpExtract(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const FMcpNodeCost& Cost,
	EMcpExtractMode Mode = EMcpExtractMode::Tree, double BudgetSeconds = 5.0);

/** The DAG cost of a set of terms: each distinct subterm paid once. */
ENGINEWIRE_API double McpDagCost(const FMcpEGraph& Graph, TConstArrayView<FMcpTerm> Terms, const FMcpNodeCost& Cost);
