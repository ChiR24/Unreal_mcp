// Copyright (c) 2025 EngineWire Contributors
//
// Patterns (compiled e-matching) and rewrites of the e-graph (McpEGraph.h has the overview).

#pragma once

#include "CoreMinimal.h"
#include "McpEGraphTerms.h"
#include "Templates/Function.h"

/** A pattern: a term whose symbols starting with ? are variables. Compiled once, matched many times. */
class ENGINEWIRE_API FMcpPattern
{
public:
	FMcpPattern() = default;
	/** "(Add ?a (Num 0))" style text; a bare number is a Num leaf. Asserts on a malformed pattern in development. */
	explicit FMcpPattern(const FString& Text);
	static bool Parse(const FString& Text, FMcpPattern& Out, FString& OutError);
	explicit FMcpPattern(FMcpTerm InTerm);

	const FMcpTerm& Term() const { return Ast; }
	const TArray<FName>& Vars() const { return VarNames; }
	bool IsVar(const FMcpTerm& Term) const;
	/** The operator at the top, NAME_None for a bare variable. */
	FName RootOp() const;
	/** Every substitution under which the pattern matches some node of Class. MaxSteps bounds the nodes the search
	 *  visits (a large pattern over classes of many nodes backtracks through their product); past it, the matches found
	 *  so far. */
	void MatchClass(const FMcpEGraph& Graph, FMcpEClassId Class, TArray<FMcpSubst>& Out, int32 Limit = MAX_int32, int64 MaxSteps = MAX_int64) const;
	/** Adds the instance of the pattern under Subst and returns its class. */
	FMcpEClassId Instantiate(FMcpEGraph& Graph, const FMcpSubst& Subst) const;

private:
	struct FInstr
	{
		enum EKind : uint8 { Bind, Compare } Kind = Bind;
		int32 Reg = 0;      // Bind: the register whose class to scan; Compare: first register
		int32 Other = 0;    // Compare: second register
		int32 Out = 0;      // Bind: first register its children go to
		FMcpENode Shape;    // Bind: op, payload and arity to match (children unused)
	};
	void Compile();
	void Run(const FMcpEGraph& Graph, int32 Pc, TArray<FMcpEClassId>& Regs, TArray<FMcpSubst>& Out, int32 Limit, int64& Steps) const;
	FMcpEClassId InstantiateTerm(FMcpEGraph& Graph, const FMcpTerm& Term, const FMcpSubst& Subst) const;

	FMcpTerm Ast;
	TArray<FName> VarNames;
	TArray<FInstr> Program;
	TArray<int32> VarRegs; // VarNames[i] lives in register VarRegs[i]
	int32 NumRegs = 1;
};

struct FMcpMatch
{
	FMcpEClassId Class = INDEX_NONE;
	FMcpSubst Subst;
};

/** A rewrite rule. Searching only reads the graph; applying writes it (unions take effect at the next rebuild). */
class ENGINEWIRE_API FMcpRewrite
{
public:
	using FCondition = TFunction<bool(const FMcpEGraph&, FMcpEClassId, const FMcpSubst&)>;
	/** Returns the class to union with the match (INDEX_NONE: nothing to add). */
	using FDynamicApplier = TFunction<FMcpEClassId(FMcpEGraph&, FMcpEClassId, const FMcpSubst&)>;
	using FSearcher = TFunction<void(const FMcpEGraph&, TArray<FMcpMatch>&, int32 Limit)>;
	/** Applies one match; returns how many unions changed the graph. */
	using FApplier = TFunction<int32(FMcpEGraph&, const FMcpMatch&)>;

	/** Lhs => Rhs, both pattern text, when Condition holds (or always). */
	static FMcpRewrite Pattern(const FString& Name, const FString& Lhs, const FString& Rhs, FCondition Condition = nullptr);
	/** Lhs => Rhs and Rhs => Lhs. */
	static TArray<FMcpRewrite> Both(const FString& Name, const FString& Lhs, const FString& Rhs, FCondition Condition = nullptr);
	static FMcpRewrite Dynamic(const FString& Name, const FString& Lhs, FDynamicApplier Applier);
	static FMcpRewrite Custom(const FString& Name, FSearcher Searcher, FApplier Applier);

	const FString& Name() const { return RuleName; }
	void Search(const FMcpEGraph& Graph, TArray<FMcpMatch>& Out, int32 Limit) const;
	int32 Apply(FMcpEGraph& Graph, const FMcpMatch& Match) const;

private:
	FString RuleName;
	TSharedPtr<FMcpPattern> Searcher;
	TSharedPtr<FMcpPattern> Rhs;
	FCondition Condition;
	FDynamicApplier DynamicApplier;
	FSearcher CustomSearcher;
	FApplier CustomApplier;
};
