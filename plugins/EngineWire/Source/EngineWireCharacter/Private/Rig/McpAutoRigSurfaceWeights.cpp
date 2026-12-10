// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRigWeights.h"

#include "Async/ParallelFor.h"

namespace McpAutoRig
{
void SurfaceWeights(const FSurface& Surface, const FSkeleton& Skeleton, const FWeightOptions& Options, const McpSpatial::FWindingNumber& Winding, const FSolidGrid& Grid,
	const FHandleCells& Cells, const TArray<TArray<float>>& CellWeight, FWeightResult& Out)
{
	const int32 NB = Skeleton.Bones.Num();
	const int32 NH = Cells.HandleBones.Num();
	const TArray<int32>& HandleBones = Cells.HandleBones;
	const TArray<int32>& Kept = Cells.Kept;
	const TArray<int32>& KeptIndex = Cells.KeptIndex;
	// Surface vertices: trilinear over the cell centres around them that they can see through the solid.
	const int32 NV = Surface.Positions.Num();
	TArray<FVector3d> Probe;
	TArray<FIntVector> ProbeOf; // vertex, unknown, corner weight * 1e6 (int)
	TArray<double> ProbeWeight;
	for (int32 V = 0; V < NV; ++V)
	{
		const FVector3d F = (Surface.Positions[V] - Grid.Origin) / Grid.H;
		const FIntVector Base(FMath::FloorToInt(F.X), FMath::FloorToInt(F.Y), FMath::FloorToInt(F.Z));
		const FVector3d T = F - FVector3d(Base.X, Base.Y, Base.Z);
		for (int32 K = 0; K < 8; ++K)
		{
			const FIntVector C = Base + FIntVector(K & 1, (K >> 1) & 1, (K >> 2) & 1);
			const int32 U = Grid.UnknownAt(C);
			if (U == INDEX_NONE || KeptIndex[U] == INDEX_NONE) continue;
			const double Wt = ((K & 1) ? T.X : 1.0 - T.X) * (((K >> 1) & 1) ? T.Y : 1.0 - T.Y) * (((K >> 2) & 1) ? T.Z : 1.0 - T.Z);
			Probe.Add(0.5 * (Surface.Positions[V] + Grid.Center(C)));
			ProbeOf.Add(FIntVector(V, U, 0));
			ProbeWeight.Add(FMath::Max(Wt, 1e-6));
		}
	}
	TArray<double> ProbeW;
	ProbeW.SetNumZeroed(Probe.Num());
	Winding.QueryMany(Probe, ProbeW);
	TArray<TArray<TPair<int32, double>>> Corners;
	Corners.SetNum(NV);
	for (int32 I = 0; I < Probe.Num(); ++I)
	{
		if (FMath::Abs(ProbeW[I]) >= 0.5) Corners[ProbeOf[I].X].Add({ProbeOf[I].Y, ProbeWeight[I]});
	}
	// No corner in sight: the nearest kept cell within three cells that it sees, else the nearest kept cell at all.
	for (int32 V = 0; V < NV; ++V)
	{
		if (Corners[V].Num()) continue;
		const FVector3d P = Surface.Positions[V];
		const FVector3d F = (P - Grid.Origin) / Grid.H;
		const FIntVector C0(FMath::RoundToInt(F.X), FMath::RoundToInt(F.Y), FMath::RoundToInt(F.Z));
		TArray<TPair<double, int32>> Near;
		for (int32 Z = -3; Z <= 3; ++Z)
			for (int32 Y = -3; Y <= 3; ++Y)
				for (int32 X = -3; X <= 3; ++X)
				{
					const int32 U = Grid.UnknownAt(C0 + FIntVector(X, Y, Z));
					if (U != INDEX_NONE && KeptIndex[U] != INDEX_NONE) Near.Add({FVector3d::DistSquared(Grid.Center(Grid.Cells[U]), P), U});
				}
		Near.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
		for (const TPair<double, int32>& N : Near)
		{
			if (FMath::Abs(Winding.Query(0.5 * (P + Grid.Center(Grid.Cells[N.Value])))) >= 0.5)
			{
				Corners[V].Add({N.Value, 1.0});
				break;
			}
		}
		if (Corners[V].Num()) continue;
		++Out.Unreached;
		int32 Best = Near.Num() ? Near[0].Value : INDEX_NONE;
		if (Best == INDEX_NONE)
		{
			double BestD = 1e300;
			for (int32 K : Kept)
			{
				const double D = FVector3d::DistSquared(Grid.Center(Grid.Cells[K]), P);
				if (D < BestD)
				{
					BestD = D;
					Best = K;
				}
			}
		}
		if (Best != INDEX_NONE) Corners[V].Add({Best, 1.0});
	}
	// Dense per vertex over the handles, normalized (partition of unity).
	TArray<float> Dense;
	Dense.SetNumZeroed(NV * NH);
	ParallelFor(NV, [&](int32 V)
	{
		double Total = 0.0;
		float* Row = Dense.GetData() + int64(V) * NH;
		for (int32 H = 0; H < NH; ++H)
		{
			double S = 0.0;
			for (const TPair<int32, double>& C : Corners[V]) S += C.Value * CellWeight[H][C.Key];
			Row[H] = float(S);
			Total += S;
		}
		if (Total > 0.0)
		{
			for (int32 H = 0; H < NH; ++H) Row[H] = float(Row[H] / Total);
		}
	});
	// Exact mirror symmetry where the mesh has it: each weight averaged with its mirror vertex's on the mirror bone.
	Out.Mirror = Options.bSymmetric ? FindMirror(Surface, Skeleton) : FMirror();
	TArray<int32> HandleOf;
	HandleOf.Init(INDEX_NONE, NB);
	for (int32 H = 0; H < NH; ++H) HandleOf[HandleBones[H]] = H;
	TArray<int32> MirrorHandle;
	MirrorHandle.Init(INDEX_NONE, NH);
	if (Out.Mirror.Axis != INDEX_NONE)
	{
		for (int32 H = 0; H < NH; ++H)
		{
			const int32 M = Out.Mirror.Bone[HandleBones[H]];
			MirrorHandle[H] = M >= 0 ? HandleOf[M] : INDEX_NONE;
		}
		TArray<float> Sym = Dense;
		for (int32 V = 0; V < NV; ++V)
		{
			const int32 MV = Out.Mirror.Vertex[V];
			if (MV == INDEX_NONE) continue;
			for (int32 H = 0; H < NH; ++H)
			{
				if (MirrorHandle[H] == INDEX_NONE) continue;
				Sym[int64(V) * NH + H] = 0.5f * (Dense[int64(V) * NH + H] + Dense[int64(MV) * NH + MirrorHandle[H]]);
			}
		}
		Dense = MoveTemp(Sym);
	}
	// The strongest MaxInfluences, those under MinWeight dropped, renormalized.
	Out.Vertices.SetNum(NV);
	for (int32 V = 0; V < NV; ++V)
	{
		TArray<FInfluence>& Inf = Out.Vertices[V];
		Inf.Reset();
		const float* Row = Dense.GetData() + int64(V) * NH;
		for (int32 H = 0; H < NH; ++H)
		{
			if (Row[H] > 0.0f) Inf.Add({HandleBones[H], Row[H]});
		}
		Inf.Sort([](const FInfluence& A, const FInfluence& B) { return A.Weight > B.Weight || (A.Weight == B.Weight && A.Bone < B.Bone); });
		if (Inf.Num() > Options.MaxInfluences) Inf.SetNum(Options.MaxInfluences);
		while (Inf.Num() > 1 && Inf.Last().Weight < Options.MinWeight) Inf.Pop();
		float Sum = 0.0f;
		for (const FInfluence& I : Inf) Sum += I.Weight;
		for (FInfluence& I : Inf) I.Weight = Sum > 0.0f ? I.Weight / Sum : 0.0f;
	}
	if (Out.Mirror.Axis != INDEX_NONE)
	{
		double Err = 0.0;
		int32 Pairs = 0;
		for (int32 V = 0; V < NV; ++V)
		{
			const int32 MV = Out.Mirror.Vertex[V];
			if (MV == INDEX_NONE) continue;
			TMap<int32, float> Mine, Theirs;
			for (const FInfluence& I : Out.Vertices[V]) Mine.Add(I.Bone, I.Weight);
			for (const FInfluence& I : Out.Vertices[MV]) Theirs.Add(Out.Mirror.Bone[I.Bone], I.Weight);
			double D = 0.0;
			for (const TPair<int32, float>& M : Mine) D += FMath::Abs(M.Value - Theirs.FindRef(M.Key));
			for (const TPair<int32, float>& T : Theirs) D += Mine.Contains(T.Key) ? 0.0 : T.Value;
			Err += 0.5 * D;
			++Pairs;
		}
		Out.SymmetryError = Pairs ? Err / Pairs : 0.0;
	}
}
} // namespace McpAutoRig
