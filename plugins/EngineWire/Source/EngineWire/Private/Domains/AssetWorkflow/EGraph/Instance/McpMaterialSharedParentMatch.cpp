// Copyright (c) 2025 EngineWire Contributors
//
// Shared parents (McpMaterialSharedParent.h): lowering a material as a pattern over its constants, and e-matching it
// against a saturated e-graph.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParent.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLowerer.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphWriter.h"

namespace McpMaterialEGraph
{
bool LowerPattern(const FMcpIrDocument& Document, const FWidthOf& WidthOf, FSitePattern& Out, FString& OutError)
{
	FLowerOptions Options;
	Options.bParameterDefaultsInKey = false;
	TMap<FString, int32> SiteOfPlace;
	Options.Site = [&Out, &SiteOfPlace](FMcpEGraph& Graph, const FString& Node, const FString& Prop, const FString& Pin, int32 Component, double Value)
	{
		const FString Place = FString::Printf(TEXT("%s|%s|%s|%d"), *Node, *Prop, *Pin, Component);
		int32 Index = INDEX_NONE;
		if (const int32* Known = SiteOfPlace.Find(Place))
		{
			Index = *Known;
		}
		else
		{
			Index = Out.Sites.Add({Node, Prop, Pin, Component, Value});
			SiteOfPlace.Add(Place, Index);
		}
		const FName Atom(*FString::Printf(TEXT("site:%d"), Index));
		Out.SiteOfAtom.Add(Atom, Index);
		return Graph.AddSym(Atom);
	};
	return Lower(Document, WidthOf, Out.Graph, Out.Lowering, OutError, Options);
}

namespace
{
// E-matching a pattern e-graph (unsaturated: its classes are the material as written) against a saturated one, with
// a site binding any constant and backtracking over a class's nodes. Results are memoized per (pattern class, target
// class); a branch that fails takes back the bindings and memo entries it made.
class FSiteMatcher
{
public:
	FSiteMatcher(const FSitePattern& InPattern, const FMcpEGraph& InTarget, int64 InMaxSteps)
		: Pattern(InPattern), P(InPattern.Graph), T(InTarget), MaxSteps(InMaxSteps)
	{
	}

	bool Match(FMcpEClassId PatternClass, FMcpEClassId TargetClass)
	{
		PatternClass = P.Find(PatternClass);
		TargetClass = T.Find(TargetClass);
		const TPair<FMcpEClassId, FMcpEClassId> Key(PatternClass, TargetClass);
		if (const bool* Known = Memo.Find(Key))
		{
			return *Known;
		}
		if (Active.Contains(Key) || ++Steps > MaxSteps)
		{
			return false;
		}
		const FMcpEClassData& PatternData = P.Class(PatternClass).Data;
		const FMcpEClassData& TargetData = T.Class(TargetClass).Data;
		bool bMatched = false;
		if (PatternData.bConst)
		{
			// A value the pattern computes from no site: the target must compute the same constant.
			bMatched = TargetData.bConst && Analysis().SameConstant(PatternData.Const, TargetData.Const);
		}
		else
		{
			Active.Add(Key);
			for (const FMcpENode& Node : P.Class(PatternClass).Nodes)
			{
				if (Node.IsSym())
				{
					if (const int32* Site = Pattern.SiteOfAtom.Find(Node.Atom))
					{
						bMatched = Bind(*Site, TargetData);
					}
					else
					{
						bMatched = T.Class(TargetClass).Nodes.ContainsByPredicate([&Node](const FMcpENode& Other) { return Other.IsSym() && Other.Atom == Node.Atom; });
					}
				}
				else if (!Node.IsNum())
				{
					bMatched = MatchNode(Node, TargetClass);
				}
				if (bMatched)
				{
					break;
				}
			}
			Active.Remove(Key);
		}
		Memo.Add(Key, bMatched);
		MemoTrail.Add(Key);
		return bMatched;
	}

