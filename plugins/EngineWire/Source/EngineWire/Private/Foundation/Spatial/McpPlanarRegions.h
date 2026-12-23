// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Math/Box2D.h"

// The flat parts of a triangle mesh and how much two flat parts cover each other (Foundation/Spatial). A mesh's
// triangles are grouped by the plane they lie in and the way they face, so a cube reads as six regions, a ramp's slope
// as one, and a floor with a step as two: what two surfaces must share for the depth buffer to be unable to order them
// (z-fighting). Overlap is exact: the area of the intersection of two sets of triangles in one plane, by clipping each
// triangle against each one it can meet (Sutherland-Hodgman on convex polygons), found through a uniform grid.
namespace McpPlanar
{
struct FRegion
{
    FVector3f Normal = FVector3f::ZeroVector; // the way its front faces point (Unreal draws the front of a clockwise triangle)
    float Offset = 0.f;                       // its plane: Normal . P = Offset
    double Area = 0.0;
    TArray<FVector3f> Corners;                // its triangles, three corners each
    FBox3f Box = FBox3f(ForceInit);           // the bounds of its corners
};

/** Corners' triangles (three corners each, in Unreal's drawing order) grouped into flat regions, largest first: two
 *  triangles share one when their normals agree to within about half a degree and their planes lie within Tolerance.
 *  Regions under MinArea are left out, and at most MaxRegions are kept (the largest). */
TArray<FRegion> GroupRegions(const TArray<FVector3f>& Corners, double Tolerance, double MinArea, int32 MaxRegions);

struct FOverlap
{
    double Area = 0.0;
    FBox2D Box = FBox2D(ForceInit); // the bounds of the covered part
};

/** The area two sets of triangles in one plane cover in common, three 2D corners per triangle, either winding. The
 *  triangles of one set must not overlap each other (they are the faces of one surface). */
FOverlap Overlap(const TArray<FVector2D>& A, const TArray<FVector2D>& B);

/** The area of the intersection of two triangles, either winding; grows Box by the part they share. */
double TriangleOverlap(const FVector2D* A, const FVector2D* B, FBox2D& Box);
} // namespace McpPlanar
