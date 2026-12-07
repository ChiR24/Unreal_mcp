// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRig.h"

namespace McpRig
{
double RowBound(const float* Row, int32 Count)
{
	double Pos = 0.0, Neg = 0.0;
	for (int32 I = 0; I < Count; ++I) (Row[I] > 0.f ? Pos : Neg) += FMath::Abs(double(Row[I]));
	return FMath::Max(Pos, Neg);
}

double RowBound(const float* Row, const uint16* Inputs, int32 Count, const TArray<FVector2d>& Ranges)
{
	if (Ranges.Num() == 0) return RowBound(Row, Count);
	double Hi = 0.0, Lo = 0.0;
	for (int32 I = 0; I < Count; ++I)
	{
		const double V = Row[I];
		if (V == 0.0) continue;
		const FVector2d R = Ranges.IsValidIndex(Inputs[I]) ? Ranges[Inputs[I]] : FVector2d(0.0, 1.0);
		if (R.X <= -UE_DOUBLE_BIG_NUMBER || R.Y >= UE_DOUBLE_BIG_NUMBER) return TNumericLimits<double>::Max();
		Hi += FMath::Max(V * R.X, V * R.Y);
		Lo += FMath::Min(V * R.X, V * R.Y);
	}
	return FMath::Max(Hi, -Lo);
}

double Chord(double Reach, double Angle)
{
	return 2.0 * Reach * FMath::Sin(0.5 * FMath::Min(FMath::Max(0.0, Angle), UE_DOUBLE_PI));
}

FVector2d PsdRange(double Weight, const TArray<FVector2d>& Inputs)
{
	double Lo = 1.0, Hi = 1.0;
	for (const FVector2d& R : Inputs)
	{
		// Each input clamped to [0, 1] first: its interval clamped, so every factor is non-negative.
		Lo *= FMath::Clamp(R.X, 0.0, 1.0);
		Hi *= FMath::Clamp(R.Y, 0.0, 1.0);
	}
	const double A = Weight * Lo, B = Weight * Hi;
	return FVector2d(FMath::Min(1.0, FMath::Min(A, B)), FMath::Min(1.0, FMath::Max(A, B)));
}

TArray<TArray<double>> JointErrors(const FBehavior& Rig, const TArray<double>& Reach)
{
	const int32 Joints = Rig.JointNames.Num();
	TArray<TArray<double>> Out;
	for (int32 L = 0; L < Rig.LodCount; ++L)
	{
		TArray<double> T2, Turn, Scale;
		T2.Init(0.0, Joints);
		Turn.Init(0.0, Joints);
		Scale.Init(0.0, Joints);
		for (const FGroup& G : Rig.Groups)
		{
			const int32 Rows = G.Lods.IsValidIndex(L) ? G.Lods[L] : 0;
			for (int32 R = 0; R < Rows; ++R)
			{
				const int32 J = G.Outputs[R] / AttrsPerJoint, Attr = G.Outputs[R] % AttrsPerJoint;
				if (J >= Joints) continue;
				const double B = RowBound(G.Values.GetData() + R * G.Inputs.Num(), G.Inputs.GetData(), G.Inputs.Num(), Rig.InputRanges);
				if (Attr < 3) T2[J] += B * B;
				else if (Attr < 6) Turn[J] += FMath::DegreesToRadians(B);
				else Scale[J] = FMath::Max(Scale[J], B);
			}
		}
		TArray<double>& E = Out.AddDefaulted_GetRef();
		E.SetNum(Joints);
		for (int32 J = 0; J < Joints; ++J)
		{
			const double Sum = FMath::Sqrt(T2[J]) + Reach[J] * Scale[J] + Chord(Reach[J], Turn[J]);
			E[J] = FMath::IsFinite(Sum) && Sum < TNumericLimits<double>::Max() ? Sum : TNumericLimits<double>::Max();
		}
	}
	return Out;
}

TArray<double> Reach(const FBehavior& Rig, const TArray<FVector3d>& JointPositions, const TArray<FVector3d>& Points, const TArray<int32>& Owners)
{
	TArray<double> Out;
	Out.Init(0.0, Rig.JointNames.Num());
	auto Carry = [&](const FVector3d& P, int32 J)
	{
		for (int32 A = J, Guard = 0; A != INDEX_NONE && Guard < 1024; A = Rig.Parents[A], ++Guard) Out[A] = FMath::Max(Out[A], FVector3d::Distance(P, JointPositions[A]));
	};
	for (int32 J = 0; J < JointPositions.Num(); ++J) Carry(JointPositions[J], J);
	for (int32 I = 0; I < Points.Num(); ++I) Carry(Points[I], Owners[I]);
	return Out;
}

FProfile Prune(const FBehavior& Rig, const TArray<TArray<double>>& Errors, const TArray<double>& Tolerances, const TArray<TSet<uint16>>& Skinning)
{
	const int32 Joints = Rig.JointNames.Num();
	TArray<TArray<int32>> Children;
	Children.SetNum(Joints);
	for (int32 J = 0; J < Joints; ++J)
		if (Rig.Parents[J] != INDEX_NONE) Children[Rig.Parents[J]].Add(J);
	FProfile P;
	P.KeptTo.Init(INDEX_NONE, Joints);
	TArray<bool> Pruned;
	Pruned.Init(false, Joints);
	double Tol = 0.0;
	for (int32 L = 0; L < Rig.LodCount; ++L)
	{
		Tol = FMath::Max(Tol, Tolerances.IsValidIndex(L) ? Tolerances[L] : Tolerances.Last());
		TArray<bool> Animated;
		Animated.Init(false, Joints);
		for (const FGroup& G : Rig.Groups)
			for (int32 R = 0; R < (G.Lods.IsValidIndex(L) ? G.Lods[L] : 0); ++R)
				if (G.Outputs[R] / AttrsPerJoint < Joints) Animated[G.Outputs[R] / AttrsPerJoint] = true;
		const TArray<double>& E = Errors[L];
		// The heaviest chain below a joint, counting pruned joints only.
		TFunction<double(int32)> Down = [&](int32 K) -> double
		{
			double Best = 0.0;
			for (const int32 C : Children[K]) Best = FMath::Max(Best, Down(C));
			return Best + (Pruned[K] ? E[K] : 0.0);
		};
		TArray<int32> Order;
		for (int32 J = 0; J < Joints; ++J)
			if (Animated[J] && !Pruned[J]) Order.Add(J);
		Order.StableSort([&](int32 A, int32 B) { return E[A] < E[B]; });
		for (const int32 J : Order)
		{
			double Up = 0.0;
			for (int32 A = Rig.Parents[J], Guard = 0; A != INDEX_NONE && Guard < 1024; A = Rig.Parents[A], ++Guard) Up += Pruned[A] ? E[A] : 0.0;
			double Below = 0.0;
			for (const int32 C : Children[J]) Below = FMath::Max(Below, Down(C));
			if (Up + E[J] + Below <= Tol) Pruned[J] = true;
		}
		double Bound = 0.0;
		int32 Before = 0, After = 0;
		for (int32 J = 0; J < Joints; ++J)
		{
			if (Rig.Parents[J] == INDEX_NONE) Bound = FMath::Max(Bound, Down(J));
			Before += Animated[J] ? 1 : 0;
			After += Animated[J] && !Pruned[J] ? 1 : 0;
			if (Animated[J] && !Pruned[J]) P.KeptTo[J] = L;
		}
		P.Bound.Add(Bound);
		P.AnimatedBefore.Add(Before);
		P.AnimatedAfter.Add(After);
		// The LOD's joints: with geometry, what is still animated or skins a mesh, closed under parents; without it, the
		// DNA's own list (nothing known to be unskinned).
		const TArray<uint16>& Listed = Rig.LodJoints.IsValidIndex(L) ? Rig.LodJoints[L] : TArray<uint16>();
		TSet<uint16> Need;
		const bool bGeometry = Skinning.IsValidIndex(L) && Skinning[L].Num() > 0;
		for (const uint16 J : Listed)
			if (!bGeometry || (Animated[J] && !Pruned[J]) || Skinning[L].Contains(J)) Need.Add(J);
		const TSet<uint16> Original(Listed);
		for (const uint16 J : Need.Array())
			for (int32 A = Rig.Parents[J], Guard = 0; A != INDEX_NONE && Guard < 1024; A = Rig.Parents[A], ++Guard)
			{
				bool bWas = false;
				Need.Add(uint16(A), &bWas);
				P.AncestorsAdded += !bWas && !Original.Contains(uint16(A)) ? 1 : 0;
			}
		TArray<uint16> List = Need.Array();
		List.Sort();
		P.LodJoints.Add(MoveTemp(List));
	}
	return P;
}

FBehavior Apply(const FBehavior& Rig, const FProfile& Profile)
{
	FBehavior Out = Rig;
	Out.LodJoints = Profile.LodJoints;
	for (FGroup& G : Out.Groups)
	{
		const int32 Cols = G.Inputs.Num();
		TArray<int32> Keep, Rows;
		for (int32 R = 0; R < G.Outputs.Num(); ++R)
		{
			int32 Depth = INDEX_NONE;
			for (int32 L = 0; L < G.Lods.Num(); ++L)
				if (R < G.Lods[L]) Depth = L;
			const int32 J = G.Outputs[R] / AttrsPerJoint;
			Depth = FMath::Min(Depth, Profile.KeptTo.IsValidIndex(J) ? Profile.KeptTo[J] : INDEX_NONE);
			if (Depth == INDEX_NONE) continue;
			Rows.Add(R);
			Keep.Add(Depth);
		}
		TArray<int32> Order;
		for (int32 I = 0; I < Rows.Num(); ++I) Order.Add(I);
		Order.StableSort([&](int32 A, int32 B) { return Keep[A] > Keep[B]; });
		TArray<bool> Used;
		Used.Init(false, Cols);
		for (const int32 R : Rows)
			for (int32 C = 0; C < Cols; ++C) Used[C] = Used[C] || G.Values[R * Cols + C] != 0.f;
		FGroup N;
		for (int32 C = 0; C < Cols; ++C)
			if (Used[C]) N.Inputs.Add(G.Inputs[C]);
		TSet<uint16> Joints;
		for (const int32 I : Order)
		{
			const int32 R = Rows[I];
			N.Outputs.Add(G.Outputs[R]);
			Joints.Add(uint16(G.Outputs[R] / AttrsPerJoint));
			for (int32 C = 0; C < Cols; ++C)
				if (Used[C]) N.Values.Add(G.Values[R * Cols + C]);
		}
		for (int32 L = 0; L < G.Lods.Num(); ++L) N.Lods.Add(uint16(Keep.FilterByPredicate([L](int32 D) { return D >= L; }).Num()));
		N.Joints = Joints.Array();
		N.Joints.Sort();
		G = MoveTemp(N);
	}
	return Out;
}

double PlateauFraction(const TArray<double>& Steps)
{
	double Total = 0.0;
	for (const double S : Steps) Total += S;
	if (Steps.Num() == 0 || Total <= 0.0) return 0.0;
	int32 Flat = 0;
	while (Flat < Steps.Num() && Steps[Steps.Num() - 1 - Flat] < 0.01 * Total / Steps.Num()) ++Flat;
	return double(Flat) / Steps.Num();
}

int32 ClosureViolations(const FBehavior& Rig)
{
	int32 Bad = 0;
	for (const TArray<uint16>& List : Rig.LodJoints)
	{
		const TSet<uint16> In(List);
		for (const uint16 J : List) Bad += Rig.Parents[J] != INDEX_NONE && !In.Contains(uint16(Rig.Parents[J])) ? 1 : 0;
	}
	for (const FGroup& G : Rig.Groups)
		for (int32 L = 1; L < G.Lods.Num(); ++L) Bad += G.Lods[L] > G.Lods[L - 1] ? 1 : 0;
	return Bad;
}
} // namespace McpRig
