// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h" // a struct from 5.1, a class before: included, not declared

class FJsonObject;
class FMcpBridgeWebSocket;
class FFleshCollection;
class UEngineWireSubsystem;
namespace UE::Geometry { class FDynamicMesh3; }

// Chaos Flesh assets (animation_physics verify_flesh_asset, make_flesh_asset). A flesh asset is a tetrahedral mesh the
// deformable solver simulates as one finite element per tetrahedron: a tet with no volume makes its element singular,
// one turned the other way from its neighbours is folded through them, and a sliver (long edge over a short altitude)
// stiffens and jitters. The checks read the asset's collection exactly as the solver does (Vertex, Tetrahedron and the
// per-geometry ranges; kinematic vertices from the bone-weights facade, deprecated bone bindings and position targets).
namespace McpFlesh
{
// The verdict of one collection: problems (empty, bad_index, non_finite, degenerate, inverted, sliver), notes
// (unused_vertices, islands, unconstrained) and one row per tet mesh.
TSharedPtr<FJsonObject> Verify(const FString& Asset, const FManagedArrayCollection& Collection, double MaxAspectRatio);

// The tet mesh of a surface by isosurface stuffing on CellSize cells, cut where the winding number passes one half;
// null when the surface has no inside at that size.
TUniquePtr<FFleshCollection> Tetrahedralize(const UE::Geometry::FDynamicMesh3& Surface, double CellSize);

bool HandleVerifyFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeFleshAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFlesh
