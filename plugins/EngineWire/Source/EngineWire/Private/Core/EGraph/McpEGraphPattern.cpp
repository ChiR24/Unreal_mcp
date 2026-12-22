// Copyright (c) 2025 EngineWire Contributors
//
// Patterns and rewrites of the e-graph core: compiled e-matching (a Bind/Compare instruction machine run per class),
// instantiation, and pattern, dynamic and custom rewrites.

#include "McpEGraph.h"

// ------------------------------------------------------------------------------------------------------------ patterns

FMcpPattern::FMcpPattern(const FString& Text)
{
	FString Error;
	const bool bParsed = Parse(Text, *this, Error);
	ensureMsgf(bParsed, TEXT("bad e-graph pattern %s: %s"), *Text, *Error);
}

FMcpPattern::FMcpPattern(FMcpTerm InTerm)
	: Ast(MoveTemp(InTerm))
{
	Compile();
}

bool FMcpPattern::Parse(const FString& Text, FMcpPattern& Out, FString& OutError)
{
	FMcpTerm Term;
	if (!FMcpTerm::Parse(Text, Term, OutError))
	{
		return false;
	}
	Out = FMcpPattern(MoveTemp(Term));
	return true;
}

bool FMcpPattern::IsVar(const FMcpTerm& Term) const
{
	if (!Term.IsSym())
	{
		return false;
	}
	const FString Name = Term.Atom.ToString();
	return Name.Len() > 1 && Name[0] == TEXT('?');
}

FName FMcpPattern::RootOp() const
{
	return IsVar(Ast) ? NAME_None : Ast.Op;
}

void FMcpPattern::Compile()
{
	// Registers hold classes. Register 0 is the class being matched. A Bind scans the nodes of its register's class
	// for the node's shape and puts the children into fresh registers; a variable's first sight names its register,
	// a later sight compares. Children are compiled breadth-first, like egg's compiler, so the cheap checks come early.
	Program.Reset();
	VarNames.Reset();
	VarRegs.Reset();
	NumRegs = 1;
	TArray<TPair<const FMcpTerm*, int32>> Todo = {{&Ast, 0}};
	for (int32 Head = 0; Head < Todo.Num(); ++Head)
	{
		const FMcpTerm& Term = *Todo[Head].Key;
		const int32 Reg = Todo[Head].Value;
		if (IsVar(Term))
		{
			const int32 Seen = VarNames.IndexOfByKey(Term.Atom);
			if (Seen == INDEX_NONE)
			{
				VarNames.Add(Term.Atom);
				VarRegs.Add(Reg);
			}
			else
			{
				FInstr Compare;
				Compare.Kind = FInstr::Compare;
				Compare.Reg = VarRegs[Seen];
				Compare.Other = Reg;
				Program.Add(MoveTemp(Compare));
			}
			continue;
		}
		FInstr Bind;
		Bind.Kind = FInstr::Bind;
		Bind.Reg = Reg;
		Bind.Out = NumRegs;
		Bind.Shape.Op = Term.Op;
		Bind.Shape.Value = Term.Value;
		Bind.Shape.Atom = Term.Atom;
		Bind.Shape.Children.SetNumZeroed(Term.Children.Num());
		NumRegs += Term.Children.Num();
		for (int32 Index = 0; Index < Term.Children.Num(); ++Index)
		{
			Todo.Emplace(&Term.Children[Index], Bind.Out + Index);
		}
		Program.Add(MoveTemp(Bind));
	}
}

void FMcpPattern::Run(const FMcpEGraph& Graph, int32 Pc, TArray<FMcpEClassId>& Regs, TArray<FMcpSubst>& Out, int32 Limit, int64& Steps) const
{
	// mcp-cap: bound (the runner's match limit and step budget: a banned rule is tried again later, and the report says why the run stopped)
	if (Out.Num() >= Limit || Steps < 0)
	{
		return;
	}
	if (Pc == Program.Num())
	{
		FMcpSubst& Subst = Out.AddDefaulted_GetRef();
		for (int32 Index = 0; Index < VarNames.Num(); ++Index)
		{
			Subst.Bindings.Emplace(VarNames[Index], Graph.Find(Regs[VarRegs[Index]]));
		}
		return;
	}
	const FInstr& Instr = Program[Pc];
	if (Instr.Kind == FInstr::Compare)
	{
		if (Graph.Find(Regs[Instr.Reg]) == Graph.Find(Regs[Instr.Other]))
		{
			Run(Graph, Pc + 1, Regs, Out, Limit, Steps);
		}
		return;
	}
	const FMcpEClass& EClass = Graph.Class(Regs[Instr.Reg]);
	for (const FMcpENode& Node : EClass.Nodes)
	{
		if (--Steps < 0)
		{
			return;
		}
		if (!Node.SameShape(Instr.Shape))
		{
			continue;
		}
		for (int32 Index = 0; Index < Node.Children.Num(); ++Index)
		{
			Regs[Instr.Out + Index] = Node.Children[Index];
		}
		Run(Graph, Pc + 1, Regs, Out, Limit, Steps);
		// mcp-cap: bound (the runner's match limit, as above)
		if (Out.Num() >= Limit)
		{
			return;
		}
	}
}

