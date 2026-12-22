// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculptRequest.h"

#include "Async/ParallelFor.h"
#include "McpCharLoops.h"
#include "HAL/PlatformAtomics.h"
#include "Dom/JsonObject.h"
#include "McpCharJson.h"

namespace McpSculpt
{
void AssignGroups(McpSpatial::FMesh& Mesh, const McpSpatial::FMesh* Source, TArrayView<const FStrokeSpec> Strokes, TArray<int32>& OutPainted, TArray<int32>& OutReached,
	const std::atomic<bool>* Stop)
{
	// OutReached: the triangles inside each paint stroke; OutPainted: those it still holds once the later strokes are on.
	OutReached.Init(0, Strokes.Num());
	TArray<int32> PaintedBy;
	PaintedBy.Init(INDEX_NONE, Mesh.NumTriangles());
	McpSpatial::FWindingNumber Tree;
	if (Source && Source->NumTriangles() > 0) Tree.Build(Source->Positions, Source->Indices, 2.0, 2, Stop);
	Mesh.TriGroups.Init(0, Mesh.NumTriangles());
	ParallelFor(Mesh.NumTriangles(), [&](int32 T)
	{
		if (Stop && Stop->load(std::memory_order_relaxed)) return;
		const FVector3d C = (Mesh.Positions[Mesh.Indices[T * 3]] + Mesh.Positions[Mesh.Indices[T * 3 + 1]] + Mesh.Positions[Mesh.Indices[T * 3 + 2]]) / 3.0;
		double Best = TNumericLimits<double>::Max();
		if (!Tree.IsEmpty())
		{
			int32 Tri = INDEX_NONE;
			FVector3d Bary;
			Best = Tree.NearestDistance(C, Tri, Bary);
			if (Tri != INDEX_NONE && Source->TriGroups.IsValidIndex(Tri)) Mesh.TriGroups[T] = Source->TriGroups[Tri];
		}
		for (const FStrokeSpec& S : Strokes)
		{
			if (S.Material < 0 || S.Stroke.Op != FStroke::EOp::Add) continue;
			const double D = FMath::Abs(S.Stroke.Distance(C));
			if (D < Best)
			{
				Best = D;
				Mesh.TriGroups[T] = S.Material;
			}
		}
		for (int32 S = 0; S < Strokes.Num(); ++S)
		{
			if (Strokes[S].Stroke.Op == FStroke::EOp::Paint && Strokes[S].Stroke.Distance(C) <= 0.0)
			{
				Mesh.TriGroups[T] = Strokes[S].Material;
				PaintedBy[T] = S;
				FPlatformAtomics::InterlockedIncrement(&OutReached[S]);
			}
		}
	}, McpCharLoops::Flags());
	OutPainted.Init(0, Strokes.Num());
	for (const int32 S : PaintedBy)
	{
		if (S != INDEX_NONE) ++OutPainted[S];
	}
}

TSharedPtr<FJsonObject> Prove(const McpSpatial::FMesh& Smoothed, const FGrid& Grid, TArrayView<const FStrokeSpec> Strokes, double Tolerance, double RawVolume, double MaxVolumeChange,
	int32& OutFailed, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	OutFailed = 0;
	if (Stopped()) return Rules;
	// manifold: the welded surface closed, oriented, and free of crossing faces.
	FBox3d Box(ForceInit);
	for (const FVector3d& P : Smoothed.Positions) Box += P;
	const McpSpatial::FTopology Top = McpSpatial::Analyze(Smoothed, 1e-6 * Box.GetSize().Size(), true, Stop);
	if (Stopped()) return Rules;
	const bool bManifold = Top.bManifold && Top.SelfIntersections == 0;
	OutFailed += bManifold ? 0 : 1;
	TSharedPtr<FJsonObject> M = McpCharJson::Rule(1, bManifold ? 0 : 1, FString::Printf(TEXT("%d boundary, %d non-manifold edges, %d non-manifold vertices, %d degenerate, %d crossing pairs; %d shells, genus %d"),
		Top.BoundaryEdges, Top.NonManifoldEdges, Top.NonManifoldVertices, Top.DegenerateTriangles, Top.SelfIntersections, Top.Components, Top.Genus));
	Rules->SetObjectField(TEXT("manifold"), M);
	// field: how far each smoothed vertex lies from the sculpted zero set, by the field's own value there.
	TArray<double> Off;
	Off.SetNumUninitialized(Smoothed.Positions.Num());
	ParallelFor(Off.Num(), [&](int32 V) { Off[V] = Stopped() ? 0.0 : FMath::Abs(Grid.Sample(Smoothed.Positions[V])); }, McpCharLoops::Flags());
	if (Stopped()) return Rules;
	int32 FieldFailed = 0;
	double Worst = 0.0;
	for (const double D : Off)
	{
		FieldFailed += D > Tolerance ? 1 : 0;
		Worst = FMath::Max(Worst, D);
	}
	if (Stopped()) return Rules;
	Off.Sort();
	const double P95 = Off.Num() ? Off[FMath::Min(Off.Num() - 1, int32(0.95 * Off.Num()))] : 0.0;
	OutFailed += FieldFailed;
	Rules->SetObjectField(TEXT("field"), McpCharJson::Rule(Off.Num(), FieldFailed, FString::Printf(TEXT("vertices off the sculpted surface: max %.4f cm, p95 %.4f cm, tolerance %.4f cm"), Worst, P95, Tolerance)));
	// volume: what the smoothing kept of the extraction's volume.
	if (Stopped()) return Rules;
	const double Volume = McpSculpt::Volume(Smoothed, Stop);
	if (Stopped()) return Rules;
	const double Change = RawVolume != 0.0 ? FMath::Abs(Volume - RawVolume) / FMath::Abs(RawVolume) : 0.0;
	const bool bVolume = Change <= MaxVolumeChange;
	OutFailed += bVolume ? 0 : 1;
	Rules->SetObjectField(TEXT("volume"), McpCharJson::Rule(1, bVolume ? 0 : 1, FString::Printf(TEXT("volume %.6g against %.6g extracted: %.3f%% change, at most %.3f%%"), Volume, RawVolume, 100.0 * Change, 100.0 * MaxVolumeChange)));
	// strokes: each chain's points are solid after an add and empty after a carve, unless a later stroke changed them.
	if (Stopped()) return Rules;
	McpSpatial::FWindingNumber Solid;
	Solid.Build(Smoothed.Positions, Smoothed.Indices, 2.0, 2, Stop);
	if (Stopped()) return Rules;
	// Each point weighs the later strokes' whole chains: the flag is read before every point and every later stroke.
	int32 Checked = 0, Failed = 0, Unresolved = 0;
	for (int32 S = 0; S < Strokes.Num(); ++S)
	{
		const FStroke& Stroke = Strokes[S].Stroke;
		if (Stroke.Op == FStroke::EOp::Inflate || Stroke.Op == FStroke::EOp::Paint) continue;
		for (int32 P = 0; P < Stroke.Points.Num(); ++P)
		{
			if (Stopped()) return Rules;
			if (Stroke.Radii[P] < 1.5 * Grid.Voxel)
			{
				++Unresolved;
				continue;
			}
			bool bSolid = Stroke.Op == FStroke::EOp::Add;
			for (int32 Later = S + 1; Later < Strokes.Num(); ++Later)
			{
				if (Stopped()) return Rules;
				const FStroke& L = Strokes[Later].Stroke;
				if ((L.Op == FStroke::EOp::Add || L.Op == FStroke::EOp::Carve) && L.Distance(Stroke.Points[P]) < 0.0) bSolid = L.Op == FStroke::EOp::Add;
			}
			++Checked;
			Failed += (Solid.Query(Stroke.Points[P]) >= 0.5) != bSolid ? 1 : 0;
		}
	}
	OutFailed += Failed;
	Rules->SetObjectField(TEXT("strokes"), McpCharJson::Rule(Checked, Failed, FString::Printf(TEXT("stroke points solid where added and empty where carved; %d points thinner than 1.5 voxels not checked"), Unresolved)));
	return Rules;
}
} // namespace McpSculpt
