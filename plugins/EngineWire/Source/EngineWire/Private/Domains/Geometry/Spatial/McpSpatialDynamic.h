// Copyright (c) 2025 EngineWire Contributors
//
// Dynamic meshes in and out of the spatial core, and the JSON of its reports. Needs only GeometryCore, not
// GeometryScript, so modules outside the geometry domain (EngineWireWorld's harden_mesh) link it through ENGINEWIRE_API.

#pragma once

#include "CoreMinimal.h"
#include "McpSpatialCore.h"
#include "Templates/SharedPointer.h"

class FJsonObject;

namespace UE
{
namespace Geometry
{
class FDynamicMesh3;
}
} // namespace UE

namespace McpSpatialMeshes
{
// Corner attributes: the normal (world space) in props 0-2, the vertex colour (linear RGBA, white where the mesh has
// none) in 3-6, then two per UV channel, as many channels as the mesh has. The layout is read back from the count.
inline constexpr int32 NormalProp = 0;
inline constexpr int32 ColorProp = 3;
inline constexpr int32 UvProp = 7;
inline constexpr int32 MaxUvLayers = 8;
inline constexpr int32 PropsFor(int32 UvLayers) { return UvProp + 2 * UvLayers; }
inline int32 UvLayersOf(const McpSpatial::FMesh& Mesh) { return Mesh.NumCornerProps > UvProp ? (Mesh.NumCornerProps - UvProp) / 2 : 0; }

/** Whether any corner's vertex colour is not white (white is what a mesh without colours carries). */
ENGINEWIRE_API bool HasVertexColors(const McpSpatial::FMesh& Mesh);

/** Pads Mesh's corners with (0, 0) UV channels up to UvLayers (meshes joined into one must share a layout). */
ENGINEWIRE_API void WidenUvLayers(McpSpatial::FMesh& Mesh, int32 UvLayers);

/** A local normal into world space (by the inverse transpose), and back. */
inline FVector3d WorldNormal(const FTransform& ToWorld, const FVector3d& LocalNormal)
{
    // Normals go by the inverse transpose: divide by the scale, then rotate.
    const FVector3d Scale = ToWorld.GetScale3D();
    const FVector3d Scaled(Scale.X != 0.0 ? LocalNormal.X / Scale.X : 0.0, Scale.Y != 0.0 ? LocalNormal.Y / Scale.Y : 0.0,
                           Scale.Z != 0.0 ? LocalNormal.Z / Scale.Z : 0.0);
    return ToWorld.GetRotation().RotateVector(Scaled).GetSafeNormal();
}

inline FVector3d LocalNormal(const FTransform& ToWorld, const FVector3d& WorldNormalIn)
{
    const FVector3d Rotated = ToWorld.GetRotation().UnrotateVector(WorldNormalIn);
    const FVector3d Scale = ToWorld.GetScale3D();
    return FVector3d(Rotated.X * Scale.X, Rotated.Y * Scale.Y, Rotated.Z * Scale.Z).GetSafeNormal();
}

/** A transform with a negative determinant mirrors the mesh: its triangles must then turn the other way. */
inline bool Mirrors(const FTransform& T)
{
    const FVector3d S = T.GetScale3D();
    return S.X * S.Y * S.Z < 0.0;
}

/** The mesh in world space; each triangle's group is its material id. Colours come from the colour overlay, else from the
 *  per-vertex colours. */
ENGINEWIRE_API McpSpatial::FMesh FromDynamicMesh(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& ToWorld);

/** Writes Mesh (world space) into Out in ToWorld's local space: positions, the normal overlay, every UV channel, the
 *  vertex colours (when any is not white), material ids. */
ENGINEWIRE_API void ToDynamicMesh(const McpSpatial::FMesh& Mesh, const FTransform& ToWorld, UE::Geometry::FDynamicMesh3& Out);

/** The mesh measured as a surface: welded within 1e-6 of its bounds' diagonal, since Unreal splits a vertex wherever its
 *  UVs or normals differ and a boolean can leave two vertices at one place. A seam where coincident faces were kept
 *  apart then shows as edges of three or more faces, not as a closed shell. */
inline McpSpatial::FTopology SurfaceTopology(const McpSpatial::FMesh& Mesh, bool bCrossings, double Weld = -1.0)
{
    FBox3d Box(ForceInit);
    for (const FVector3d& P : Mesh.Positions) Box += P;
    return McpSpatial::Analyze(Mesh, Weld >= 0.0 ? Weld : 1e-6 * Box.GetSize().Size(), bCrossings);
}

/** Topology as JSON fields (the reply shape check_manifold and repair_manifold share). */
ENGINEWIRE_API TSharedPtr<FJsonObject> TopologyJson(const McpSpatial::FTopology& Topology);

/** A repair's report as JSON: tier, before, after, shells, the counts, deviation, seconds, and its error if it failed. */
ENGINEWIRE_API TSharedPtr<FJsonObject> RepairReportJson(const McpSpatial::FRepairReport& Report);
} // namespace McpSpatialMeshes
