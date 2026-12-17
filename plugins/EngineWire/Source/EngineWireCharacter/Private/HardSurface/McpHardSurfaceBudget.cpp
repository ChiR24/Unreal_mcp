// Copyright (c) 2025 EngineWire Contributors
// What a hard-surface program reads and what it costs, settled on the game thread before anything is built: its mesh
// parts read into plain meshes, and the copies and triangles it hands the booleans, counted by the rules the shapes are
// tessellated with.

#include "HardSurface/McpHardSurface.h"

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "UObject/Package.h"

namespace McpHardSurface
{
bool ReadMeshPart(FPart& Part, int32 Index, FString& OutError, FString& OutCode)
{
	UStaticMesh* Asset = Part.MeshPath.IsEmpty() ? nullptr : Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(Part.MeshPath)));
	if (!Asset)
	{
		OutError = FString::Printf(TEXT("parts[%d] (mesh): static mesh not found: %s"), Index, *Part.MeshPath);
		OutCode = TEXT("ASSET_NOT_FOUND");
		return false;
	}
	Part.MeshPackage = Asset->GetOutermost()->GetName();
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
	const TSharedRef<McpSpatial::FMesh, ESPMode::ThreadSafe> Read = MakeShared<McpSpatial::FMesh, ESPMode::ThreadSafe>();
	FString Why;
	if (!McpSpatialMeshes::ReadStaticMesh(Asset, FTransform::Identity, *Read, Why))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *Part.Name, *Why);
		OutCode = TEXT("OPERAND_UNREADABLE");
		return false;
	}
	Part.MeshData = Read;
	return true;
#else
	OutError = TEXT("mesh parts need Geometry Script");
	OutCode = TEXT("GEOMETRY_SCRIPT_UNAVAILABLE");
	return false;
#endif
}

int64 PartTriangles(const FPart& Part, double Tolerance)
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
	case EShape::Cylinder: return 4 * int64(SegmentsFor(Part.Radius, Tolerance));
	case EShape::Sphere:
	case EShape::Capsule:
	{
		// SphereLike: a fan at each pole and a band of quads between each pair of rings, the equator shared on a sphere.
		const int64 N = SegmentsFor(Part.Radius, Tolerance);
		const int64 Rings = FMath::Max<int64>(2, N / 4);
		const int64 Loops = Part.Shape == EShape::Sphere ? 2 * Rings - 1 : 2 * Rings;
		return 2 * N + 2 * N * (Loops - 1);
	}
	case EShape::Prism: return FMath::Max<int64>(0, 4 * int64(Part.Profile.Num()) - 4);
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

bool CheckBudget(const FProgram& Program, FString& OutError, FString& OutCode)
{
	int64 Copies = 0, Triangles = 0;
	for (const FPart& Part : Program.Parts)
	{
		const int64 N = int64(Part.Count) * Part.RadialCount;
		Copies += N;
		Triangles += N * PartTriangles(Part, Program.Tolerance);
	}
	OutCode = TEXT("BUDGET_EXCEEDED");
	if (Copies > MaxProgramCopies)
	{
		OutError = FString::Printf(TEXT("The program makes %lld copies of its parts; at most %d a program: lower count or radialCount. Nothing was built."), Copies, MaxProgramCopies);
		return false;
	}
	if (Triangles > MaxProgramTriangles)
	{
		OutError = FString::Printf(TEXT("The program's %lld copies hand the booleans %lld triangles; at most %lld a program, which the booleans hold at once: raise tolerance, lower a cage's levels, or repeat fewer parts. Nothing was built."),
			Copies, Triangles, MaxProgramTriangles);
		return false;
	}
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
