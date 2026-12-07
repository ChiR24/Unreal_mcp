// Copyright (c) 2025 EngineWire Contributors
// The hard-surface program expanded into placed copies with their meshes, and its exact signed distance.

#include "HardSurface/McpHardSurface.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "GeometryScript/MeshBooleanFunctions.h"
#include "UDynamicMesh.h"
#endif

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

McpSpatial::FMesh Placed(const McpSpatial::FMesh& Local, const FTransform& Placement)
{
	McpSpatial::FMesh Out = Local;
	for (FVector3d& P : Out.Positions) P = Placement.TransformPosition(P);
	return Out;
}
} // namespace

bool Expand(const FProgram& Program, TArray<FInstance>& Out, FString& OutError, FString& OutCode)
{
	Out.Reset();
	for (int32 PartIndex = 0; PartIndex < Program.Parts.Num(); ++PartIndex)
	{
		const FPart& Part = Program.Parts[PartIndex];
		McpSpatial::FMesh Local;
		double Chord = 0.0;
		TSharedPtr<McpSpatial::FWindingNumber> Surface;
		switch (Part.Shape)
		{
		case EShape::Box: Local = MakeBox(Part.Size, Part.Bevel, Program.Tolerance, Chord); break;
		case EShape::Cylinder: Local = MakeCylinder(Part.Radius, Part.Height, Program.Tolerance, Chord); break;
		case EShape::Sphere: Local = MakeSphere(Part.Radius, Program.Tolerance, Chord); break;
		case EShape::Capsule: Local = MakeCapsule(Part.Radius, Part.Height, Program.Tolerance, Chord); break;
		case EShape::Prism:
		{
			FString Why;
			Local = MakePrism(Part.Profile, Part.Height, Why);
			if (Local.NumTriangles() == 0)
			{
				OutError = FString::Printf(TEXT("%s: %s"), *Part.Name, *Why);
				OutCode = TEXT("INVALID_PROFILE");
				return false;
			}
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
			Local = SubdivideCage(Cage, Part.Levels);
			Surface = MakeShared<McpSpatial::FWindingNumber>();
			Surface->Build(Local.Positions, Local.Indices);
			break;
		}
		case EShape::Mesh:
		{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
			FString Why;
			if (!McpSpatialMeshes::ReadStaticMesh(Part.StaticMesh, FTransform::Identity, Local, Why))
			{
				OutError = FString::Printf(TEXT("%s: %s"), *Part.Name, *Why);
				OutCode = TEXT("OPERAND_UNREADABLE");
				return false;
			}
			const McpSpatial::FResult Valid = McpSpatial::Validate(Local);
			if (!Valid.bOk || Valid.Volume <= 0.0)
			{
				McpSpatial::FRepairOptions Options;
				Options.Mode = McpSpatial::ERepairMode::Exact;
				Options.SolidifyThickness = 0.0;
				McpSpatial::FMesh Repaired;
				McpSpatial::FRepairReport Report;
				if (!McpSpatial::Repair(Local, Options, Repaired, Report))
				{
					OutError = FString::Printf(TEXT("%s (%s) is not a closed manifold and the exact repair could not close it: %s"), *Part.Name, *Part.MeshPath, *Report.Error);
					OutCode = TEXT("NOT_REPAIRABLE_EXACTLY");
					return false;
				}
				Local = MoveTemp(Repaired);
			}
			// Keep only the positions: the program gives every part the same corner layout.
			McpSpatial::FMesh Bare;
			Bare.Positions = Local.Positions;
			Bare.Indices = Local.Indices;
			Local = MoveTemp(Bare);
			FillCornerProps(Local);
			Surface = MakeShared<McpSpatial::FWindingNumber>();
			Surface->Build(Local.Positions, Local.Indices);
#else
			OutError = TEXT("mesh parts need Geometry Script");
			OutCode = TEXT("GEOMETRY_SCRIPT_UNAVAILABLE");
			return false;
#endif
			break;
		}
		}
		Local.TriGroups.Init(Part.Material, Local.NumTriangles());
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
				Instance.Mesh = Placed(Local, Instance.Placement);
				Instance.ChordError = Chord;
				Instance.Surface = Surface;
				Out.Add(MoveTemp(Instance));
			}
		}
	}
	return true;
}

double PrimitiveDistance(const FPart& Part, const FInstance& Instance, const FVector3d& Q)
{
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
	case EShape::Cage:
	case EShape::Mesh:
	{
		if (!Instance.Surface.IsValid() || Instance.Surface->IsEmpty()) return TNumericLimits<double>::Max();
		int32 Tri = INDEX_NONE;
		FVector3d Bary;
		const double D = Instance.Surface->NearestDistance(Q, Tri, Bary);
		return Instance.Surface->Query(Q) >= 0.5 ? -D : D;
	}
	}
	return TNumericLimits<double>::Max();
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
