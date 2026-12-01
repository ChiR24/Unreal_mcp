// Copyright (c) 2025 EngineWire Contributors
//
// The analysis of the material e-graph: constants folded as float32 like the translator's, vector width, value
// interval, and the uniform (preshader) and large-world flags. Arithmetic and unary math are in McpMaterialEGraphArithmetic.cpp.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "McpEGraphBabble.h"

namespace McpMaterialEGraph
{
FName OpaqueOp(const FString& ClassName)
{
	return FName(*(FString(OpaquePrefix) + ClassName));
}

bool IsOpaqueOp(FName Op)
{
	return Op.ToString().StartsWith(OpaquePrefix);
}

// ---------------------------------------------------------------------------------------------------------- analysis

const FAnalysis& Analysis()
{
	static const FAnalysis Instance;
	return Instance;
}

FMcpTerm FAnalysis::ConstantTerm(const FMcpEClassData& Data) const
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
	const FName Op = Data.Const.Num() == 2 ? V2 : Data.Const.Num() == 3 ? V3 : V4;
	return FMcpTerm::Make(Op, MoveTemp(Parts));
}

void FAnalysis::Make(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out) const
{
	auto D = [&Graph, &Node](int32 Index) -> const FMcpEClassData& { return Graph.Data(Node.Children[Index]); };
	const FName Op = Node.Op;
	Unknown(Out);
	if (McpIsLibraryOp(Op))
	{
		return; // a library application: its class holds the body, which carries the facts
	}
	if (Node.IsNum())
	{
		Out.bConst = true;
		Out.Const = {Node.Value};
		Out.Width = 1;
		Out.Lo = Out.Hi = Node.Value;
		Out.Flags = Uniform;
		return;
	}
	if (Node.IsSym() || Op == None)
	{
		Out.Flags = Uniform;
		return;
	}
	if (IsOpaqueOp(Op))
	{
		// Value carries the output's width; the key symbol is child 0 and the inputs follow.
		const FString Class = Op.ToString().Mid(2);
		Out.Width = FMath::RoundToInt(Node.Value);
		Out.Flags = (IsUniformClass(Class) ? Uniform : 0) | (IsLwcClass(Class) ? Lwc : 0);
		return;
	}
	// Flags: uniform when every input is, large-world when any input is.
	bool bAllUniform = true;
	bool bAnyLwc = false;
	for (int32 Index = 0; Index < Node.Children.Num(); ++Index)
	{
		bAllUniform &= (D(Index).Flags & Uniform) != 0;
		bAnyLwc |= (D(Index).Flags & Lwc) != 0;
	}
	Out.Flags = (bAllUniform ? Uniform : 0) | (bAnyLwc ? Lwc : 0);

	if (MakeVector(Graph, Node, Out) || MakeArithmetic(Graph, Node, Out))
	{
		return;
	}
	MakeUnary(Graph, Node, Out);
}

bool MakeVector(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out)
{
	auto D = [&Graph, &Node](int32 Index) -> const FMcpEClassData& { return Graph.Data(Node.Children[Index]); };
	const FName Op = Node.Op;
	if (Op == V2 || Op == V3 || Op == V4)
	{
		Out.Width = Node.Children.Num();
		bool bAll = true;
		TArray<double, TInlineAllocator<4>> Values;
		for (int32 Index = 0; Index < Node.Children.Num(); ++Index)
		{
			bAll &= D(Index).bConst && D(Index).Const.Num() == 1;
			Values.Add(bAll ? D(Index).Const[0] : 0.0);
		}
		if (bAll)
		{
			Out.bConst = true;
			Out.Const = Values;
			Out.Lo = Big;
			Out.Hi = -Big;
			for (double V : Values)
			{
				Out.Lo = FMath::Min(Out.Lo, V);
				Out.Hi = FMath::Max(Out.Hi, V);
			}
		}
		return true;
	}
	if (Op == PPow)
	{
		const FMcpEClassData& Base = D(0);
		const FMcpEClassData& Exponent = D(1);
		Out.Width = Base.Width;
		if (Base.bConst && Exponent.bConst && Exponent.Const.Num() == 1)
		{
			const double E = Exponent.Const[0];
			Map(Base, [E](double V) { return V <= 2.980233e-8 ? 0.0 : FMath::Pow(V, E); }, Out);
		}
		Out.Lo = 0.0;
		if (Base.Hi <= 1.0 && Exponent.Lo >= 0.0)
		{
			Out.Hi = 1.0;
		}
		return true;
	}
	if (Op == Dot)
	{
		Out.Width = 1;
		const FMcpEClassData& A = D(0);
		const FMcpEClassData& B = D(1);
		if (A.bConst && B.bConst && A.Const.Num() == B.Const.Num())
		{
			double Sum = 0.0;
			for (int32 Index = 0; Index < A.Const.Num(); ++Index)
			{
				Sum += A.Const[Index] * B.Const[Index];
			}
			Out.bConst = true;
			Out.Const = {F32(Sum)};
		}
		return true;
	}
	if (Op == Append)
	{
		const FMcpEClassData& A = D(0);
		const FMcpEClassData& B = D(1);
		Out.Width = A.Width > 0 && B.Width > 0 && A.Width + B.Width <= 4 ? A.Width + B.Width : 0;
		if (A.bConst && B.bConst && A.Const.Num() + B.Const.Num() <= 4)
		{
			Out.bConst = true;
			Out.Const = A.Const;
			Out.Const.Append(B.Const);
		}
		if (Bounded(A) && Bounded(B))
		{
			Out.Lo = FMath::Min(A.Lo, B.Lo);
			Out.Hi = FMath::Max(A.Hi, B.Hi);
		}
		return true;
	}
	if (Op == Mask)
	{
		const FString Picked = Letters(Graph, Node.Children[0]);
		const FMcpEClassData& X = D(1);
		Out.Width = Picked.Len();
		Out.Lo = X.Lo;
		Out.Hi = X.Hi;
		if (X.bConst)
		{
			bool bOk = true;
			TArray<double, TInlineAllocator<4>> Values;
			for (TCHAR Letter : Picked)
			{
				const int32 Index = Component(Letter);
				bOk &= Index != INDEX_NONE && (X.Const.Num() == 1 || X.Const.IsValidIndex(Index));
				if (bOk)
				{
					Values.Add(X.Const.Num() == 1 ? X.Const[0] : X.Const[Index]);
				}
			}
			if (bOk)
			{
				Out.bConst = true;
				Out.Const = Values;
			}
		}
		return true;
	}
	if (Op == SSwitch)
	{
		// (SSwitch name whenTrue whenFalse): a static choice; its value is one of the two.
		const FMcpEClassData& A = D(1);
		const FMcpEClassData& B = D(2);
		Out.Width = A.Width == B.Width ? A.Width : 0;
		Out.Lo = FMath::Min(A.Lo, B.Lo);
		Out.Hi = FMath::Max(A.Hi, B.Hi);
		Out.Flags = (A.Flags & B.Flags & Uniform) | ((A.Flags | B.Flags) & Lwc);
	}
	return false;
}
} // namespace McpMaterialEGraph
