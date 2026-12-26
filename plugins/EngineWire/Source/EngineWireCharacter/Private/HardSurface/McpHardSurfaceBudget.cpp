// Copyright (c) 2025 EngineWire Contributors
// What a hard-surface program reads and what it costs, settled on the game thread before anything is built: the copies
// and triangles it hands the booleans, counted by the rules the shapes are tessellated with, and its mesh parts read
// into plain meshes, each asset once, and only while the triangles read stay under the ceiling.

#include "HardSurface/McpHardSurface.h"
#include "HardSurface/Shapes/McpHsShapes.h"

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "McpCharWork.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "UObject/Package.h"

namespace McpHardSurface
{
namespace
{
UStaticMesh* LoadPartAsset(const FPart& Part) { return Part.MeshPath.IsEmpty() ? nullptr : Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(Part.MeshPath))); }

/** The copies a part makes. */
int64 CopiesOf(const FPart& Part) { return int64(Part.Count) * Part.RadialCount; }

bool OverTriangles(int64 Copies, int64 Triangles, const TCHAR* Read, FString& OutError, FString& OutCode)
{
	if (Triangles <= MaxProgramTriangles) return false;
	OutError = FString::Printf(TEXT("The program's %lld copies hand the booleans %lld triangles%s; at most %lld a program, which the booleans hold at once: raise tolerance, lower a cage's levels, or repeat fewer parts. Nothing was built."),
		Copies, Triangles, Read, MaxProgramTriangles);
	OutCode = TEXT("BUDGET_EXCEEDED");
	return true;
}
} // namespace

bool LoadMeshPart(FPart& Part, int32 Index, FString& OutError, FString& OutCode)
{
	const UStaticMesh* Asset = LoadPartAsset(Part);
	if (!Asset)
	{
		OutError = FString::Printf(TEXT("parts[%d] (mesh): static mesh not found: %s"), Index, *Part.MeshPath);
		OutCode = TEXT("ASSET_NOT_FOUND");
		return false;
	}
	Part.MeshPackage = Asset->GetOutermost()->GetName();
	Part.MeshAsset = const_cast<UStaticMesh*>(Asset);
	return true;
}

bool ReadMeshParts(FProgram& Program, TFunctionRef<bool(int64 Bytes)> Hold, FString& OutError, FString& OutCode)
{
	int64 Copies = 0, Triangles = 0;
	for (const FPart& Part : Program.Parts)
	{
		Copies += CopiesOf(Part);
		if (Part.Shape != EShape::Mesh) Triangles += CopiesOf(Part) * PartTriangles(Part, Program.Tolerance, Program.HardAngleDeg);
	}
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
	// Each asset is converted once and shared by every part that names it, and the reads stop as soon as the triangles
	// read so far pass the ceiling: the geometry of a program over budget is never all held.
	TMap<FString, TSharedPtr<const McpSpatial::FMesh, ESPMode::ThreadSafe>> Read;
	for (int32 I = 0; I < Program.Parts.Num(); ++I)
	{
		FPart& Part = Program.Parts[I];
		if (Part.Shape != EShape::Mesh) continue;
		UStaticMesh* Asset = LoadPartAsset(Part);
		if (!Asset) return LoadMeshPart(Part, I, OutError, OutCode);
		Part.MeshAsset = Asset;
		TSharedPtr<const McpSpatial::FMesh, ESPMode::ThreadSafe>& Shared = Read.FindOrAdd(Asset->GetPathName());
		if (!Shared.IsValid())
		{
			// Its memory taken before it is read, then as read.
			if (!Hold(Program.MeshBytes + McpCharWork::MeshReadBytes(Asset))) return false;
			const TSharedRef<McpSpatial::FMesh, ESPMode::ThreadSafe> Mesh = MakeShared<McpSpatial::FMesh, ESPMode::ThreadSafe>();
			FString Why;
			if (!McpSpatialMeshes::ReadStaticMesh(Asset, FTransform::Identity, *Mesh, Why))
			{
				OutError = FString::Printf(TEXT("%s: %s"), *Part.Name, *Why);
				OutCode = TEXT("OPERAND_UNREADABLE");
				return false;
			}
			Program.MeshBytes += McpCharWork::MeshBytes(*Mesh);
			if (!Hold(Program.MeshBytes)) return false;
			Shared = Mesh;
		}
		Part.MeshData = Shared;
		Triangles += CopiesOf(Part) * PartTriangles(Part, Program.Tolerance, Program.HardAngleDeg);
		if (OverTriangles(Copies, Triangles, TEXT(" in the parts read so far"), OutError, OutCode)) return false;
	}
	return CheckBudget(Program, OutError, OutCode);
#else
	for (const FPart& Part : Program.Parts)
	{
		if (Part.Shape != EShape::Mesh) continue;
		OutError = TEXT("mesh parts need Geometry Script");
		OutCode = TEXT("GEOMETRY_SCRIPT_UNAVAILABLE");
		return false;
	}
	return CheckBudget(Program, OutError, OutCode);
#endif
}

