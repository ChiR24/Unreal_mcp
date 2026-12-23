// Copyright (c) 2025 EngineWire Contributors
// audit_hard_surface's checks of a built mesh, against its program when one is given.

#include "HardSurface/McpHardSurfaceAuditChecks.h"

#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "McpCharLoops.h"
#include "Math/RandomStream.h"
#include "Dom/JsonValue.h"

namespace McpHardSurface
{
namespace
{
// Area-weighted points on the surface with the normal of the face each lies on (a fixed seed: the same mesh gives the
// same points).
void SampleSurface(const McpSpatial::FMesh& Mesh, int32 Count, TArray<FVector3d>& OutPoints, TArray<FVector3d>& OutNormals)
{
	const int32 NT = Mesh.NumTriangles();
	TArray<double> Cumulative;
	Cumulative.SetNum(NT);
	double Total = 0.0;
	for (int32 T = 0; T < NT; ++T)
	{
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		Total += 0.5 * ((Mesh.Positions[Mesh.Indices[3 * T + 1]] - A) ^ (Mesh.Positions[Mesh.Indices[3 * T + 2]] - A)).Size();
		Cumulative[T] = Total;
	}
	if (Total <= 0.0) return;
	FRandomStream Random(0x48534146);
	for (int32 I = 0; I < Count; ++I)
	{
		const double Pick = Random.GetFraction() * Total;
		int32 T = Algo::LowerBound(Cumulative, Pick);
		T = FMath::Clamp(T, 0, NT - 1);
		double U = Random.GetFraction(), V = Random.GetFraction();
		if (U + V > 1.0)
		{
			U = 1.0 - U;
			V = 1.0 - V;
		}
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const FVector3d& B = Mesh.Positions[Mesh.Indices[3 * T + 1]];
		const FVector3d& C = Mesh.Positions[Mesh.Indices[3 * T + 2]];
		OutPoints.Add(A + (B - A) * U + (C - A) * V);
		OutNormals.Add(((B - A) ^ (C - A)).GetSafeNormal());
	}
}
} // namespace

TSharedPtr<FJsonObject> Audit(const McpSpatial::FMesh& Mesh, const FProgram* Program, TArrayView<const FInstance> Instances, const FAuditOptions& Options,
	const std::atomic<bool>* Stop)
{
	// A cancel is read between the checks and inside the sampled ones, whose probes are the audit's long loops.
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	if (Stopped()) return nullptr;
	const double Start = FPlatformTime::Seconds();
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	FMcpRuleJudge Judge;
	FBox3d Box(ForceInit);
	for (const FVector3d& P : Mesh.Positions) Box += P;
	const double Diagonal = Box.IsValid ? Box.GetSize().Size() : 0.0;

	// manifold: closed, oriented, no fins or touching fans, no crossing triangles.
	const McpSpatial::FTopology Topology = McpSpatial::Analyze(Mesh, 1e-6 * FMath::Max(Diagonal, 1e-9), true, Stop);
	if (Stopped()) return nullptr;
	Judge(TEXT("manifold"), Topology.BoundaryEdges == 0, FString::Printf(TEXT("%d open edges in %d holes"), Topology.BoundaryEdges, Topology.BoundaryLoops));
	Judge(TEXT("manifold"), Topology.NonManifoldEdges == 0, FString::Printf(TEXT("%d edges shared by three or more faces (two parts, or two holes, that touch along a line and no more: let them overlap or leave a gap)"), Topology.NonManifoldEdges));
	Judge(TEXT("manifold"), Topology.InconsistentEdges == 0, FString::Printf(TEXT("%d edges between faces turned opposite ways"), Topology.InconsistentEdges));
	Judge(TEXT("manifold"), Topology.NonManifoldVertices == 0, FString::Printf(TEXT("%d vertices where separate fans touch"), Topology.NonManifoldVertices));
	Judge(TEXT("manifold"), Topology.SelfIntersections == 0, FString::Printf(TEXT("%d crossing triangle pairs"), Topology.SelfIntersections));
	Judge(TEXT("manifold"), Topology.DegenerateTriangles == 0 && Topology.DuplicateTriangles == 0,
		FString::Printf(TEXT("%d degenerate and %d repeated triangles"), Topology.DegenerateTriangles, Topology.DuplicateTriangles));
	Judge(TEXT("manifold"), !Topology.bClosed || Topology.Volume > 0.0, TEXT("the closed surface faces inward (negative volume)"));
	TSharedPtr<FJsonObject> Topo = MakeShared<FJsonObject>();
	Topo->SetNumberField(TEXT("triangles"), Topology.Triangles);
	Topo->SetNumberField(TEXT("boundaryEdges"), Topology.BoundaryEdges);
	Topo->SetNumberField(TEXT("nonManifoldEdges"), Topology.NonManifoldEdges);
	Topo->SetNumberField(TEXT("inconsistentEdges"), Topology.InconsistentEdges);
	Topo->SetNumberField(TEXT("nonManifoldVertices"), Topology.NonManifoldVertices);
	Topo->SetNumberField(TEXT("selfIntersections"), Topology.SelfIntersections);
	Topo->SetNumberField(TEXT("shells"), Topology.Components);
	Topo->SetNumberField(TEXT("genus"), Topology.Genus);
	Topo->SetNumberField(TEXT("volume"), Topology.Volume);
	Topo->SetNumberField(TEXT("area"), Topology.Area);
	Topo->SetBoolField(TEXT("manifold"), Topology.bManifold);
	Out->SetObjectField(TEXT("topology"), Topo);

	TArray<FVector3d> Points, Normals;
	SampleSurface(Mesh, FMath::Clamp(Options.SurfaceSamples, 16, 200000), Points, Normals);
	if (Stopped()) return nullptr;

	// program: the surface lies on the program's surface, and the mesh is solid exactly where the program is.
	double Tolerance = Options.Tolerance;
	if (Program && Instances.Num() > 0)
	{
		double Chord = 0.0;
		for (const FInstance& I : Instances) Chord = FMath::Max(Chord, I.ChordError);
		// As far as was asked: the cleanup of slivers moves a corner by up to half the program's tolerance, more than the chord
		// error of a program of small bevels, and the proof failed on it.
		if (Tolerance < 0.0) Tolerance = FMath::Max(Chord, Program->Tolerance) + 1e-4 * Diagonal + 1e-4;
		double Worst = 0.0;
		FVector3d WorstAt = FVector3d::ZeroVector;
		int32 Off = 0;
		TArray<double> Field;
		Field.SetNum(Points.Num());
		ParallelFor(Points.Num(), [&](int32 I) { Field[I] = Stopped() ? 0.0 : ProgramDistance(*Program, Instances, Points[I]); }, McpCharLoops::Flags());
		if (Stopped()) return nullptr;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const double D = FMath::Abs(Field[I]);
			if (D > Worst)
			{
				Worst = D;
				WorstAt = Points[I];
			}
			if (D > Tolerance && Off++ < 8) Judge(TEXT("program_surface"), false, FString::Printf(TEXT("surface at %s lies %.3f cm off the program's surface"), *AuditAt(Points[I]), D));
		}
		Judge(TEXT("program_surface"), Off == 0, FString::Printf(TEXT("%d of %d surface samples lie farther than %.3f cm from the program's surface"), Off, Points.Num(), Tolerance));
		Out->SetNumberField(TEXT("surfaceMaxDeviation"), Worst);
		Out->SetArrayField(TEXT("surfaceWorstAt"), AuditVec(WorstAt));

		// Solid: points spread over the bounds of the mesh and of every part.
		FBox3d Space = Box;
		for (const FInstance& I : Instances) I.AddBounds(Space);
		Space = Space.ExpandBy(0.02 * Space.GetSize().Size() + 1e-3);
		if (Stopped()) return nullptr;
		McpSpatial::FWindingNumber Winding;
		Winding.Build(Mesh.Positions, Mesh.Indices, 2.0, 2, Stop);
		if (Stopped()) return nullptr;
		const int32 N = FMath::Clamp(Options.VolumeSamples, 100, 1000000);
		TArray<FVector3d> Probe;
		Probe.SetNum(N);
		FRandomStream Random(0x534F4C44);
		const FVector3d Size = Space.GetSize();
		for (FVector3d& P : Probe) P = Space.Min + FVector3d(Random.GetFraction() * Size.X, Random.GetFraction() * Size.Y, Random.GetFraction() * Size.Z);
		TArray<double> W, F;
		W.SetNum(N);
		F.SetNum(N);
		// The winding numbers a batch of 65536 probes at a time, the flag read before each batch.
		for (int32 First = 0; First < N; First += 65536)
		{
			if (Stopped()) return nullptr;
			const int32 Count = FMath::Min(65536, N - First);
			Winding.QueryMany(TArrayView<const FVector3d>(Probe).Slice(First, Count), TArrayView<double>(W).Slice(First, Count));
		}
		if (Stopped()) return nullptr;
		ParallelFor(N, [&](int32 I) { F[I] = Stopped() ? 0.0 : ProgramDistance(*Program, Instances, Probe[I]); }, McpCharLoops::Flags());
		if (Stopped()) return nullptr;
		int32 Mismatch = 0, Proven = 0, InsideMesh = 0, InsideProgram = 0;
		for (int32 I = 0; I < N; ++I)
		{
			const bool bMesh = W[I] >= 0.5, bProg = F[I] < 0.0;
			InsideMesh += bMesh;
			InsideProgram += bProg;
			if (bMesh == bProg) continue;
			++Mismatch;
			if (FMath::Abs(F[I]) > Tolerance)
			{
				if (Proven++ < 8)
				{
					Judge(TEXT("program_solid"), false, FString::Printf(TEXT("%s is %s the mesh but %.3f cm %s the program's solid"), *AuditAt(Probe[I]), bMesh ? TEXT("inside") : TEXT("outside"),
						FMath::Abs(F[I]), bProg ? TEXT("inside") : TEXT("outside")));
				}
			}
		}
		Judge(TEXT("program_solid"), Proven == 0, FString::Printf(TEXT("%d of %d probes are solid in one and empty in the other, farther than the tolerance from the surface"), Proven, N));
		const double BoxVolume = Size.X * Size.Y * Size.Z;
		const double P = double(Mismatch) / N;
		Out->SetNumberField(TEXT("symmetricDifferenceVolume"), P * BoxVolume);
		Out->SetNumberField(TEXT("symmetricDifferenceError"), 1.96 * FMath::Sqrt(FMath::Max(P * (1.0 - P), 1.0 / N) / N) * BoxVolume);
		Out->SetNumberField(TEXT("programVolume"), double(InsideProgram) / N * BoxVolume);
		Out->SetNumberField(TEXT("meshVolumeSampled"), double(InsideMesh) / N * BoxVolume);
		Out->SetNumberField(TEXT("tolerance"), Tolerance);
		Out->SetNumberField(TEXT("chordError"), Chord);
	}
	if (Stopped()) return nullptr;
	// hard_edges: each wedge of faces between hard edges shares one normal, and adjacent wedges differ.
	TArray<int32> Faces;
	AuditHardEdges(Mesh, Options, Judge, Out, Faces);
	if (Stopped()) return nullptr;
	// slivers: what a boolean leaves along its seams, not the narrow strips the parts have of their own.
	AuditSlivers(Mesh, Program ? SliverWidthOf(*Program, Instances, Diagonal, Options.MinAngleDeg) : 1e-3 * FMath::Max(Diagonal, 1e-6), Faces, Options, Judge, Out);
	// thickness: from each sample straight into the solid, the far side must be at least MinThickness away.
	if (Stopped() || (Options.MinThickness > 0.0 && !AuditThickness(Mesh, Points, Normals, Diagonal, Options, Judge, Out, Stop))) return nullptr;

	Judge.WriteInto(Out, {TEXT("manifold"), TEXT("program_surface"), TEXT("program_solid"), TEXT("hard_edges"), TEXT("normals_outward"), TEXT("slivers"), TEXT("thickness")});
	Out->SetStringField(TEXT("verdict"), Judge.Failed() == 0 ? TEXT("pass") : TEXT("fail"));
	Out->SetNumberField(TEXT("triangles"), Mesh.NumTriangles());
	Out->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	// A verdict only for an audit that ran to its end.
	return Stopped() ? nullptr : Out;
}
} // namespace McpHardSurface
