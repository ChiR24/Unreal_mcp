// McpMeshMasksFolds.h: how sharply a mesh bends at each of its vertices, for the edge and crack masks (McpMeshMasks.h).
#pragma once

#include "CoreMinimal.h"

namespace UE::Geometry
{
class FDynamicMesh3;
}

namespace McpMeshMasks::MaskParts
{
/** The sharpest fold at every vertex among its own edges, in radians: OutConvex where the surface bends away from its outward side (a
 *  rim), OutConcave where it bends toward it (a crease). */
void BakeFolds(const UE::Geometry::FDynamicMesh3& Mesh, TArray<float>& OutConvex, TArray<float>& OutConcave);

/** A mesh by its smooth faces: each is what is reached with no sharp fold on the way, in one material. */
struct FFaces
{
    struct FSpot
    {
        int32 Vertex, Face;
    };
    TArray<int32> OfTriangle;
    TArray<FSpot> Spots;    // a vertex once for each face it lies on: at a sharp fold it is the end of two
    TArray<int32> OfCorner; // the spot there, three to a triangle id
};
FFaces SmoothFaces(const UE::Geometry::FDynamicMesh3& Mesh);

/** How much of a rim (OutRim) and of a crease (OutCrease) every vertex is, 0 to 1. A rim is a sharp fold, and a rounding so tight that the
 *  surface turns by 86 degrees within Reach; below 76 it is the side of something round. From a rim it falls off evenly over the faces beside
 *  it, to nothing at twice Reach. It goes by angles between facets and by distances, and is the same however the facets are split. Scale is
 *  multiplied to the angles. A part that is rim all over is spared. */
void BakeBends(const UE::Geometry::FDynamicMesh3& Mesh, const FFaces& Faces, double Reach, double Scale, TArray<float>& OutRim, TArray<float>& OutCrease);

/** Shares, by spot, less the more of their face they cover within three times Width: a key, a leg or the bar between two slots would be worn
 *  all over (McpMeshMasksAsset.cpp). */
void SpareThinParts(const UE::Geometry::FDynamicMesh3& Mesh, const FFaces& Faces, double Width, TArray<float>& InOutShares);
} // namespace McpMeshMasks::MaskParts
