// Copyright (c) 2025 EngineWire Contributors
//
// E-nodes, the default e-class analysis (constants, widths, intervals, flags) and substitutions of the e-graph core.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphDetail.h"

// ------------------------------------------------------------------------------------------------------------- e-nodes

bool FMcpENode::operator==(const FMcpENode& Other) const
{
	// The value bit for bit, as GetTypeHash(double) hashes it: 0 and -0 are two leaves.
	return Op == Other.Op && FMemory::Memcmp(&Value, &Other.Value, sizeof(double)) == 0 && Atom == Other.Atom && Children == Other.Children;
}

uint32 FMcpENode::Hash() const
{
	uint32 H = GetTypeHash(Op);
	H = HashCombine(H, GetTypeHash(Value));
	H = HashCombine(H, GetTypeHash(Atom));
	for (FMcpEClassId Child : Children)
	{
		H = HashCombine(H, GetTypeHash(Child));
	}
	return H;
}

bool FMcpENode::SameShape(const FMcpENode& Other) const
{
	return Op == Other.Op && FMemory::Memcmp(&Value, &Other.Value, sizeof(double)) == 0 && Atom == Other.Atom && Children.Num() == Other.Children.Num();
}

// ------------------------------------------------------------------------------------------------------------ analysis

void IMcpEGraphAnalysis::Make(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out) const
{
	if (Node.IsNum())
	{
		Out.bConst = true;
		Out.Const = {Node.Value};
		Out.Width = 1;
		Out.Lo = Out.Hi = Node.Value;
	}
}

bool IMcpEGraphAnalysis::Merge(FMcpEClassData& Into, const FMcpEClassData& From, bool& bOutConflict) const
{
	bool bChanged = false;
	if (From.bConst)
	{
		if (!Into.bConst)
		{
			Into.bConst = true;
			Into.Const = From.Const;
			bChanged = true;
		}
		else if (!SameConstant(Into.Const, From.Const))
		{
			bOutConflict = true;
		}
	}
	if (Into.Width == 0 && From.Width != 0)
	{
		Into.Width = From.Width;
		bChanged = true;
	}
	else if (From.Width != 0 && Into.Width != From.Width)
	{
		bOutConflict = true;
	}
	if (Into.Length < 0 && From.Length >= 0)
	{
		Into.Length = From.Length;
		bChanged = true;
	}
	bChanged |= MergeInterval(Into, From);
	const uint32 Flags = Into.Flags | From.Flags;
	if (Flags != Into.Flags)
	{
		Into.Flags = Flags;
		bChanged = true;
	}
	return bChanged;
}

bool IMcpEGraphAnalysis::MergeInterval(FMcpEClassData& Into, const FMcpEClassData& From)
{
	// A narrowing in Cousot's sense, so that propagation ends: a constant's interval is its value and nothing narrows it;
	// an infinite bound may become finite at any time; a finite bound tightens at most MaxNarrowings times; and an empty
	// meet keeps the old interval (it only grows emptier on a cycle, and under rounding it is no proof of a conflict).
	constexpr double Inf = TNumericLimits<double>::Max();
	constexpr uint8 MaxNarrowings = 8;
	Into.Narrowings = FMath::Max(Into.Narrowings, From.Narrowings);
	if (Into.bConst)
	{
		double Lo = Inf, Hi = -Inf;
		for (double Component : Into.Const)
		{
			if (FMath::IsNaN(Component))
			{
				return false;
			}
			Lo = FMath::Min(Lo, Component);
			Hi = FMath::Max(Hi, Component);
		}
		const bool bChanged = Into.Const.Num() > 0 && (Into.Lo != Lo || Into.Hi != Hi);
		if (bChanged)
		{
			Into.Lo = Lo;
			Into.Hi = Hi;
		}
		return bChanged;
	}
	const double Lo = FMath::Max(Into.Lo, From.Lo), Hi = FMath::Min(Into.Hi, From.Hi);
	if (Lo > Hi)
	{
		return false;
	}
	const bool bLoFinite = Into.Lo > -Inf, bHiFinite = Into.Hi < Inf;
	const bool bMayTighten = Into.Narrowings < MaxNarrowings;
	const bool bLo = Lo > Into.Lo && (!bLoFinite || bMayTighten);
	const bool bHi = Hi < Into.Hi && (!bHiFinite || bMayTighten);
	if ((bLo && bLoFinite) || (bHi && bHiFinite))
	{
		++Into.Narrowings;
	}
	Into.Lo = bLo ? Lo : Into.Lo;
	Into.Hi = bHi ? Hi : Into.Hi;
	return bLo || bHi;
}

bool IMcpEGraphAnalysis::SameConstant(TConstArrayView<double> A, TConstArrayView<double> B) const
{
	if (A.Num() != B.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		const bool bSame = SignedZero() ? FMemory::Memcmp(&A[Index], &B[Index], sizeof(double)) == 0
			: A[Index] == B[Index] || (FMath::IsNaN(A[Index]) && FMath::IsNaN(B[Index]));
		if (!bSame)
		{
			return false;
		}
	}
	return true;
}

FMcpTerm IMcpEGraphAnalysis::ConstantTerm(const FMcpEClassData& Data) const
{
	if (Data.Const.Num() == 1)
	{
		return FMcpTerm::Num(Data.Const[0]);
	}
	TArray<FMcpTerm> Parts;
	for (double Component : Data.Const)
	{
		Parts.Add(FMcpTerm::Num(Component));
	}
	return FMcpTerm::Make(FName(TEXT("Vec")), MoveTemp(Parts));
}

void IMcpEGraphAnalysis::Modify(FMcpEGraph& Graph, FMcpEClassId Class) const
{
	const FMcpEClassData& Data = Graph.Data(Class);
	if (!Data.bConst || Data.Const.Num() == 0)
	{
		return;
	}
	const FMcpTerm Leaf = ConstantTerm(Data);
	const FMcpEClassId Existing = Graph.LookupTerm(Leaf);
	if (Existing != INDEX_NONE && Graph.Find(Existing) == Graph.Find(Class))
	{
		return;
	}
	const FMcpEClassId Made = Graph.AddTerm(Leaf);
	static const FName Folded(TEXT("constant-fold"));
	Graph.Union(Class, Made, Folded);
}

// ------------------------------------------------------------------------------------- substitutions and shared names

FMcpEClassId FMcpSubst::Get(FName Var) const
{
	for (const TPair<FName, FMcpEClassId>& Binding : Bindings)
	{
		if (Binding.Key == Var)
		{
			return Binding.Value;
		}
	}
	return INDEX_NONE;
}

void FMcpSubst::Set(FName Var, FMcpEClassId Class)
{
	for (TPair<FName, FMcpEClassId>& Binding : Bindings)
	{
		if (Binding.Key == Var)
		{
			Binding.Value = Class;
			return;
		}
	}
	Bindings.Emplace(Var, Class);
}

namespace McpEGraphDetail
{
const IMcpEGraphAnalysis& DefaultAnalysis()
{
	static const IMcpEGraphAnalysis Analysis;
	return Analysis;
}

const FName& Given()
{
	static const FName Name(TEXT("given"));
	return Name;
}

const FName& Congruence()
{
	static const FName Name(TEXT("congruence"));
	return Name;
}
} // namespace McpEGraphDetail
