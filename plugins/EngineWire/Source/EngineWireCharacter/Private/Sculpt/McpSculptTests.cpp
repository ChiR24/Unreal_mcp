// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculptRequest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSculptTest, "EngineWire.Character.Sculpt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSculptTest::RunTest(const FString& Parameters)
{
	using namespace McpSculpt;
	TestTrue(TEXT("smooth min is the min far apart"), FMath::IsNearlyEqual(SmoothMin(1.0, 5.0, 2.0), 1.0));
	TestTrue(TEXT("smooth min lies below the min where they meet"), SmoothMin(1.0, 1.0, 2.0) < 1.0 - 0.4);
	TestTrue(TEXT("blend 0 is the min"), SmoothMin(3.0, -2.0, 0.0) == -2.0);
	// A sphere stroke of radius 30 at 2 cm voxels: a closed manifold of the sphere's volume.
	FStroke Ball;
	Ball.Points = {FVector3d(0, 0, 0)};
	Ball.Radii = {30.0};
	const double Voxel = 2.0, Band = 6.0;
	FGrid Grid;
	Grid.Init(Ball.Bounds(), Voxel, 4, float(Band));
	ApplyStroke(Ball, Band, Grid);
	McpSpatial::FMesh Mesh = Extract(Grid);
	McpSpatial::FTopology Top = McpSpatial::Analyze(Mesh, 1e-9, true);
	TestTrue(TEXT("the sphere's zero set is a closed manifold with no crossing faces"), Top.bManifold && Top.SelfIntersections == 0 && Top.Components == 1 && Top.Genus == 0);
	const double Exact = 4.0 / 3.0 * PI * 27000.0;
	const double Raw = Volume(Mesh);
	TestTrue(FString::Printf(TEXT("the extraction holds the sphere's volume (%.1f of %.1f)"), Raw, Exact), FMath::Abs(Raw - Exact) / Exact < 0.02);
	// Taubin keeps the volume that Laplacian smoothing loses.
	const TArray<TArray<int32>> Ring = Rings(Mesh);
	const std::atomic<bool> Stopped{true};
	TestTrue(TEXT("a stop set before the rings are made leaves none"), Ring.Num() == Mesh.Positions.Num() && Rings(Mesh, &Stopped).Num() == 0);
	McpSpatial::FMesh Lap = Mesh;
	Smooth(Lap.Positions, Ring, 20, 0.5, 0.0);
	Smooth(Mesh.Positions, Ring, 20, 0.5, TaubinMu(0.5, 0.1));
	const double Taubin = FMath::Abs(Volume(Mesh) - Raw) / Raw, Laplace = FMath::Abs(Volume(Lap) - Raw) / Raw;
	TestTrue(FString::Printf(TEXT("Taubin's change (%.4f) is under a third of Laplacian's (%.4f) and under 1%%"), Taubin, Laplace), Taubin < Laplace / 3.0 && Taubin < 0.01);
	TestTrue(TEXT("mu for lambda 0.5 and pass band 0.1 is about -0.526"), FMath::IsNearlyEqual(TaubinMu(0.5, 0.1), -0.5263, 1e-3));
	double Worst = 0.0;
	for (const FVector3d& P : Mesh.Positions) Worst = FMath::Max(Worst, FMath::Abs(P.Size() - 30.0));
	TestTrue(FString::Printf(TEXT("the smoothed sphere stays within a voxel of radius 30 (%.3f)"), Worst), Worst < Voxel);
	Top = McpSpatial::Analyze(Mesh, 1e-9, true);
	TestTrue(TEXT("the smoothed sphere is still a closed manifold with no crossing faces"), Top.bManifold && Top.SelfIntersections == 0);
	// A spot painted on its top, and one across that: each edge lies on the paint's own, whatever triangles there were.
	TArray<FStrokeSpec> Strokes;
	Strokes.SetNum(3);
	Strokes[0].Stroke = Strokes[1].Stroke = Strokes[2].Stroke = Ball;
	Strokes[0].Material = 0;
	Strokes[1].Stroke.Op = Strokes[2].Stroke.Op = FStroke::EOp::Paint;
	Strokes[1].Stroke.Points = {FVector3d(0, 0, 30)};
	Strokes[2].Stroke.Points = {FVector3d(14, 0, 27)};
	Strokes[1].Stroke.Radii = Strokes[2].Stroke.Radii = {12.0};
	Strokes[1].Material = 1, Strokes[2].Material = 2;
	const double Before = Volume(Mesh);
	const int32 Uncut = Mesh.NumTriangles();
	TArray<int32> Painted, Reached;
	AssignGroups(Mesh, nullptr, Strokes, Painted, Reached);
	double Off = 0.0;
	TArray<TSet<int32>> Around;
	Around.SetNum(Mesh.Positions.Num());
	for (int32 I = 0; I < Mesh.Indices.Num(); ++I) Around[Mesh.Indices[I]].Add(Mesh.TriGroups[I / 3]);
	for (int32 V = 0; V < Around.Num(); ++V)
	{
		if (Around[V].Num() == 2) Off = FMath::Max(Off, FMath::Min(FMath::Abs(Strokes[1].Stroke.Distance(Mesh.Positions[V])), FMath::Abs(Strokes[2].Stroke.Distance(Mesh.Positions[V]))));
	}
	Top = McpSpatial::Analyze(Mesh, 1e-9, true);
	TestTrue(FString::Printf(TEXT("the edges of paint lie on it (%.3f off at most), %d of %d triangles more"), Off, Mesh.NumTriangles() - Uncut, Uncut), Off < 0.2 && Mesh.NumTriangles() > Uncut);
	TestTrue(TEXT("the ball is closed as before, and as large"), Top.bManifold && Top.SelfIntersections == 0 && FMath::IsNearlyEqual(Volume(Mesh), Before, 1e-6 * Before));
	TestTrue(TEXT("each spot holds triangles, the later one all it reaches"), Painted[1] > 0 && Painted[1] < Reached[1] && FMath::Abs(Painted[2] - Reached[2]) <= Reached[2] / 50);
	// An egg and a box with round edges, each turned, by themselves: their volumes, and a point on each one's own axis.
	for (const FStroke::EForm Form : {FStroke::EForm::Egg, FStroke::EForm::Box})
	{
		FStroke Turned;
		Turned.Form = Form;
		Turned.Points = {FVector3d(5, -3, 8)};
		Turned.Half = FVector3d(30, 18, 12);
		Turned.Radii = {12.0};
		Turned.Round = 4.0;
		Turned.Turn = FRotator3d(20.0, 40.0, 0.0).Quaternion();
		FGrid Own;
		Own.Init(Turned.Bounds(), 1.5, 4, 6.0f);
		ApplyStroke(Turned, 6.0, Own);
		const McpSpatial::FMesh Shape = Extract(Own);
		const bool bEgg = Form == FStroke::EForm::Egg;
		// The box less what its rounded edges and corners leave out: (4 - pi) r^2 along each edge between two corners, and (8 - 4 pi / 3) r^3.
		const double Wanted = bEgg ? 4.0 / 3.0 * UE_DOUBLE_PI * 30 * 18 * 12 : 60.0 * 36 * 24 - (4.0 - UE_DOUBLE_PI) * 16.0 * (52 + 28 + 16) - (8.0 - 4.0 / 3.0 * UE_DOUBLE_PI) * 64.0;
		TestTrue(FString::Printf(TEXT("%s holds its volume (%.0f of %.0f)"), bEgg ? TEXT("an egg") : TEXT("a box"), Volume(Shape), Wanted), FMath::Abs(Volume(Shape) / Wanted - 1.0) < 0.02 && McpSpatial::Analyze(Shape, 1e-9, true).bManifold);
		TestTrue(TEXT("its tip lies where it was turned to"), FMath::IsNearlyZero(Turned.Distance(Turned.Points[0] + Turned.Turn.RotateVector(FVector3d(30, 0, 0))), 1e-6));
	}
	// A capsule carved through it: one hole, genus 1.
	FStroke Drill;
	Drill.Op = FStroke::EOp::Carve;
	Drill.Points = {FVector3d(0, 0, -50), FVector3d(0, 0, 50)};
	Drill.Radii = {10.0, 10.0};
	Drill.Blend = 3.0;
	FGrid Holed;
	Holed.Init(Ball.Bounds(), Voxel, 4, float(Band));
	ApplyStroke(Ball, Band, Holed);
	ApplyStroke(Drill, Band, Holed);
	// A stop flag already set: the stroke leaves every node as it was.
	FGrid Halted;
	Halted.Init(Ball.Bounds(), Voxel, 4, float(Band));
	const std::atomic<bool> Stop{true};
	ApplyStroke(Ball, Band, Halted, &Stop);
	TestTrue(TEXT("a stopped stroke changes no node"), !Halted.Phi.ContainsByPredicate([Band](float V) { return V != float(Band); }));
	TestTrue(TEXT("the drill's axis is empty"), Holed.Sample(FVector3d(0, 0, 0)) > 0.0);
	TestTrue(TEXT("the ball's side is solid"), Holed.Sample(FVector3d(20, 0, 0)) < 0.0);
	const McpSpatial::FMesh Ring2 = Extract(Holed);
	Top = McpSpatial::Analyze(Ring2, 1e-9, true);
	TestTrue(FString::Printf(TEXT("the drilled ball is one closed manifold of genus 1 (genus %d)"), Top.Genus), Top.bManifold && Top.Genus == 1 && Top.Components == 1);
	// Solidify an open soup: the drilled ball with its top cap's triangles dropped still reads as solid inside.
	McpSpatial::FMesh Open = Mesh;
	Open.Indices.Reset();
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		const FVector3d C = (Mesh.Positions[Mesh.Indices[T * 3]] + Mesh.Positions[Mesh.Indices[T * 3 + 1]] + Mesh.Positions[Mesh.Indices[T * 3 + 2]]) / 3.0;
		if (C.Z < 27.0) Open.Indices.Append({Mesh.Indices[T * 3], Mesh.Indices[T * 3 + 1], Mesh.Indices[T * 3 + 2]});
	}
	FGrid Solid;
	Solid.Init(Ball.Bounds(), Voxel, 4, float(Band));
	Solidify(Open, Band, Solid);
	const McpSpatial::FMesh Closed = Extract(Solid);
	Top = McpSpatial::Analyze(Closed, 1e-9, false);
	TestTrue(TEXT("an open soup solidifies into one closed manifold"), Top.bManifold && Top.Components == 1);
	TestTrue(FString::Printf(TEXT("of about the sphere's volume (%.1f)"), Volume(Closed)), FMath::Abs(Volume(Closed) - Exact) / Exact < 0.05);
	return true;
}
#endif
