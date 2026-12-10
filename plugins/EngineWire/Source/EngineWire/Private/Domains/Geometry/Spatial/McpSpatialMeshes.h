// Copyright (c) 2025 EngineWire Contributors
//
// Unreal meshes in and out of the spatial core (EngineWireSpatial: Manifold booleans, fast winding numbers, repair to
// manifold), and the operations the tools and the compilers build on:
// - McpSpatialMeshes::FromDynamicMesh / ToDynamicMesh / ReadStaticMesh / ReadActor: a mesh in world space with its
//   normals, UV channel 0 and material slot per triangle, and back.
// - McpRunCsg: a chain of operands (placed actors or static mesh assets at a transform), each united with, cut from or
//   intersected with everything before it, through Manifold, with material slots merged across operands; an operand
//   that is not a closed manifold is first closed by the exact repair (never remeshed, which would move its surface).
// - McpWriteStaticMesh: a result as a static mesh asset, with its material slots and collision.
// - FMcpContainment: winding-number inside/outside tests against placed actors' render geometry.
// Callers outside the geometry domain (build_environment's buildings and interiors) include this header.

#pragma once

#include "CoreMinimal.h"
#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Domains/Geometry/Spatial/McpSpatialDynamic.h"
#include "McpSpatialCore.h"

// The asset reads and writes go through GeometryScript, as the rest of the geometry domain does.
#if MCP_HAS_FULL_GEOMETRY_SCRIPT

class AActor;
class UMaterialInterface;
class UStaticMesh;

namespace McpSpatialMeshes
{
/** A static mesh asset's LOD 0 source geometry at ToWorld; groups are its material slots. */
ENGINEWIRE_API bool ReadStaticMesh(UStaticMesh* Mesh, const FTransform& ToWorld, McpSpatial::FMesh& Out, FString& OutError);

/**
 * A placed actor's geometry in world space: a dynamic mesh actor's mesh, or the static meshes of its static mesh
 * components (instances of instanced components included). OutMaterials holds one material per group.
 */
bool ReadActor(AActor* Actor, McpSpatial::FMesh& Out, TArray<UMaterialInterface*>& OutMaterials, FString& OutError);

} // namespace McpSpatialMeshes

/** One operand of McpRunCsg: an actor in the level (its own transform), or a static mesh asset at Transform. */
struct FMcpCsgOperand
{
    AActor* Actor = nullptr;
    UStaticMesh* StaticMesh = nullptr;
    FTransform Transform = FTransform::Identity;
    McpSpatial::EBoolOp Op = McpSpatial::EBoolOp::Union;
    /** Mesh given directly (world space) instead of an actor or asset, with its materials per group. */
    const McpSpatial::FMesh* Mesh = nullptr;
    TArray<UMaterialInterface*> MeshMaterials;
};

struct FMcpCsgResult
{
    bool bOk = false;
    FString ErrorCode;
    FString Error;
    int32 FailedOperand = INDEX_NONE;
    McpSpatial::FResult Boolean;            // the result mesh, world space, groups = indices into Materials
    TArray<UMaterialInterface*> Materials;  // the operands' materials merged, one slot each
    TArray<int32> RepairedOperands;         // operands the exact repair closed first
    TArray<double> OperandVolumes;
};

/** The CSG chain through Manifold. bRepair: close non-manifold operands with the exact repair first. */
ENGINEWIRE_API FMcpCsgResult McpRunCsg(TArrayView<const FMcpCsgOperand> Operands, bool bRepair = true);

/**
 * A chain of meshes through the engine's own mesh boolean instead (Geometry Script ApplyMeshBoolean over FMeshBoolean),
 * for comparison with Manifold: Meshes[0], then each next one united with, cut from or intersected with everything
 * before it by Ops[I] (Ops[0] is not read). Positions, triangles and groups as the engine leaves them; empty when the
 * two lists differ in length. A domain pack links none of Geometry Script and reaches it through this.
 */
ENGINEWIRE_API McpSpatial::FMesh McpEngineBooleanChain(TArrayView<const McpSpatial::FMesh* const> Meshes, TArrayView<const McpSpatial::EBoolOp> Ops);

/**
 * Writes a world-space mesh as the static mesh asset at AssetPath (created, or replaced when a static mesh is there),
 * with its pivot at PivotWorld, the materials in its slots and Collision (box, complex or none). Saved to disk.
 */
ENGINEWIRE_API UStaticMesh* McpWriteStaticMesh(const McpSpatial::FMesh& Mesh, TArrayView<UMaterialInterface* const> Materials, const FString& AssetPath,
                                const FVector& PivotWorld, const FString& Collision, FString& OutCode, FString& OutError);

/**
 * Inside/outside of placed actors' render geometry by fast winding number. Build once per actor; queries are
 * thread-safe. The winding number is about 1 inside a closed mesh and 0 outside; open kit pieces (a wall panel with no
 * back) read in between, so Inside uses w >= Threshold (default 0.5, the generalized winding number's own cut).
 */
class FMcpContainment
{
public:
    bool Build(AActor* Actor, FString& OutError);
    bool Build(const McpSpatial::FMesh& WorldMesh);
    double Winding(const FVector& WorldPoint) const { return Tree.Query(FVector3d(WorldPoint)); }
    bool Inside(const FVector& WorldPoint, double Threshold = 0.5) const { return FMath::Abs(Winding(WorldPoint)) >= Threshold; }
    /** Share of SampleCount area-weighted points of Other's surface that lie inside this mesh. */
    double FractionInside(const McpSpatial::FMesh& Other, int32 SampleCount, double Threshold = 0.5) const;
    double Distance(const FVector& WorldPoint) const;
    const McpSpatial::FWindingNumber& WindingTree() const { return Tree; }
    FBox Bounds() const;

private:
    McpSpatial::FWindingNumber Tree;
};

class UDynamicMesh;
class UDynamicMeshComponent;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;

/** What the spatial tools' handlers share (McpSpatialReplies.cpp). */
namespace McpSpatialMeshes
{
/** One slot per material id the component's mesh uses (at least one). */
TArray<UMaterialInterface*> ComponentMaterials(UDynamicMeshComponent* Component, const McpSpatial::FMesh& Mesh);
/** V to three decimals, for replies. */
double Rounded(double V);
/** The fields every Manifold result reports: kernel, manifold, volume, surfaceArea, genus, shells, slots, repairs, seconds. */
void SetCsgFields(const TSharedPtr<FJsonObject>& Result, const FMcpCsgResult& Csg);
/** A boolean's result into the component's mesh (in its local space), with its merged material slots. */
void WriteBack(UDynamicMeshComponent* Component, UDynamicMesh* Mesh, const FMcpCsgResult& Csg);
/** union/add, subtract/difference, intersect/intersection (empty: union). */
McpSpatial::EBoolOp ParseOp(const FString& Name, bool& bOk);
/**
 * The payload's actorName (any mesh actor) or meshPath (a static mesh asset at its location/rotation/scale), in world
 * space or, with bLocalSpace, the actor's or asset's own; replies and returns false on a miss.
 */
bool ReadTargetMesh(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                    const TSharedPtr<FJsonObject>& Payload, McpSpatial::FMesh& OutMesh, FString& OutName, bool bLocalSpace);
} // namespace McpSpatialMeshes

/** Area-weighted points on a mesh's surface, the same for the same mesh and count (a fixed seed). */
TArray<FVector3d> McpSampleSurface(const McpSpatial::FMesh& Mesh, int32 Count);

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