	TMap<int32, double> Values;
	int64 Steps = 0;

private:
	bool MatchNode(const FMcpENode& Node, FMcpEClassId TargetClass)
	{
		for (const FMcpENode& Other : T.Class(TargetClass).Nodes)
		{
			if (Other.Op != Node.Op || Other.Children.Num() != Node.Children.Num() || Other.Value != Node.Value || Other.Atom != Node.Atom)
			{
				continue;
			}
			const int32 BoundMark = BoundTrail.Num(), MemoMark = MemoTrail.Num();
			bool bAll = true;
			for (int32 Index = 0; Index < Node.Children.Num() && bAll; ++Index)
			{
				bAll = Match(Node.Children[Index], Other.Children[Index]);
			}
			if (bAll)
			{
				return true;
			}
			Undo(BoundMark, MemoMark);
		}
		return false;
	}

	// A site takes one scalar constant, the same one wherever it is read.
	bool Bind(int32 Site, const FMcpEClassData& TargetData)
	{
		if (!TargetData.bConst || TargetData.Const.Num() != 1)
		{
			return false;
		}
		if (const double* Bound = Values.Find(Site))
		{
			const double Mine[] = {*Bound};
			return Analysis().SameConstant(Mine, MakeArrayView(TargetData.Const.GetData(), 1));
		}
		Values.Add(Site, TargetData.Const[0]);
		BoundTrail.Add(Site);
		return true;
	}

	void Undo(int32 BoundMark, int32 MemoMark)
	{
		while (BoundTrail.Num() > BoundMark)
		{
			Values.Remove(BoundTrail.Pop());
		}
		while (MemoTrail.Num() > MemoMark)
		{
			Memo.Remove(MemoTrail.Pop());
		}
	}

	const FSitePattern& Pattern;
	const FMcpEGraph& P;
	const FMcpEGraph& T;
	int64 MaxSteps;
	TMap<TPair<FMcpEClassId, FMcpEClassId>, bool> Memo;
	TArray<TPair<FMcpEClassId, FMcpEClassId>> MemoTrail;
	TArray<int32> BoundTrail;
	TSet<TPair<FMcpEClassId, FMcpEClassId>> Active;
};

TMap<FString, FMcpEClassId> MaterialOutputs(const McpIrEGraph::FLowering& Lowering)
{
	TMap<FString, FMcpEClassId> Out;
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		if (Consumer.Node == TEXT("Material"))
		{
			Out.Add(Consumer.Pin, Consumer.Class);
		}
	}
	return Out;
}
} // namespace

FSiteMatch MatchPattern(const FSitePattern& Pattern, const FMcpEGraph& Graph, const McpIrEGraph::FLowering& Target, int64 MaxSteps)
{
	FSiteMatch Out;
	const TMap<FString, FMcpEClassId> From = MaterialOutputs(Pattern.Lowering);
	const TMap<FString, FMcpEClassId> To = MaterialOutputs(Target);
	if (From.Num() == 0)
	{
		Out.Why = TEXT("no output is wired");
		return Out;
	}
	TArray<FString> Pins;
	From.GetKeys(Pins);
	TArray<FString> TargetPins;
	To.GetKeys(TargetPins);
	Pins.Sort();
	TargetPins.Sort();
	if (Pins != TargetPins)
	{
		Out.Why = FString::Printf(TEXT("wires other outputs (%s against %s)"), *FString::Join(TargetPins, TEXT(",")), *FString::Join(Pins, TEXT(",")));
		return Out;
	}
	FSiteMatcher Matcher(Pattern, Graph, MaxSteps);
	for (const FString& Pin : Pins)
	{
		if (!Matcher.Match(From[Pin], To[Pin]))
		{
			Out.Steps = Matcher.Steps;
			Out.Why = Matcher.Steps > MaxSteps ? FString::Printf(TEXT("matching %s ran past %lld steps"), *Pin, MaxSteps)
											   : FString::Printf(TEXT("%s computes something else"), *Pin);
			return Out;
		}
	}
	Out.bMatched = true;
	Out.Values = MoveTemp(Matcher.Values);
	Out.Steps = Matcher.Steps;
	return Out;
}
} // namespace McpMaterialEGraph
