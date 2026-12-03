// Copyright (c) 2025 EngineWire Contributors
//
// Terms, e-nodes, e-class data and analyses, and substitutions of the e-graph (McpEGraph.h has the overview).

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

using FMcpEClassId = int32;

/** A term: an operator applied to child terms, a number (Op Num, Value) or a symbol (Op Sym, Atom). */
struct ENGINEWIRE_API FMcpTerm
{
	FName Op;
	double Value = 0.0;
	FName Atom;
	TArray<FMcpTerm> Children;

	static FName NumOp();
	static FName SymOp();
	static FMcpTerm Num(double InValue);
	static FMcpTerm Sym(FName InAtom);
	static FMcpTerm Make(FName InOp, TArray<FMcpTerm> InChildren = {});

	bool IsNum() const { return Op == NumOp(); }
	bool IsSym() const { return Op == SymOp(); }
	/** Nodes in the tree. */
	int32 Size() const;
	/** S-expression: (Translate (Vec 1 2 3) (Mesh SM_Rock)); a number as the shortest text that reads back exactly (inf,
	 *  -inf, nan, -nan for those with no digits), a symbol quoted when it holds spaces or parentheses or reads as a number. */
	FString ToString() const;
	/** Reads ToString's form. Bare tokens that parse as numbers are Num, a lone token is Sym, "quoted" is Sym. */
	static bool Parse(const FString& Text, FMcpTerm& Out, FString& OutError);
	bool operator==(const FMcpTerm& Other) const;
};

/** One e-node: operator, leaf payload, children as e-class ids (canonical after a rebuild). */
struct ENGINEWIRE_API FMcpENode
{
	FName Op;
	double Value = 0.0;
	FName Atom;
	TArray<FMcpEClassId, TInlineAllocator<4>> Children;

	bool IsNum() const { return Op == FMcpTerm::NumOp(); }
	bool IsSym() const { return Op == FMcpTerm::SymOp(); }
	bool operator==(const FMcpENode& Other) const;
	friend uint32 GetTypeHash(const FMcpENode& Node)
	{
		return Node.Hash();
	}
	uint32 Hash() const;
	/** Same operator and leaf payload and arity (children not compared). */
	bool SameShape(const FMcpENode& Other) const;
};

/** What an analysis knows of a class: a constant (one value per component), a width, a length, a flag word. */
struct ENGINEWIRE_API FMcpEClassData
{
	bool bConst = false;
	TArray<double, TInlineAllocator<4>> Const;
	/** Components of the value (1 to 4 for a shader vector), 0 when unknown. */
	int32 Width = 0;
	/** Elements of a list value, -1 when it is not a list or unknown. */
	int32 Length = -1;
	/** Bounds every component of the value lies in (interval analysis); infinite when unknown. Equal terms satisfy
	 *  both sides' bounds, so a merge intersects them. */
	double Lo = -TNumericLimits<double>::Max();
	double Hi = TNumericLimits<double>::Max();
	/** Times a finite bound has tightened. Intervals have infinite descending chains (a class holding (Sub 0.5 x)
	 *  narrows x by rounding without end), so the merge is a narrowing: finite bounds tighten a bounded number of times. */
	uint8 Narrowings = 0;
	/** The analysis' own bits (a language marks pure, uniform, and so on). A merge ors them: set a bit only for a
	 *  property every term of the class shares, as a merge says the terms are equal. */
	uint32 Flags = 0;
};

class FMcpEGraph;

/** The semilattice every class carries. The default knows numbers only: a Num leaf is its own constant. */
class ENGINEWIRE_API IMcpEGraphAnalysis
{
public:
	virtual ~IMcpEGraphAnalysis() = default;
	/** The data of a new node from its children's data (Graph.Data(child)). */
	virtual void Make(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out) const;
	/** Joins From into Into; true when Into changed. Two constants that differ mean two unequal terms were unioned: a
	 *  wrong rewrite. The default keeps Into and counts the conflict (FMcpEGraph::Conflicts). */
	virtual bool Merge(FMcpEClassData& Into, const FMcpEClassData& From, bool& bOutConflict) const;
	/** Whether 0 and -0 are two values of the language. When they are (the default), leaves and folded constants are
	 *  compared bit for bit; when not, a -0 leaf is the 0 leaf and two constants that compare equal are one. */
	virtual bool SignedZero() const { return true; }
	/** Two folded constants are one value: bit for bit, or with one zero when SignedZero is false (NaN equals NaN). */
	bool SameConstant(TConstArrayView<double> A, TConstArrayView<double> B) const;
	/** Meets the intervals of Into and From as a narrowing (see Narrowings); true when Into's interval changed. */
	static bool MergeInterval(FMcpEClassData& Into, const FMcpEClassData& From);
	/** After a class changes: may add nodes to it (a constant's leaf) or prune. Default: a constant gets its leaf. */
	virtual void Modify(FMcpEGraph& Graph, FMcpEClassId Class) const;
	/** The leaf term of a constant (Num for one component); the default makes (Vec a b ...) for more. */
	virtual FMcpTerm ConstantTerm(const FMcpEClassData& Data) const;
};

struct FMcpEClass
{
	FMcpEClassId Id = INDEX_NONE;
	TArray<FMcpENode> Nodes;
	/** Every node that has this class as a child, with the class it lives in (it may be stale until a rebuild). */
	TArray<TPair<FMcpENode, FMcpEClassId>> Parents;
	FMcpEClassData Data;
};

/** Variable bindings of one match: variable name -> class. */
struct ENGINEWIRE_API FMcpSubst
{
	TArray<TPair<FName, FMcpEClassId>, TInlineAllocator<6>> Bindings;
	FMcpEClassId Get(FName Var) const;
	FMcpEClassId operator[](const TCHAR* Var) const { return Get(FName(Var)); }
	void Set(FName Var, FMcpEClassId Class);
};
