// Copyright (c) 2025 EngineWire Contributors
//
// The analysis of the material e-graph's arithmetic (Add, Sub, Mul, Div, Min, Max, Lerp, Clamp) and unary math, as
// Unreal's HLSL translator computes it: float32 constants, broadcasting scalars, intervals.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"

namespace McpMaterialEGraph
{
bool MakeArithmetic(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out)
{
	auto D = [&Graph, &Node](int32 Index) -> const FMcpEClassData& { return Graph.Data(Node.Children[Index]); };
	const FName Op = Node.Op;
	if (Op == Add || Op == Sub || Op == Mul || Op == Div || Op == Min || Op == Max)
	{
		const FMcpEClassData& A = D(0);
		const FMcpEClassData& B = D(1);
		Out.Width = BroadcastWidth(A.Width, B.Width);
		if (Op == Add)
		{
			Combine(A, B, [](double X, double Y) { return X + Y; }, Out);
			if (Bounded(A) && Bounded(B)) { Out.Lo = A.Lo + B.Lo; Out.Hi = A.Hi + B.Hi; }
		}
		else if (Op == Sub)
		{
			Combine(A, B, [](double X, double Y) { return X - Y; }, Out);
			if (Bounded(A) && Bounded(B)) { Out.Lo = A.Lo - B.Hi; Out.Hi = A.Hi - B.Lo; }
		}
		else if (Op == Mul)
		{
			Combine(A, B, [](double X, double Y) { return X * Y; }, Out);
			if (Node.Children[0] == Node.Children[1])
			{
				// A square is never negative, whatever its input.
				Out.Lo = 0.0;
				Out.Hi = Bounded(A) ? FMath::Max(A.Lo * A.Lo, A.Hi * A.Hi) : Big;
			}
			else if (Bounded(A) && Bounded(B))
			{
				Hull(Out, {A.Lo * B.Lo, A.Lo * B.Hi, A.Hi * B.Lo, A.Hi * B.Hi});
			}
			else if (A.Lo >= 0.0 && B.Lo >= 0.0)
			{
				Out.Lo = 0.0;
			}
		}
		else if (Op == Div)
		{
			if (B.bConst && !B.Const.Contains(0.0))
			{
				Combine(A, B, [](double X, double Y) { return X / Y; }, Out);
			}
			if (Bounded(A) && B.Lo > 0.0 && B.Hi < Big)
			{
				Hull(Out, {A.Lo / B.Lo, A.Lo / B.Hi, A.Hi / B.Lo, A.Hi / B.Hi});
			}
		}
		else if (Op == Min)
		{
			Combine(A, B, [](double X, double Y) { return FMath::Min(X, Y); }, Out);
			Out.Lo = FMath::Min(A.Lo, B.Lo);
			Out.Hi = FMath::Min(A.Hi, B.Hi);
		}
		else
		{
			Combine(A, B, [](double X, double Y) { return FMath::Max(X, Y); }, Out);
			Out.Lo = FMath::Max(A.Lo, B.Lo);
			Out.Hi = FMath::Max(A.Hi, B.Hi);
		}
		return true;
	}
	if (Op == Lerp)
	{
		const FMcpEClassData& A = D(0);
		const FMcpEClassData& B = D(1);
		const FMcpEClassData& T = D(2);
		Out.Width = BroadcastWidth(BroadcastWidth(A.Width, B.Width), T.Width);
		if (A.bConst && B.bConst && T.bConst)
		{
			FMcpEClassData Diff;
			if (Combine(B, A, [](double X, double Y) { return X - Y; }, Diff))
			{
				FMcpEClassData Scaled;
				if (Combine(Diff, T, [](double X, double Y) { return X * Y; }, Scaled))
				{
					Combine(A, Scaled, [](double X, double Y) { return X + Y; }, Out);
				}
			}
		}
		if (T.Lo >= 0.0 && T.Hi <= 1.0 && Bounded(A) && Bounded(B))
		{
			Out.Lo = FMath::Min(A.Lo, B.Lo);
			Out.Hi = FMath::Max(A.Hi, B.Hi);
		}
		return true;
	}
	if (Op == Clamp)
	{
		const FMcpEClassData& X = D(0);
		const FMcpEClassData& Lo = D(1);
		const FMcpEClassData& Hi = D(2);
		Out.Width = X.Width;
		FMcpEClassData Low;
		if (Combine(X, Lo, [](double V, double L) { return FMath::Max(V, L); }, Low))
		{
			Combine(Low, Hi, [](double V, double H) { return FMath::Min(V, H); }, Out);
		}
		// clamp(x, lo, hi) is min(max(x, lo), hi), rising in each argument, so each bound is that formula over the
		// matching bounds: a larger lo can lift the result above x's bound, and a hi below lo can sink it under lo's.
		Out.Lo = FMath::Min(FMath::Max(X.Lo, Lo.Lo), Hi.Lo);
		Out.Hi = FMath::Min(FMath::Max(X.Hi, Lo.Hi), Hi.Hi);
		return true;
	}
	return false;
}

bool MakeUnary(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out)
{
	auto D = [&Graph, &Node](int32 Index) -> const FMcpEClassData& { return Graph.Data(Node.Children[Index]); };
	const FName Op = Node.Op;
	if (Node.Children.Num() == 1)
	{
		const FMcpEClassData& X = D(0);
		Out.Width = X.Width;
		if (Op == Sat)
		{
			Map(X, [](double V) { return FMath::Clamp(V, 0.0, 1.0); }, Out);
			Out.Lo = FMath::Clamp(X.Lo, 0.0, 1.0);
			Out.Hi = FMath::Clamp(X.Hi, 0.0, 1.0);
		}
		else if (Op == Abs)
		{
			Map(X, [](double V) { return FMath::Abs(V); }, Out);
			Out.Lo = X.Lo >= 0.0 ? X.Lo : X.Hi <= 0.0 ? -X.Hi : 0.0;
			Out.Hi = Bounded(X) ? FMath::Max(FMath::Abs(X.Lo), FMath::Abs(X.Hi)) : Big;
		}
		else if (Op == OneMinus)
		{
			Map(X, [](double V) { return 1.0 - V; }, Out);
			if (Bounded(X)) { Out.Lo = 1.0 - X.Hi; Out.Hi = 1.0 - X.Lo; }
		}
		else if (Op == Sqrt)
		{
			if (X.Lo >= 0.0)
			{
				Map(X, [](double V) { return FMath::Sqrt(V); }, Out);
			}
			Out.Lo = 0.0;
			if (X.Hi < Big) { Out.Hi = FMath::Sqrt(FMath::Max(X.Hi, 0.0)); }
		}
		else if (Op == Floor)
		{
			Map(X, [](double V) { return FMath::FloorToDouble(V); }, Out);
			if (Bounded(X)) { Out.Lo = FMath::FloorToDouble(X.Lo); Out.Hi = FMath::FloorToDouble(X.Hi); }
		}
		else if (Op == Ceil)
		{
			Map(X, [](double V) { return FMath::CeilToDouble(V); }, Out);
			if (Bounded(X)) { Out.Lo = FMath::CeilToDouble(X.Lo); Out.Hi = FMath::CeilToDouble(X.Hi); }
		}
		else if (Op == Frac)
		{
			Map(X, [](double V) { return V - FMath::FloorToDouble(V); }, Out);
			Out.Lo = 0.0;
			Out.Hi = 1.0;
		}
		else if (Op == Sin || Op == Cos)
		{
			if (Op == Sin)
			{
				Map(X, [](double V) { return FMath::Sin(V); }, Out);
			}
			else
			{
				Map(X, [](double V) { return FMath::Cos(V); }, Out);
			}
			Out.Lo = -1.0;
			Out.Hi = 1.0;
		}
		else if (Op == Norm)
		{
			Out.Lo = -1.0;
			Out.Hi = 1.0;
		}
		return true;
	}
	return false;
}
} // namespace McpMaterialEGraph
