// Copyright (c) 2025 EngineWire Contributors

#include "HardSurface/McpHardSurface.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "McpCharWork.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHardSurfaceTest, "EngineWire.Character.HardSurface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpHardSurface::FCage HsCube(double Sharpness)
{
	McpHardSurface::FCage Cage;
	for (int32 I = 0; I < 8; ++I) Cage.Vertices.Add(FVector3d((I & 1) ? 1 : -1, (I & 2) ? 1 : -1, (I & 4) ? 1 : -1));
	// Counter-clockwise from outside.
	Cage.Faces = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
	if (Sharpness > 0.0)
	{
		for (const TArray<int32>& Face : Cage.Faces)
		{
			for (int32 I = 0; I < 4; ++I)
			{
				const int32 A = Face[I], B = Face[(I + 1) % 4];
				Cage.EdgeSharpness.Add(A < B ? TPair<int32, int32>(A, B) : TPair<int32, int32>(B, A), Sharpness);
			}
		}
	}
	return Cage;
}

double HsVolume(const McpSpatial::FMesh& Mesh)
{
	double V = 0.0;
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		V += (Mesh.Positions[Mesh.Indices[3 * T]] | (Mesh.Positions[Mesh.Indices[3 * T + 1]] ^ Mesh.Positions[Mesh.Indices[3 * T + 2]])) / 6.0;
	}
	return V;
}
} // namespace

