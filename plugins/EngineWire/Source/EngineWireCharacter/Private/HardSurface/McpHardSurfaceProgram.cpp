// Copyright (c) 2025 EngineWire Contributors
// The hard-surface program expanded into placed copies with their meshes, and its exact signed distance.

#include "HardSurface/McpHardSurface.h"
#include "HardSurface/Shapes/McpHsShapes.h"

#include "Algo/Reverse.h"
#include "Dom/JsonObject.h"

namespace McpHardSurface
{
namespace
{

// Quilez's exact 2D polygon distance (negative inside), by the crossing rule for the sign.
double PolygonDistance(const TArray<FVector2d>& Poly, const FVector2d& P)
{
	double D = TNumericLimits<double>::Max();
	double Sign = 1.0;
	for (int32 I = 0, J = Poly.Num() - 1; I < Poly.Num(); J = I++)
	{
		const FVector2d E = Poly[J] - Poly[I];
		const FVector2d W = P - Poly[I];
		const double Len2 = E.SizeSquared();
		const FVector2d B = W - E * FMath::Clamp(Len2 > 0.0 ? (W | E) / Len2 : 0.0, 0.0, 1.0);
		D = FMath::Min(D, B.SizeSquared());
		const bool C1 = P.Y >= Poly[I].Y, C2 = P.Y < Poly[J].Y, C3 = E.X * W.Y > E.Y * W.X;
		if ((C1 && C2 && C3) || (!C1 && !C2 && !C3)) Sign = -Sign;
	}
	return Sign * FMath::Sqrt(D);
}

// A distance in the plane and along the axis combined into an extrusion's distance.
double Extrude(double Planar, double Axial)
{
	const double OX = FMath::Max(Planar, 0.0), OY = FMath::Max(Axial, 0.0);
	return FMath::Min(FMath::Max(Planar, Axial), 0.0) + FMath::Sqrt(OX * OX + OY * OY);
}

TSharedPtr<McpSpatial::FWindingNumber, ESPMode::ThreadSafe> SurfaceOf(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop)
{
	TSharedPtr<McpSpatial::FWindingNumber, ESPMode::ThreadSafe> Out = MakeShared<McpSpatial::FWindingNumber, ESPMode::ThreadSafe>();
	Out->Build(Mesh.Positions, Mesh.Indices, 2.0, 2, Stop);
	return Out;
}
} // namespace

bool Expand(const FProgram& Program, TArray<FInstance>& Out, FString& OutError, FString& OutCode, const std::atomic<bool>* Stop, TFunctionRef<bool(int64 Triangles, FString& OutError, FString& OutCode)> Admit)
{
	Out.Reset();
	int64 Handed = 0;
	// What the parts after each one hand the booleans, as admitted before the program was expanded.
	TArray<int64> Rest;
	Rest.SetNumZeroed(Program.Parts.Num() + 1);
	for (int32 I = Program.Parts.Num() - 1; I >= 0; --I)
	{
		const FPart& Part = Program.Parts[I];
		Rest[I] = Rest[I + 1] + int64(Part.Count) * Part.RadialCount * PartTriangles(Part, Program.Tolerance, Program.HardAngleDeg);
	}
	// More than MaxProgramTriangles handed to the booleans by the parts up to one (its mesh parts as repaired): refused.
	auto OverBudget = [&OutError, &OutCode](int64 Count, const FPart& Part)
	{
		if (Count <= MaxProgramTriangles) return false;
		OutError = FString::Printf(TEXT("The program hands the booleans %lld triangles by %s, its mesh parts as repaired; at most %lld a program, which the booleans hold at once: raise tolerance, lower a cage's levels, or repeat fewer parts. Nothing was built."),
			Count, *Part.Name, MaxProgramTriangles);
		OutCode = TEXT("BUDGET_EXCEEDED");
		return true;
	};
	for (int32 PartIndex = 0; PartIndex < Program.Parts.Num(); ++PartIndex)
	{
		if (Stop && Stop->load(std::memory_order_relaxed))
		{
			OutError = TEXT("the program was cancelled before its parts were tessellated");
			OutCode = TEXT("CANCELLED");
			return false;
		}
		const FPart& Part = Program.Parts[PartIndex];
		McpSpatial::FMesh Local;
		double Chord = 0.0;
		TSharedPtr<McpSpatial::FWindingNumber, ESPMode::ThreadSafe> Surface;
		switch (Part.Shape)
		{
		case EShape::Box: Local = MakeBox(Part.Size, Part.Bevel, Program.Tolerance, Chord); break;
		case EShape::Cylinder: Local = MakeCylinder(Part.Radius, Part.Height, Program.Tolerance, Program.HardAngleDeg, Chord); break;
		case EShape::Sphere: Local = MakeSphere(Part.Radius, Program.Tolerance, Program.HardAngleDeg, Chord); break;
		case EShape::Capsule: Local = MakeCapsule(Part.Radius, Part.Height, Program.Tolerance, Program.HardAngleDeg, Chord); break;
		case EShape::Prism:
		case EShape::Lathe:
		case EShape::Tube:
		{
			FString Why;
			Local = MakeSwept(Part, Program.Tolerance, Program.HardAngleDeg, Why);
			if (Local.NumTriangles() == 0)
			{
				OutError = FString::Printf(TEXT("%s: %s"), *Part.Name, *Why);
				OutCode = TEXT("INVALID_PROFILE");
				return false;
			}
			if (Part.Shape != EShape::Prism || Part.CornerRadius > 0.0 || Part.Bevel > 0.0) Surface = SurfaceOf(Local, Stop);
			break;
		}
		case EShape::Cage:
		{
			FCage Cage;
			Cage.Vertices = Part.CageVertices;
			Cage.Faces = Part.CageFaces;
			for (const FCrease& C : Part.Creases)
			{
				if (!Cage.Vertices.IsValidIndex(C.A) || !Cage.Vertices.IsValidIndex(C.B))
				{
					OutError = FString::Printf(TEXT("%s: crease %d-%d names a vertex the cage does not have"), *Part.Name, C.A, C.B);
					OutCode = TEXT("INVALID_CAGE");
					return false;
				}
				Cage.EdgeSharpness.Add(C.A < C.B ? TPair<int32, int32>(C.A, C.B) : TPair<int32, int32>(C.B, C.A), C.Sharpness >= 10.0 ? 1e9 : FMath::Max(0.0, C.Sharpness));
			}
			for (const TPair<int32, double>& C : Part.Corners) Cage.VertexSharpness.Add(C.Key, C.Value >= 10.0 ? 1e9 : FMath::Max(0.0, C.Value));
			FString Problem;
			if (!CheckCage(Cage, Problem))
			{
				OutError = FString::Printf(TEXT("%s: the cage is not a closed oriented surface: %s"), *Part.Name, *Problem);
				OutCode = TEXT("INVALID_CAGE");
				return false;
			}
			// Every face running the other way round is the same solid seen from inside: the booleans left walls in it, and its
			// proof failed without a word on the cage.
			double Volume6 = 0.0;
			for (const TArray<int32>& Face : Cage.Faces)
			{
				for (int32 K = 1; K + 1 < Face.Num(); ++K) Volume6 += Cage.Vertices[Face[0]] | (Cage.Vertices[Face[K]] ^ Cage.Vertices[Face[K + 1]]);
			}
			if (Volume6 < 0.0)
			{
				for (TArray<int32>& Face : Cage.Faces) Algo::Reverse(Face);
			}
			Local = SubdivideCage(Cage, Part.Levels);
			Surface = SurfaceOf(Local, Stop);
			break;
		}
		case EShape::Mesh:
		{
			// Read on the game thread before the work began (ReadMeshParts): no object is touched here.
			if (!Part.MeshData.IsValid())
			{
				OutError = FString::Printf(TEXT("%s: %s was not read"), *Part.Name, *Part.MeshPath);
				OutCode = TEXT("OPERAND_UNREADABLE");
				return false;
			}
			Local = *Part.MeshData;
			const McpSpatial::FResult Valid = McpSpatial::Validate(Local);
			if (!Valid.bOk || Valid.Volume <= 0.0)
			{
				// The exact repair fills a hole of k edges with k - 2 triangles over its own corners: the memory of the
				// repaired copies is asked for at that bound before it runs, then for the count it gave (Admit below).
				// A check that did not finish (stopped, out of memory, a mesh it cannot read) counts no edges: it ends the
				// part here instead of admitting and repairing on a count of 0.
				const McpSpatial::FTopology Checked = McpSpatial::Analyze(Local, 0.0, false, Stop);
				if (!Checked.ErrorCode.IsEmpty())
				{
					OutError = FString::Printf(TEXT("%s (%s) could not be checked for its repair: %s"), *Part.Name, *Part.MeshPath, *Checked.Error);
					OutCode = Checked.ErrorCode == TEXT("INVALID_ARGUMENT") ? FString(TEXT("OPERAND_UNREADABLE")) : Checked.ErrorCode;
					return false;
				}
				const int64 Open = Checked.BoundaryEdges;
				if (!Admit(Handed + int64(Part.Count) * Part.RadialCount * (Local.NumTriangles() + Open) + Rest[PartIndex + 1], OutError, OutCode)) return false;
				McpSpatial::FRepairOptions Options;
				Options.Mode = McpSpatial::ERepairMode::Exact;
				Options.SolidifyThickness = 0.0;
				// What the program can still take of this part's copies bounds the repair's union of shells that pass
				// through each other, before the union runs and before its result is measured.
				Options.MaxOutputTriangles = int32(FMath::Clamp<int64>((MaxProgramTriangles - Handed) / (int64(Part.Count) * Part.RadialCount), 1, MAX_int32));
				McpSpatial::FMesh Repaired;
				McpSpatial::FRepairReport Report;
				if (!McpSpatial::Repair(Local, Options, Repaired, Report))
				{
					const bool bLarge = Report.ErrorCode == TEXT("RESULT_TOO_LARGE");
					OutError = bLarge ? FString::Printf(TEXT("%s (%s) is not a closed manifold, and its exact repair would hand the booleans more than the program can take (at most %lld triangles a program): %s. Nothing was built."),
						*Part.Name, *Part.MeshPath, MaxProgramTriangles, *Report.Error)
						: FString::Printf(TEXT("%s (%s) is not a closed manifold and the exact repair could not close it: %s"), *Part.Name, *Part.MeshPath, *Report.Error);
					OutCode = bLarge ? TEXT("BUDGET_EXCEEDED") : TEXT("NOT_REPAIRABLE_EXACTLY");
					return false;
				}
				Local = MoveTemp(Repaired);
				// The copies as the repair left them (closing shells that pass through each other unions them, which can add
				// more than the holes' bound): checked and asked for before anything more is built for them.
				const int64 AsRepaired = Handed + int64(Part.Count) * Part.RadialCount * Local.NumTriangles();
				if (OverBudget(AsRepaired, Part) || !Admit(AsRepaired + Rest[PartIndex + 1], OutError, OutCode)) return false;
			}
			// Keep only the positions: the program gives every part the same corner layout.
			McpSpatial::FMesh Bare;
			Bare.Positions = Local.Positions;
			Bare.Indices = Local.Indices;
			Local = MoveTemp(Bare);
			FillCornerProps(Local);
			Surface = SurfaceOf(Local, Stop);
			break;
		}
		}
		Local.TriGroups.Init(Part.Material, Local.NumTriangles());
		// The budget once more on what the booleans are handed.
		Handed += int64(Part.Count) * Part.RadialCount * Local.NumTriangles();
		if (OverBudget(Handed, Part)) return false;
		if (Stop && Stop->load(std::memory_order_relaxed))
		{
			OutError = TEXT("the program was cancelled before its parts were tessellated");
			OutCode = TEXT("CANCELLED");
			return false;
		}
		// Tessellated once: every copy shares it and says only where it goes (the booleans place it as they read it).
		const TSharedPtr<const McpSpatial::FMesh, ESPMode::ThreadSafe> Shared = MakeShared<McpSpatial::FMesh, ESPMode::ThreadSafe>(MoveTemp(Local));
		for (int32 R = 0; R < Part.RadialCount; ++R)
		{
			const FQuat Turn(FVector(Part.RadialAxis), 2.0 * PI * R / Part.RadialCount);
			for (int32 C = 0; C < Part.Count; ++C)
			{
				FInstance Instance;
				Instance.Part = PartIndex;
				const FTransform Linear(Part.Placement.GetRotation(), Part.Placement.GetLocation() + Part.Step * C);
				// Turn the linear copy about the radial axis through the radial centre.
				const FTransform About = FTransform(-Part.RadialCenter) * FTransform(Turn) * FTransform(Part.RadialCenter);
				Instance.Placement = Linear * About;
				Instance.Local = Shared;
				Instance.ChordError = Chord;
				Instance.Surface = Surface;
				Out.Add(MoveTemp(Instance));
			}
		}
	}
	// What the booleans and the proof are handed, as tessellated and repaired.
	return Admit(Handed, OutError, OutCode);
}

double PrimitiveDistance(const FPart& Part, const FInstance& Instance, const FVector3d& Q)
{
	if (Instance.Surface.IsValid() && !Instance.Surface->IsEmpty())
	{
		int32 Tri = INDEX_NONE;
		FVector3d Bary;
		const double D = Instance.Surface->NearestDistance(Q, Tri, Bary);
		return Instance.Surface->Query(Q) >= 0.5 ? -D : D;
	}
	switch (Part.Shape)
	{
	case EShape::Box:
	{
		const FVector3d B = Part.Size * 0.5 - FVector3d(Part.Bevel);
		const FVector3d D(FMath::Abs(Q.X) - B.X, FMath::Abs(Q.Y) - B.Y, FMath::Abs(Q.Z) - B.Z);
		const FVector3d O(FMath::Max(D.X, 0.0), FMath::Max(D.Y, 0.0), FMath::Max(D.Z, 0.0));
		return O.Size() + FMath::Min(FMath::Max3(D.X, D.Y, D.Z), 0.0) - Part.Bevel;
	}
	case EShape::Cylinder: return Extrude(FVector2d(Q.X, Q.Y).Size() - Part.Radius, FMath::Abs(Q.Z) - Part.Height * 0.5);
	case EShape::Sphere: return Q.Size() - Part.Radius;
	case EShape::Capsule:
	{
		const double H = FMath::Max(0.0, Part.Height * 0.5 - Part.Radius);
		return (Q - FVector3d(0, 0, FMath::Clamp(Q.Z, -H, H))).Size() - Part.Radius;
	}
	case EShape::Prism: return Extrude(PolygonDistance(Part.Profile, FVector2d(Q.X, Q.Y)), FMath::Abs(Q.Z) - Part.Height * 0.5);
	default: return TNumericLimits<double>::Max();
	}
}

double ProgramDistance(const FProgram& Program, TArrayView<const FInstance> Instances, const FVector3d& P)
{
	double F = TNumericLimits<double>::Max();
	for (int32 I = 0; I < Instances.Num(); ++I)
	{
		const FInstance& Instance = Instances[I];
		const FPart& Part = Program.Parts[Instance.Part];
		const double D = PrimitiveDistance(Part, Instance, Instance.Placement.InverseTransformPosition(P));
		if (I == 0)
		{
			F = D;
			continue;
		}
		switch (Part.Op)
		{
		case McpSpatial::EBoolOp::Union: F = FMath::Min(F, D); break;
		case McpSpatial::EBoolOp::Difference: F = FMath::Max(F, -D); break;
		case McpSpatial::EBoolOp::Intersection: F = FMath::Max(F, D); break;
		}
	}
	return F;
}
} // namespace McpHardSurface