void FMcpPattern::MatchClass(const FMcpEGraph& Graph, FMcpEClassId Class, TArray<FMcpSubst>& Out, int32 Limit, int64 MaxSteps) const
{
	TArray<FMcpEClassId> Regs;
	Regs.SetNumZeroed(NumRegs);
	Regs[0] = Graph.Find(Class);
	TArray<FMcpSubst> Found;
	int64 Steps = MaxSteps;
	Run(Graph, 0, Regs, Found, Limit, Steps);
	// A class can hold two nodes that give the same bindings (after a union); keep each substitution once. Bindings come
	// in VarNames order, so equal substitutions have equal id lists: bucket them by a hash of the ids (linear, where a
	// pairwise check was quadratic in the matches of a class with many nodes).
	TMultiMap<uint32, int32> Seen;
	for (FMcpSubst& Subst : Found)
	{
		uint32 Hash = 0;
		for (const TPair<FName, FMcpEClassId>& Binding : Subst.Bindings)
		{
			Hash = HashCombineFast(Hash, GetTypeHash(Binding.Value));
		}
		TArray<int32, TInlineAllocator<4>> Same;
		Seen.MultiFind(Hash, Same);
		if (!Same.ContainsByPredicate([&Out, &Subst](int32 Index) { return Out[Index].Bindings == Subst.Bindings; }))
		{
			Seen.Add(Hash, Out.Num());
			Out.Add(MoveTemp(Subst));
		}
	}
}

FMcpEClassId FMcpPattern::InstantiateTerm(FMcpEGraph& Graph, const FMcpTerm& Term, const FMcpSubst& Subst) const
{
	if (IsVar(Term))
	{
		const FMcpEClassId Bound = Subst.Get(Term.Atom);
		check(Bound != INDEX_NONE);
		return Bound;
	}
	FMcpENode Node;
	Node.Op = Term.Op;
	Node.Value = Term.Value;
	Node.Atom = Term.Atom;
	for (const FMcpTerm& Child : Term.Children)
	{
		Node.Children.Add(InstantiateTerm(Graph, Child, Subst));
	}
	return Graph.AddInstantiation(MoveTemp(Node));
}

FMcpEClassId FMcpPattern::Instantiate(FMcpEGraph& Graph, const FMcpSubst& Subst) const
{
	return InstantiateTerm(Graph, Ast, Subst);
}

// ------------------------------------------------------------------------------------------------------------ rewrites

FMcpRewrite FMcpRewrite::Pattern(const FString& Name, const FString& Lhs, const FString& RhsText, FCondition Condition)
{
	FMcpRewrite Rule;
	Rule.RuleName = Name;
	Rule.Searcher = MakeShared<FMcpPattern>(Lhs);
	Rule.Rhs = MakeShared<FMcpPattern>(RhsText);
	for (const FName& Var : Rule.Rhs->Vars())
	{
		ensureMsgf(Rule.Searcher->Vars().Contains(Var), TEXT("rule %s: %s is on the right only"), *Name, *Var.ToString());
	}
	Rule.Condition = MoveTemp(Condition);
	return Rule;
}

TArray<FMcpRewrite> FMcpRewrite::Both(const FString& Name, const FString& Lhs, const FString& RhsText, FCondition Condition)
{
	return {Pattern(Name, Lhs, RhsText, Condition), Pattern(Name + TEXT("-rev"), RhsText, Lhs, Condition)};
}

FMcpRewrite FMcpRewrite::Dynamic(const FString& Name, const FString& Lhs, FDynamicApplier Applier)
{
	FMcpRewrite Rule;
	Rule.RuleName = Name;
	Rule.Searcher = MakeShared<FMcpPattern>(Lhs);
	Rule.DynamicApplier = MoveTemp(Applier);
	return Rule;
}

FMcpRewrite FMcpRewrite::Custom(const FString& Name, FSearcher InSearcher, FApplier Applier)
{
	FMcpRewrite Rule;
	Rule.RuleName = Name;
	Rule.CustomSearcher = MoveTemp(InSearcher);
	Rule.CustomApplier = MoveTemp(Applier);
	return Rule;
}

void FMcpRewrite::Search(const FMcpEGraph& Graph, TArray<FMcpMatch>& Out, int32 Limit) const
{
	if (CustomSearcher)
	{
		CustomSearcher(Graph, Out, Limit);
		return;
	}
	const FName Root = Searcher->RootOp();
	const TArray<FMcpEClassId> All = Root.IsNone() ? Graph.Classes() : TArray<FMcpEClassId>();
	const TArray<FMcpEClassId>& Candidates = Root.IsNone() ? All : Graph.ClassesWithOp(Root);
	TArray<FMcpSubst> Substs;
	for (const FMcpEClassId Candidate : Candidates)
	{
		Substs.Reset();
		Searcher->MatchClass(Graph, Candidate, Substs, Limit - Out.Num());
		for (FMcpSubst& Subst : Substs)
		{
			Out.Add({Graph.Find(Candidate), MoveTemp(Subst)});
		}
		// mcp-cap: bound (the runner's match limit: past it the rule is banned for a while, as egg's BackoffScheduler, and its report says why it stopped)
		if (Out.Num() >= Limit)
		{
			return;
		}
	}
}

int32 FMcpRewrite::Apply(FMcpEGraph& Graph, const FMcpMatch& Match) const
{
	if (CustomApplier)
	{
		return CustomApplier(Graph, Match);
	}
	if (Condition && !Condition(Graph, Match.Class, Match.Subst))
	{
		return 0;
	}
	const FMcpEClassId Made = DynamicApplier ? DynamicApplier(Graph, Match.Class, Match.Subst) : Rhs->Instantiate(Graph, Match.Subst);
	if (Made == INDEX_NONE || Graph.Equivalent(Match.Class, Made))
	{
		return 0;
	}
	// With explanations on, the union joins the matched e-nodes themselves (egg's union_instantiations), so the proof
	// shows what the match relied on; otherwise the matched class.
	const FMcpEClassId From = Graph.Explaining() && Searcher.IsValid() && !DynamicApplier ? Searcher->Instantiate(Graph, Match.Subst) : Match.Class;
	return Graph.Union(From, Made, FName(*RuleName)) ? 1 : 0;
}