int64 PartTriangles(const FPart& Part, double Tolerance, double HardAngleDeg)
{
	switch (Part.Shape)
	{
	case EShape::Box:
	{
		// MakeBox: per axis 2K + 1 grid lines (one more where the flat middle is wider than nothing), each face a grid of
		// quads, K from the bevel's circle segments; a sharp box is six quads.
		const FVector3d B = Part.Size * 0.5;
		const double R = FMath::Clamp(Part.Bevel, 0.0, 0.999 * FMath::Min3(B.X, B.Y, B.Z));
		const int64 K = R > 0.0 ? FMath::Max(1, FMath::CeilToInt(SegmentsFor(R, Tolerance) / 8.0)) : 0;
		int64 Lines[3];
		for (int32 A = 0; A < 3; ++A) Lines[A] = 2 * K + 1 + (B[A] - R > 0.0 ? 1 : 0);
		return 4 * ((Lines[1] - 1) * (Lines[2] - 1) + (Lines[2] - 1) * (Lines[0] - 1) + (Lines[0] - 1) * (Lines[1] - 1));
	}
	case EShape::Cylinder: return 4 * int64(RoundSides(Part.Radius, Tolerance, HardAngleDeg));
	case EShape::Sphere:
	case EShape::Capsule:
	{
		// SphereLike: a fan at each pole and a band of quads between each pair of rings, the equator shared on a sphere
		// and on a capsule with no wall between its halves (height at most twice the radius).
		const int32 N = RoundSides(Part.Radius, Tolerance, HardAngleDeg);
		const int64 Rings = RoundRings(N);
		const bool bSharedEquator = Part.Shape == EShape::Sphere || Part.Height * 0.5 - Part.Radius <= 0.0;
		const int64 Loops = bSharedEquator ? 2 * Rings - 1 : 2 * Rings;
		return 2 * N + 2 * N * (Loops - 1);
	}
	case EShape::Prism:
	case EShape::Lathe:
	case EShape::Tube: return SweptTriangles(Part, Tolerance, HardAngleDeg);
	case EShape::Cage:
	{
		// The first Catmull-Clark level turns an n-sided face into n quads, every later one each quad into four; the
		// quads are split in two. Without a level each face is fanned.
		int64 Sides = 0, Fan = 0;
		for (const TArray<int32>& Face : Part.CageFaces)
		{
			Sides += Face.Num();
			Fan += FMath::Max(0, Face.Num() - 2);
		}
		return Part.Levels == 0 ? Fan : 2 * Sides * (int64(1) << (2 * (Part.Levels - 1)));
	}
	case EShape::Mesh: return Part.MeshData.IsValid() ? int64(Part.MeshData->NumTriangles()) : 0;
	}
	return 0;
}

int64 ProgramTriangles(const FProgram& Program)
{
	int64 Triangles = 0;
	for (const FPart& Part : Program.Parts) Triangles += CopiesOf(Part) * PartTriangles(Part, Program.Tolerance, Program.HardAngleDeg);
	return Triangles;
}

bool CheckBudget(const FProgram& Program, FString& OutError, FString& OutCode)
{
	int64 Copies = 0;
	for (const FPart& Part : Program.Parts) Copies += CopiesOf(Part);
	const int64 Triangles = ProgramTriangles(Program);
	if (Copies > MaxProgramCopies)
	{
		OutError = FString::Printf(TEXT("The program makes %lld copies of its parts; at most %d a program: lower count or radialCount. Nothing was built."), Copies, MaxProgramCopies);
		OutCode = TEXT("BUDGET_EXCEEDED");
		return false;
	}
	// Mesh parts not read yet count no triangles here: ReadMeshParts adds them as it reads.
	if (OverTriangles(Copies, Triangles, TEXT(""), OutError, OutCode)) return false;
	OutCode.Reset();
	return true;
}

McpSpatial::FMesh FInstance::Placed() const
{
	McpSpatial::FMesh Out = Local.IsValid() ? *Local : McpSpatial::FMesh();
	for (FVector3d& P : Out.Positions) P = Placement.TransformPosition(P);
	return Out;
}

void FInstance::AddBounds(FBox3d& Box) const
{
	if (!Local.IsValid()) return;
	for (const FVector3d& P : Local->Positions) Box += Placement.TransformPosition(P);
}
} // namespace McpHardSurface