bool FMcpHardSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace McpHardSurface;
	FString Problem;
	TestTrue(TEXT("the cube cage is closed and oriented"), CheckCage(HsCube(0.0), Problem));
	McpHardSurface::FCage Open = HsCube(0.0);
	Open.Faces.Pop();
	TestFalse(TEXT("a cage with a face missing is refused"), CheckCage(Open, Problem));

	// Infinitely sharp creases on every edge keep the cube exactly.
	const McpSpatial::FMesh Sharp = SubdivideCage(HsCube(1e9), 3);
	TestTrue(TEXT("a fully creased cube keeps its volume"), FMath::IsNearlyEqual(HsVolume(Sharp), 8.0, 1e-9));
	// Smooth refinement shrinks the cube inside itself, stays closed and symmetric.
	const McpSpatial::FMesh Smooth = SubdivideCage(HsCube(0.0), 3);
	// Known answer: three smooth levels of the 2 cm cube, each quad fanned from its first corner, enclose 2.66462478968
	// (an independent Catmull-Clark in Python gives 3.3333, 2.8009, 2.6646 for one, two and three levels).
	FCage Three = HsCube(0.0);
	for (int32 L = 0; L < 3; ++L) Three = CatmullClarkStep(Three);
	double FanVolume = 0.0;
	for (const TArray<int32>& Face : Three.Faces)
	{
		for (int32 I = 1; I + 1 < Face.Num(); ++I)
		{
			FanVolume += (Three.Vertices[Face[0]] | (Three.Vertices[Face[I]] ^ Three.Vertices[Face[I + 1]])) / 6.0;
		}
	}
	TestTrue(TEXT("three smooth levels match the reference volume"), FMath::IsNearlyEqual(FanVolume, 2.6646247896794604, 1e-9));
	const double SmoothVolume = HsVolume(Smooth);
	TestTrue(TEXT("a smooth cube shrinks inside its cage"), SmoothVolume > 2.5 && SmoothVolume < 2.8);
	const McpSpatial::FTopology SmoothTopology = McpSpatial::Analyze(Smooth, 1e-9, true);
	TestTrue(TEXT("the smooth cube is a closed manifold"), SmoothTopology.bManifold && SmoothTopology.SelfIntersections == 0);
	TestEqual(TEXT("three levels make 6 * 4^3 quads"), Smooth.NumTriangles(), 2 * 6 * 64);
	// Sharpness one: the first level takes the crease rules, the second the smooth ones (DeRose 1998).
	const FCage OneLevelSharp = CatmullClarkStep(HsCube(1e9));
	const FCage OneLevelS1 = CatmullClarkStep(HsCube(1.0));
	bool bSame = true;
	for (int32 I = 0; I < OneLevelSharp.Vertices.Num(); ++I) bSame &= FVector3d::DistSquared(OneLevelSharp.Vertices[I], OneLevelS1.Vertices[I]) < 1e-20;
	TestTrue(TEXT("sharpness 1 refines like a crease once"), bSame);
	TestEqual(TEXT("and leaves no sharpness after"), OneLevelS1.EdgeSharpness.Num(), 0);
	// Sharpness one half: an edge point lies half way between the smooth and the crease rule.
	const FCage OneLevelSmooth = CatmullClarkStep(HsCube(0.0));
	const FCage OneLevelHalf = CatmullClarkStep(HsCube(0.5));
	const int32 FirstEdgePoint = 8;
	TestTrue(TEXT("sharpness 0.5 blends the edge rules evenly"),
		FVector3d::DistSquared(OneLevelHalf.Vertices[FirstEdgePoint], (OneLevelSmooth.Vertices[FirstEdgePoint] + OneLevelSharp.Vertices[FirstEdgePoint]) * 0.5) < 1e-20);

	// Exact distances.
	FPart Box;
	Box.Shape = EShape::Box;
	Box.Size = FVector3d(2.0);
	FInstance None;
	TestTrue(TEXT("box distance outside a face"), FMath::IsNearlyEqual(PrimitiveDistance(Box, None, FVector3d(3, 0, 0)), 2.0, 1e-12));
	TestTrue(TEXT("box distance past a corner"), FMath::IsNearlyEqual(PrimitiveDistance(Box, None, FVector3d(2, 2, 2)), FMath::Sqrt(3.0), 1e-12));
	TestTrue(TEXT("box distance inside"), FMath::IsNearlyEqual(PrimitiveDistance(Box, None, FVector3d(0.5, 0, 0)), -0.5, 1e-12));
	FPart Prism;
	Prism.Shape = EShape::Prism;
	Prism.Profile = {FVector2d(-1, -1), FVector2d(1, -1), FVector2d(1, 1), FVector2d(-1, 1)};
	Prism.Height = 2.0;
	bool bPrismIsBox = true;
	for (const FVector3d& P : {FVector3d(3, 0, 0), FVector3d(2, 2, 2), FVector3d(0.5, 0.2, -0.1), FVector3d(0, 0, 5)})
	{
		bPrismIsBox &= FMath::IsNearlyEqual(PrimitiveDistance(Prism, None, P), PrimitiveDistance(Box, None, P), 1e-9);
	}
	TestTrue(TEXT("a square prism is the box"), bPrismIsBox);

	// Tessellation within its tolerance.
	double Chord = 0.0;
	const McpSpatial::FMesh Cylinder = MakeCylinder(20.0, 50.0, 0.05, 30.0, Chord);
	TestTrue(TEXT("cylinder chord error within tolerance"), Chord <= 0.05 + 1e-9);
	TestEqual(TEXT("a thin rod gets as many sides as let it shade round"), RoundSides(2.0, 0.3, 30.0), 13);
	TestEqual(TEXT("and a wide one what its tolerance asks for"), RoundSides(20.0, 0.05, 30.0), SegmentsFor(20.0, 0.05));
	for (const EShape Round : {EShape::Cylinder, EShape::Sphere, EShape::Capsule})
	{
		FPart Thin;
		Thin.Shape = Round;
		Thin.Radius = 2.0;
		Thin.Height = 30.0;
		double Off = 0.0;
		const McpSpatial::FMesh Made = Round == EShape::Cylinder ? MakeCylinder(2.0, 30.0, 0.3, 30.0, Off) : Round == EShape::Sphere ? MakeSphere(2.0, 0.3, 30.0, Off) : MakeCapsule(2.0, 30.0, 0.3, 30.0, Off);
		TestEqual(TEXT("the budget counts what is built"), PartTriangles(Thin, 0.3, 30.0), static_cast<int64>(Made.NumTriangles()));
	}
	const McpSpatial::FTopology CylinderTopology = McpSpatial::Analyze(Cylinder, 1e-9, true);
	TestTrue(TEXT("the cylinder is a closed manifold"), CylinderTopology.bManifold);
	double BevelChord = 0.0;
	const McpSpatial::FMesh Rounded = MakeBox(FVector3d(100, 60, 40), 8.0, 0.05, BevelChord);
	TestTrue(TEXT("the rounded box is a closed manifold"), McpSpatial::Analyze(Rounded, 1e-9, true).bManifold);
	TestTrue(TEXT("rounded box chord error near tolerance"), BevelChord < 0.1);

	// A block with a hole drilled through, through Manifold, then audited against its program.
	TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Parts;
	TSharedPtr<FJsonObject> Block = MakeShared<FJsonObject>();
	Block->SetStringField(TEXT("shape"), TEXT("box"));
	TSharedPtr<FJsonObject> Size = MakeShared<FJsonObject>();
	Size->SetNumberField(TEXT("x"), 100);
	Size->SetNumberField(TEXT("y"), 100);
	Size->SetNumberField(TEXT("z"), 100);
	Block->SetObjectField(TEXT("size"), Size);
	Block->SetNumberField(TEXT("bevel"), 5.0);
	Parts.Add(MakeShared<FJsonValueObject>(Block));
	TSharedPtr<FJsonObject> Hole = MakeShared<FJsonObject>();
	Hole->SetStringField(TEXT("shape"), TEXT("cylinder"));
	Hole->SetStringField(TEXT("op"), TEXT("subtract"));
	Hole->SetNumberField(TEXT("radius"), 20.0);
	Hole->SetNumberField(TEXT("height"), 140.0);
	Parts.Add(MakeShared<FJsonValueObject>(Hole));
	Json->SetArrayField(TEXT("parts"), Parts);
	FProgram Program;
	FString Why, Code;
	TestTrue(TEXT("the program parses"), ParseProgram(Json, Program, Why, Code));
	TArray<FInstance> Instances;
	TArray<int64> Admitted;
	auto Admit = [&Admitted](int64 Triangles, FString&, FString&) { Admitted.Add(Triangles); return true; };
	TestTrue(TEXT("the program expands"), Expand(Program, Instances, Why, Code, nullptr, Admit));
	TestEqual(TEXT("a program with no repair is admitted once, as expanded"), Admitted.Num(), 1);
	McpSpatial::FMesh Built;
	TSharedPtr<FJsonObject> Stats;
	TestTrue(TEXT("the chain evaluates through Manifold"), Evaluate(Program, Instances, false, Built, Stats, Why, Code));
	FAuditOptions Options;
	Options.VolumeSamples = 20000;
	Options.MinThickness = 10.0;
	const TSharedPtr<FJsonObject> Proof = Audit(Built, &Program, Instances, Options);
	TestEqual(TEXT("the drilled block passes its audit"), Proof->GetStringField(TEXT("verdict")), FString(TEXT("pass")));
	// Audited against the block alone, the hole is solid the program does not have.
	FProgram Solid = Program;
	Solid.Parts.SetNum(1);
	TArray<FInstance> SolidInstances;
	Expand(Solid, SolidInstances, Why, Code, nullptr, Admit);
	const TSharedPtr<FJsonObject> Wrong = Audit(Built, &Solid, SolidInstances, Options);
	TestEqual(TEXT("the drilled block fails against an undrilled program"), Wrong->GetStringField(TEXT("verdict")), FString(TEXT("fail")));
	TestTrue(TEXT("and the solid rule names it"), Wrong->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("program_solid"))->GetNumberField(TEXT("failed")) > 0);
	TestTrue(TEXT("in words too, with its tally"), FMcpRuleJudge::InWords(Wrong->GetArrayField(TEXT("violations"))).Contains(TEXT("probes are solid in one and empty in the other")));
	// A profile of 12 sides turns exactly the default hard angle at each: rounding made one or two of its edges hard, and the
	// proof of the asset, whose corners are stored as floats, failed on it.
	{
		FProgram Rod;
		Rod.Tolerance = 0.45;
		FPart& Side = Rod.Parts.AddDefaulted_GetRef();
		Side.Shape = EShape::Prism;
		for (int32 I = 0; I < 12; ++I) Side.Profile.Add(FVector2d(13.0 * FMath::Cos(I * UE_DOUBLE_PI / 6.0), 13.0 * FMath::Sin(I * UE_DOUBLE_PI / 6.0)));
		Side.Height = 40.0;
		Side.Placement = FTransform(FRotator(17.0, 31.0, 0.0), FVector(120.3, -47.7, 239.5));
		TArray<FInstance> Rods;
		McpSpatial::FMesh Stored;
		TestTrue(TEXT("a rod of 12 sides is built"), Expand(Rod, Rods, Why, Code, nullptr, Admit) && Evaluate(Rod, Rods, false, Stored, Stats, Why, Code));
		for (FVector3d& V : Stored.Positions) V = FVector3d(FVector3f(V));
		const TSharedPtr<FJsonObject> Round = Audit(Stored, &Rod, Rods, FAuditOptions());
		TestEqual(TEXT("round all the way"), FMcpRuleJudge::InWords(Round->GetArrayField(TEXT("violations"))), FString());
		TestTrue(TEXT("its surface judged at the tolerance asked for"), Round->GetNumberField(TEXT("tolerance")) >= Rod.Tolerance);
	}
	// A slab four metres long with a bevel of half a centimetre: the bevel's strips are narrower than a thousandth of its size,
	// and they were counted as slivers though the program asks for them.
	{
		FProgram Slab;
		Slab.Tolerance = 0.3;
		FPart& Plate = Slab.Parts.AddDefaulted_GetRef();
		Plate.Size = FVector3d(400.0, 200.0, 2.0);
		Plate.Bevel = 0.5;
		TArray<FInstance> Slabs;
		McpSpatial::FMesh Flat;
		TestTrue(TEXT("a slab is built"), Expand(Slab, Slabs, Why, Code, nullptr, Admit) && Evaluate(Slab, Slabs, false, Flat, Stats, Why, Code));
		const TSharedPtr<FJsonObject> Sound = Audit(Flat, &Slab, Slabs, FAuditOptions());
		TestEqual(TEXT("its bevel is no sliver"), FMcpRuleJudge::InWords(Sound->GetArrayField(TEXT("violations"))), FString());
		TestEqual(TEXT("and the cleanup leaves it whole"), Flat.NumTriangles(), Slabs[0].Local->NumTriangles());
	}
	// Walls thinner than asked fail thickness.
	Options.MinThickness = 40.0;
	const TSharedPtr<FJsonObject> Thin = Audit(Built, &Program, Instances, Options);
	TestTrue(TEXT("a 30 cm wall fails a 40 cm minimum"), Thin->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("thickness"))->GetNumberField(TEXT("failed")) > 0);
	// A mesh part with its top open (10 triangles, a hole of 4 edges) in three copies: the memory is asked for at what the
	// hole filling can give before the repair (3 x (10 + 4)), then as repaired (3 x 12), and the repaired copies expand.
	const McpHardSurface::FCage Cube = HsCube(0.0);
	McpSpatial::FMesh OpenBox;
	for (const FVector3d& V : Cube.Vertices) OpenBox.Positions.Add(V * 50.0);
	for (int32 F = 0; F < Cube.Faces.Num(); ++F)
	{
		if (F == 1) continue; // the top
		const TArray<int32>& Q = Cube.Faces[F];
		OpenBox.Indices.Append({Q[0], Q[1], Q[2], Q[0], Q[2], Q[3]});
	}
	FProgram Opened;
	FPart& Lid = Opened.Parts.AddDefaulted_GetRef();
	Lid.Name = TEXT("open_box");
	Lid.Shape = EShape::Mesh;
	Lid.MeshData = MakeShared<McpSpatial::FMesh, ESPMode::ThreadSafe>(OpenBox);
	Lid.Count = 3;
	Lid.Step = FVector3d(300.0, 0.0, 0.0);
	Admitted.Reset();
	TArray<FInstance> OpenedInstances;
	TestTrue(TEXT("the open mesh part is repaired and expands"), Expand(Opened, OpenedInstances, Why, Code, nullptr, Admit));
	TestTrue(TEXT("asked before the repair, after it and as expanded"), Admitted == TArray<int64>({42, 36, 36}));
	TestEqual(TEXT("each copy is the closed box"), OpenedInstances.Num() == 3 ? OpenedInstances[0].Local->NumTriangles() : 0, 12);
	auto Refuse = [](int64 Triangles, FString& OutWhy, FString& OutCode)
	{
		OutWhy = TEXT("busy");
		OutCode = TEXT("MEMORY_BUSY");
		return Triangles <= 36;
	};
	TestFalse(TEXT("a refusal before the repair stops the expansion"), Expand(Opened, OpenedInstances, Why, Code, nullptr, Refuse));
	TestEqual(TEXT("with the refusal's code"), Code, FString(TEXT("MEMORY_BUSY")));

	// The memory the compiles share (the proof's part is asked for before the write and again as stored): a part grows
	// only within what the other runs leave, is kept as it was when refused, and is lowered always. On a share of its
	// own, of 10000 bytes, which no compile running in the editor meanwhile touches.
	{
		McpCharWork::FShare Share;
		Share.Capacity = 10000;
		const McpCharWork::FHoldRef Other = MakeShared<McpCharWork::FHold, ESPMode::ThreadSafe>();
		const McpCharWork::FHoldRef Mine = MakeShared<McpCharWork::FHold, ESPMode::ThreadSafe>();
		Other->Share = &Share;
		Mine->Share = &Share;
		TestTrue(TEXT("another run takes all but 1000 bytes"), McpCharWork::Need(Other, 9000, TEXT("Another compile"), Why, Code));
		TestTrue(TEXT("a part that fits beside it exactly"), McpCharWork::Need(Mine, 1000, TEXT("This compile's proof"), Why, Code) && Share.Held == 10000);
		Code.Reset();
		TestFalse(TEXT("a part raised past what the other leaves"), McpCharWork::Need(Mine, 1001, TEXT("This compile's proof"), Why, Code));
		TestEqual(TEXT("is refused as busy"), Code, FString(TEXT("MEMORY_BUSY")));
		TestTrue(TEXT("saying nothing was written"), Why.EndsWith(TEXT(" Nothing was written.")));
		TestEqual(TEXT("and keeps the part it had"), Mine->Bytes, int64(1000));
		TestEqual(TEXT("and the share holds what it held"), Share.Held, int64(10000));
		TestTrue(TEXT("a part is lowered always"), McpCharWork::Need(Mine, 10, TEXT("This compile's proof"), Why, Code) && Mine->Bytes == 10 && Share.Held == 9010);
		TestTrue(TEXT("a run alone always fits"), McpCharWork::Need(Other, 0, TEXT("Another compile"), Why, Code) && McpCharWork::Need(Mine, 20000, TEXT("This compile's proof"), Why, Code));
		TestTrue(TEXT("and gives it all back"), McpCharWork::Need(Mine, 0, TEXT("This compile's proof"), Why, Code) && Share.Held == 0);
	}
	return true;
}
#endif
