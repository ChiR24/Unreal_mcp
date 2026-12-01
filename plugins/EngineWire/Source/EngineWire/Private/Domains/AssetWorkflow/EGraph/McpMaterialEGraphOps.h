// Copyright (c) 2025 EngineWire Contributors
//
// What the material e-graph's source files share (McpMaterialEGraph.h is the interface): the operator alphabet,
// float32 folding, expression-class tests, constant and interval helpers of the analysis, and mask letters.

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

namespace McpMaterialEGraph
{
// Operator names. Short, as they are the e-graph's alphabet; the expression classes they come from are in Lower.
#define MCP_MAT_OP(Name) inline const FName Name(TEXT(#Name))
MCP_MAT_OP(Add);
MCP_MAT_OP(Sub);
MCP_MAT_OP(Mul);
MCP_MAT_OP(Div);
MCP_MAT_OP(Min);
MCP_MAT_OP(Max);
MCP_MAT_OP(Lerp);
MCP_MAT_OP(Clamp);
MCP_MAT_OP(Sat);
MCP_MAT_OP(Abs);
MCP_MAT_OP(OneMinus);
MCP_MAT_OP(PPow);
MCP_MAT_OP(Sqrt);
MCP_MAT_OP(Floor);
MCP_MAT_OP(Ceil);
MCP_MAT_OP(Frac);
MCP_MAT_OP(Sin);
MCP_MAT_OP(Cos);
MCP_MAT_OP(Dot);
MCP_MAT_OP(Append);
MCP_MAT_OP(Mask);
MCP_MAT_OP(V2);
MCP_MAT_OP(V3);
MCP_MAT_OP(V4);
MCP_MAT_OP(SSwitch);
MCP_MAT_OP(Norm);
MCP_MAT_OP(None);
#undef MCP_MAT_OP

constexpr double Big = TNumericLimits<double>::Max();
const TCHAR* const OpaquePrefix = TEXT("X:");

inline double F32(double Value)
{
	return static_cast<double>(static_cast<float>(Value));
}

// Expression classes whose value is a parameter or constant (the preshader computes math over them).
inline bool IsUniformClass(const FString& Class)
{
	static const TSet<FString> Classes = {TEXT("MaterialExpressionScalarParameter"), TEXT("MaterialExpressionVectorParameter"),
		TEXT("MaterialExpressionCurveAtlasRowParameter"), TEXT("MaterialExpressionChannelMaskParameter")};
	return Classes.Contains(Class);
}

// Expression classes whose value is a large-world (double) position or a transform of one.
inline bool IsLwcClass(const FString& Class)
{
	static const TSet<FString> Classes = {TEXT("MaterialExpressionWorldPosition"), TEXT("MaterialExpressionCameraPositionWS"),
		TEXT("MaterialExpressionObjectPositionWS"), TEXT("MaterialExpressionActorPositionWS"), TEXT("MaterialExpressionTransformPosition"),
		TEXT("MaterialExpressionDoubleVectorParameter"), TEXT("MaterialExpressionParticlePositionWS"), TEXT("MaterialExpressionPreSkinnedPosition"),
		TEXT("MaterialExpressionInstanceLocalPosition")};
	return Classes.Contains(Class);
}

inline bool IsParameterClass(const FString& Class)
{
	return Class.EndsWith(TEXT("Parameter")) || Class.Contains(TEXT("ParameterBase"));
}

inline FString ClassOf(const FString& Kind)
{
	FString Class, Detail;
	return Kind.Split(TEXT(":"), &Class, &Detail) ? Class : Kind;
}

// Componentwise f over two constants, a scalar broadcasting; false when the widths do not combine.
template <typename F>
bool Combine(const FMcpEClassData& A, const FMcpEClassData& B, F&& Fn, FMcpEClassData& Out)
{
	const int32 Na = A.Const.Num(), Nb = B.Const.Num();
	if (!A.bConst || !B.bConst || (Na != Nb && Na != 1 && Nb != 1))
	{
		return false;
	}
	const int32 N = FMath::Max(Na, Nb);
	Out.Const.SetNum(N);
	for (int32 Index = 0; Index < N; ++Index)
	{
		Out.Const[Index] = F32(Fn(A.Const[Na == 1 ? 0 : Index], B.Const[Nb == 1 ? 0 : Index]));
	}
	Out.bConst = true;
	return true;
}

template <typename F>
bool Map(const FMcpEClassData& A, F&& Fn, FMcpEClassData& Out)
{
	if (!A.bConst)
	{
		return false;
	}
	Out.Const.SetNum(A.Const.Num());
	for (int32 Index = 0; Index < A.Const.Num(); ++Index)
	{
		Out.Const[Index] = F32(Fn(A.Const[Index]));
	}
	Out.bConst = true;
	return true;
}

inline int32 BroadcastWidth(int32 A, int32 B)
{
	if (A == B)
	{
		return A;
	}
	if (A == 1)
	{
		return B;
	}
	if (B == 1)
	{
		return A;
	}
	return 0;
}

// Interval arithmetic helpers on (Lo, Hi).
inline void Hull(FMcpEClassData& Out, std::initializer_list<double> Values)
{
	Out.Lo = Big;
	Out.Hi = -Big;
	for (double V : Values)
	{
		Out.Lo = FMath::Min(Out.Lo, V);
		Out.Hi = FMath::Max(Out.Hi, V);
	}
}

inline bool Bounded(const FMcpEClassData& D)
{
	return D.Lo > -Big && D.Hi < Big;
}

inline void Unknown(FMcpEClassData& Out)
{
	Out.Lo = -Big;
	Out.Hi = Big;
}

inline FString Letters(const FMcpEGraph& Graph, FMcpEClassId Sym)
{
	for (const FMcpENode& Node : Graph.Class(Sym).Nodes)
	{
		if (Node.IsSym())
		{
			return Node.Atom.ToString();
		}
	}
	return FString();
}

inline int32 Component(TCHAR Letter)
{
	switch (FChar::ToUpper(Letter))
	{
	case TEXT('R'): return 0;
	case TEXT('G'): return 1;
	case TEXT('B'): return 2;
	case TEXT('A'): return 3;
	default: return INDEX_NONE;
	}
}

// The analysis of FAnalysis::Make by operator family; each is true when it handled Node's operator.
bool MakeArithmetic(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out);
bool MakeUnary(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out);
bool MakeVector(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out);
} // namespace McpMaterialEGraph
