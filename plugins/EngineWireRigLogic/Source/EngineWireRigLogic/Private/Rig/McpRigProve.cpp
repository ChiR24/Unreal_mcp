// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigProve.h"

#if MCP_HAS_RIGLOGIC
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

namespace McpRig
{
double P95Micros(TArray<uint64> Cycles)
{
	if (Cycles.Num() == 0) return 0.0;
	Cycles.Sort();
	const int32 At = FMath::Clamp(FMath::CeilToInt32(0.95 * Cycles.Num()) - 1, 0, Cycles.Num() - 1);
	return FPlatformTime::ToSeconds64(Cycles[At]) * 1e6;
}

void RandomControls(FRandomStream& Rng, const TArray<FVector2d>& Ranges, int32 Count, double Density, TArray<float>& Out)
{
	Out.Init(0.f, Count);
	for (int32 I = 0; I < Count; ++I)
		if (Rng.FRand() < Density)
		{
			const FVector2d R = Ranges.IsValidIndex(I) ? Ranges[I] : FVector2d(0.0, 1.0);
			Out[I] = float(FMath::Lerp(R.X, R.Y, double(Rng.FRand())));
		}
}

TSharedPtr<FJsonObject> RuleRow(int32 Checked, int32 Failed, const FString& Text)
{
	TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
	R->SetNumberField(TEXT("checked"), Checked);
	R->SetNumberField(TEXT("failed"), Failed);
	R->SetStringField(TEXT("text"), Text);
	return R;
}

TArray<FLodProof> ProveDeviation(FEval& Before, FEval& After, const FGeometry& Geometry, const FBehavior& Pruned, int32 Random, int32 Seed)
{
	TArray<FLodProof> Out;
	const int32 Raw = Before.RawControls();
	FRandomStream Rng(Seed);
	TArray<FTransform> WA, WB, SA, SB;
	for (int32 L = 0; L < Before.Lods(); ++L)
	{
		FLodProof& P = Out.AddDefaulted_GetRef();
		Before.SetLOD(L);
		After.SetLOD(L);
		TArray<uint64> CA, CB;
		const int32 Total = Raw + 2 + Random;
		for (int32 S = 0; S < Total; ++S)
		{
			// Each raw control alone at the top of its range, all of them there, none, then sparse random settings
			// within the ranges (the ones the anim node can feed: curves in [0, 1], driver-joint quaternions in [-1, 1]).
			TArray<float> C;
			C.Init(0.f, Raw);
			auto RangeTop = [&](int32 Column) { return Pruned.InputRanges.IsValidIndex(Column) ? float(Pruned.InputRanges[Column].Y) : 1.f; };
			if (S < Raw) C[S] = RangeTop(S);
			else if (S == Raw)
				for (int32 Column = 0; Column < Raw; ++Column) C[Column] = RangeTop(Column);
			else if (S > Raw + 1) RandomControls(Rng, Pruned.InputRanges, Raw, 0.15, C);
			CA.Add(FastestRun([&](int32) { return Before.Run(C); }));
			CB.Add(FastestRun([&](int32) { return After.Run(C); }));
			Before.World(WA);
			After.World(WB);
			for (const uint16 J : Pruned.LodJoints[L])
			{
				const double D = FVector::Distance(WA[J].GetLocation(), WB[J].GetLocation());
				if (D > P.MaxJoint)
				{
					P.MaxJoint = D;
					P.WorstJoint = Pruned.JointNames[J];
				}
			}
			++P.Samples;
			if (S <= Raw + 1 || !Geometry.LodMeshes.IsValidIndex(L)) continue;
			SkinningTransforms(Before, WA, SA);
			SkinningTransforms(After, WB, SB);
			for (const int32 M : Geometry.LodMeshes[L])
			{
				const FMesh& Mesh = Geometry.Meshes[M];
				for (int32 V = 0; V < Mesh.Positions.Num(); ++V)
				{
					const double D = FVector::Distance(Deform(Mesh, V, SA, Mesh.Positions), Deform(Mesh, V, SB, Mesh.Positions));
					if (D <= P.MaxVertex) continue;
					P.MaxVertex = D;
					// Named by the joint that weighs most on it.
					const TPair<uint16, float>* Top = nullptr;
					for (const TPair<uint16, float>& W : Mesh.Skin[V]) Top = !Top || W.Value > Top->Value ? &W : Top;
					P.WorstVertex = FString::Printf(TEXT("%s vertex %d (%s)"), *Mesh.Name, V, Top && Pruned.JointNames.IsValidIndex(Top->Key) ? *Pruned.JointNames[Top->Key] : TEXT("unskinned"));
				}
			}
		}
		P.MovedBefore = Before.MovedJoints().Num();
		P.MovedAfter = After.MovedJoints().Num();
		P.P95Before = P95Micros(CA);
		P.P95After = P95Micros(CB);
	}
	return Out;
}
} // namespace McpRig
#endif
