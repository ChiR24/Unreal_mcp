// Copyright (c) 2025 EngineWire Contributors
//
// The values of the CAD decompiler's list forms (Public/McpEGraphCad.h): List, RList, Rep, Tab, Tab2 and Polar.

#include "Core/EGraph/Cad/McpEGraphCadDetail.h"

namespace McpEGraphCadDetail
{
bool EvaluateList(const FMcpTerm& Term, TArray<FVector>& Out, FString& OutError)
{
	Out.Reset();
	auto Vec = [](const FMcpTerm& T, FVector& V)
	{
		const bool bOk = T.Op == Vec3 && T.Children.Num() == 3 && T.Children[0].IsNum() && T.Children[1].IsNum() && T.Children[2].IsNum();
		V = bOk ? FVector(T.Children[0].Value, T.Children[1].Value, T.Children[2].Value) : FVector::ZeroVector;
		return bOk;
	};
	FVector A, B, C;
	const TArray<FMcpTerm>& K = Term.Children;
	const auto N = [&K](int32 Index) { return K.IsValidIndex(Index) && K[Index].IsNum() ? FMath::Max(0, FMath::RoundToInt(K[Index].Value)) : -1; };
	if (Term.Op == List || Term.Op == RList)
	{
		for (const FMcpTerm& Child : K)
		{
			if (!Vec(Child, Out.AddDefaulted_GetRef()))
			{
				OutError = TEXT("a list element is not a (Vec3 x y z)");
				return false;
			}
		}
		return true;
	}
	if (Term.Op == McpEGraphCadDetail::Rep && K.Num() == 2 && N(0) >= 0 && Vec(K[1], A))
	{
		Out.Init(A, N(0));
		return true;
	}
	if (Term.Op == Tab && K.Num() == 3 && N(0) >= 0 && Vec(K[1], A) && Vec(K[2], B))
	{
		for (int32 I = 0; I < N(0); ++I)
		{
			Out.Add(A + I * B);
		}
		return true;
	}
	if (Term.Op == Tab2 && K.Num() == 5 && N(0) >= 0 && N(1) >= 0 && Vec(K[2], A) && Vec(K[3], B) && Vec(K[4], C))
	{
		for (int32 I = 0; I < N(0); ++I)
		{
			for (int32 J = 0; J < N(1); ++J)
			{
				Out.Add(A + I * B + J * C);
			}
		}
		return true;
	}
	if (Term.Op == Polar && K.Num() == 5 && N(0) >= 0 && Vec(K[1], A) && K[2].IsNum() && K[3].IsNum() && K[4].IsNum())
	{
		for (int32 I = 0; I < N(0); ++I)
		{
			const double Theta = FMath::DegreesToRadians(K[3].Value + I * K[4].Value);
			Out.Add(A + K[2].Value * FVector(FMath::Cos(Theta), FMath::Sin(Theta), 0.0));
		}
		return true;
	}
	OutError = FString::Printf(TEXT("not a list form: %s"), *Term.ToString().Left(200));
	return false;
}
} // namespace McpEGraphCadDetail
