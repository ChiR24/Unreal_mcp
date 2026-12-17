// Copyright (c) 2025 EngineWire Contributors
// compile_sculpt's work off the game thread: the source solidified, the strokes applied, the surface extracted, smoothed
// and proved, the triangles given their materials. It reads plain data alone.

#include "Sculpt/McpSculptRequest.h"
#include "McpCharJson.h"
#include "McpCharWork.h"

#include "Dom/JsonObject.h"

namespace McpSculpt
{
bool RunSculpt(FSculptWork& W, const McpCharWork::FRun& Run)
{
	const std::atomic<bool>* Stop = Run.Flag();
	auto Stopped = [&]()
	{
		if (!Run.Stopped()) return false;
		W.Why = TEXT("the sculpt was cancelled");
		W.Code = TEXT("CANCELLED");
		return true;
	};
	Run.Progress(5.0f, TEXT("solidifying the source"));
	W.Grid.Init(W.Box, W.Voxel, W.Pad, float(W.Band));
	W.Inside = W.Source.NumTriangles() > 0 ? Solidify(W.Source, W.Band, W.Grid, Stop) : 0;
	for (const FStrokeSpec& S : W.Strokes)
	{
		if (Stopped()) return false;
		if (S.Stroke.Op != FStroke::EOp::Paint) ApplyStroke(S.Stroke, W.Band, W.Grid);
	}
	if (Stopped()) return false;
	Run.Progress(35.0f, TEXT("extracting the surface"));
	W.Mesh = Extract(W.Grid);
	if (W.Mesh.NumTriangles() == 0)
	{
		W.Why = TEXT("The sculpt leaves no solid (every stroke carves, or the source has no inside).");
		W.Code = TEXT("EMPTY_RESULT");
		return false;
	}
	W.RawVolume = Volume(W.Mesh);
	// Taubin lambda|mu, and the same steps of plain Laplacian smoothing on a copy for comparison.
	Run.Progress(50.0f, FString::Printf(TEXT("smoothing %d vertices"), W.Mesh.Positions.Num()));
	const TArray<TArray<int32>> Ring = Rings(W.Mesh);
	TArray<FVector3d> Laplacian = W.Mesh.Positions;
	Smooth(Laplacian, Ring, W.Iterations, W.Lambda, 0.0, Stop);
	const TArray<FVector3d> Extracted = W.Mesh.Positions;
	Smooth(W.Mesh.Positions, Ring, W.Iterations, W.Lambda, W.Mu, Stop);
	if (Stopped()) return false;
	// A position the smoothing did not leave finite is never written: the parameters were held to a stable filter, so
	// one here is a fault to report, not a mesh.
	for (const FVector3d& P : W.Mesh.Positions)
	{
		if (FMath::IsFinite(P.X) && FMath::IsFinite(P.Y) && FMath::IsFinite(P.Z)) continue;
		W.Why = FString::Printf(TEXT("Smoothing left a vertex at a position that is not finite (lambda %g, mu %g, %d steps). Nothing was written."), W.Lambda, W.Mu, W.Iterations);
		W.Code = TEXT("NON_FINITE_RESULT");
		return false;
	}
	W.Unsmoothed = W.Iterations > 0 ? UncrossSmoothing(W.Mesh, Extracted, Ring, 1e-6 * W.Box.GetSize().Size()) : 0;
	McpSpatial::FMesh LaplacianMesh;
	LaplacianMesh.Positions = MoveTemp(Laplacian);
	LaplacianMesh.Indices = W.Mesh.Indices;
	W.LaplacianVolume = Volume(LaplacianMesh);
	Run.Progress(75.0f, TEXT("proving the sculpt"));
	W.Rules = Prove(W.Mesh, W.Grid, W.Strokes, W.Tolerance, W.RawVolume, W.MaxVolumeChange, W.Failed);
	W.Grid.Phi.Empty();
	AssignGroups(W.Mesh, W.Source.NumTriangles() > 0 ? &W.Source : nullptr, W.Strokes, W.Painted, W.Reached);
	// paint: each paint stroke reached some of the surface (one that reaches none marks nothing, which is a mistake).
	// One that reached it but was painted over whole by later strokes shows nothing either: the text counts those.
	int32 PaintMissed = 0, PaintCovered = 0;
	for (int32 S = 0; S < W.Strokes.Num(); ++S)
	{
		if (W.Strokes[S].Stroke.Op != FStroke::EOp::Paint) continue;
		++W.Paints;
		PaintMissed += W.Reached[S] == 0 ? 1 : 0;
		PaintCovered += W.Reached[S] > 0 && W.Painted[S] == 0 ? 1 : 0;
	}
	if (W.Paints > 0)
	{
		W.Failed += PaintMissed;
		W.Rules->SetObjectField(TEXT("paint"), McpCharJson::Rule(W.Paints, PaintMissed,
			FString::Printf(TEXT("%d paint strokes, %d reaching no surface, %d painted over whole by later strokes"), W.Paints, PaintMissed, PaintCovered)));
	}
	SetVertexNormals(W.Mesh);
	W.FinalVolume = Volume(W.Mesh);
	return true;
}
} // namespace McpSculpt
