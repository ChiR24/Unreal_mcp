// Copyright (c) 2025 EngineWire Contributors
//
// compile_building's solid (McpBuilding.h, plan E12): the solved kit's pieces, each at the transform it would be
// spawned at, united by Manifold booleans into one watertight shell, a piece that is not closed (a wall panel with no
// back) first closed by the exact repair. Two things are measured that the face audit cannot: that the shell is a
// closed oriented manifold crossing itself nowhere, and how much volume the pieces share (their volumes summed less
// the union's): a kit that meets face to face shares none, one whose pieces reach into their neighbours shares the
// overlap, which Z-fights and doubles collision where it stands. The shell is written as one static mesh with its
// pieces' material slots merged and its render triangles as collision.

#include "Domains/Environment/Buildings/McpBuilding.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/McpGeometryScriptGuard.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

namespace McpBuilding
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
// Kit positions in the building's own frame snapped to 1/1024 cm (a power of two, so the snap is exact): a quarter
// turn made through a quaternion leaves a corner at 49.99999999 where its neighbour's is at 50, and Manifold then keeps
// faces a hair apart as a seam (or a hair over as a sliver) instead of fusing them.
constexpr double KitSnap = 1024.0;

// The result taken from the building's frame to the world: positions, and the normals among its corner attributes.
void ToWorld(McpSpatial::FMesh& Mesh, const FTransform& Where)
{
    for (FVector3d& P : Mesh.Positions) P = Where.TransformPosition(P);
    if (Mesh.NormalProp < 0) return;
    for (int32 Corner = 0; Corner < Mesh.NumTriangles() * 3; ++Corner)
    {
        double* N = &Mesh.CornerProps[Corner * Mesh.NumCornerProps + Mesh.NormalProp];
        const FVector3d Turned = Where.TransformVectorNoScale(FVector3d(N[0], N[1], N[2]));
        N[0] = Turned.X;
        N[1] = Turned.Y;
        N[2] = Turned.Z;
    }
}
} // namespace
#endif

FKitSolid MergeKit(const McpModuleAssembly::FModuleRequest& Request, const TArray<int32>& Placed, const FTransform& Where, const FString& AssetPath, bool bWrite)
{
    FKitSolid Out;
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    if (!McpGeometryScriptReady())
    {
        Out.bUnavailable = true;
        Out.Why = McpGeometryScriptOffReason;
        return Out;
    }
    // The same instance transforms SpawnLayout gives each piece, in the building's own frame (Where is applied to the
    // result: a turned building's faces would not meet exactly).
    const FIntVector& Size = Request.In.Size;
    TArray<McpSpatial::FMesh> Meshes;
    Meshes.Reserve(Placed.Num());
    TArray<FMcpCsgOperand> Operands;
    for (int32 Index = 0; Index < Placed.Num(); ++Index)
    {
        const McpModuleKit::FModuleVariant& Variant = Request.In.Variants[Placed[Index]];
        if (Variant.Module == INDEX_NONE) continue;
        const FVector At((Index % Size.X + 0.5) * Request.Cell.X, ((Index / Size.X) % Size.Y + 0.5) * Request.Cell.Y,
                         (Index / (Size.X * Size.Y) + 0.5) * Request.Cell.Z);
        UStaticMesh* Piece = Request.Pieces[Variant.Module].Mesh;
        McpSpatial::FMesh& Local = Meshes.AddDefaulted_GetRef();
        if (!McpSpatialMeshes::ReadStaticMesh(Piece, McpModuleKit::CellFromMesh(Request.Centre, Variant.Turns) * FTransform(At), Local, Out.Why))
        {
            return Out;
        }
        for (FVector3d& P : Local.Positions) P = FVector3d(FMath::RoundToDouble(P.X * KitSnap), FMath::RoundToDouble(P.Y * KitSnap), FMath::RoundToDouble(P.Z * KitSnap)) / KitSnap;
        FMcpCsgOperand& Each = Operands.AddDefaulted_GetRef();
        for (const FStaticMaterial& Slot : Piece->GetStaticMaterials()) Each.MeshMaterials.Add(Slot.MaterialInterface);
    }
    for (int32 I = 0; I < Operands.Num(); ++I) Operands[I].Mesh = &Meshes[I];
    Out.Pieces = Operands.Num();
    if (Operands.Num() == 0)
    {
        Out.Why = TEXT("the layout places no piece");
        return Out;
    }
    FMcpCsgResult Csg = McpRunCsg(Operands, true);
    if (!Csg.bOk)
    {
        Out.Why = FString::Printf(TEXT("%s: %s"), *Csg.ErrorCode, *Csg.Error);
        return Out;
    }
    ToWorld(Csg.Boolean.Mesh, Where);
    const McpSpatial::FTopology Topology = McpSpatialMeshes::SurfaceTopology(Csg.Boolean.Mesh, true);
    for (const double V : Csg.OperandVolumes) Out.PieceVolume += FMath::Abs(V);
    Out.Volume = Csg.Boolean.Volume;
    Out.Overlap = FMath::Max(0.0, Out.PieceVolume - Out.Volume);
    Out.Genus = Csg.Boolean.Genus;
    Out.Shells = Csg.Boolean.Shells;
    Out.Triangles = Csg.Boolean.Mesh.NumTriangles();
    Out.Repaired = Csg.RepairedOperands.Num();
    Out.bManifold = Topology.bManifold && Topology.SelfIntersections == 0;
    // Manifold rounds in floats at heart: each piece's volume holds to about 1e-6 of itself.
    const double Slack = 1e-6 * Out.PieceVolume + Out.Pieces;
    Out.bHolds = Out.bManifold && Out.Overlap <= Slack;
    if (!Out.bManifold)
    {
        Out.Why = FString::Printf(TEXT("the shell is not a closed manifold (%d open, %d non-manifold and %d flipped edges, %d pinched vertices, %d crossings)"),
                                  Topology.BoundaryEdges, Topology.NonManifoldEdges, Topology.InconsistentEdges, Topology.NonManifoldVertices, Topology.SelfIntersections);
    }
    else if (!Out.bHolds)
    {
        Out.Why = FString::Printf(TEXT("the pieces share %.0f cm3: they reach into their neighbours instead of meeting face to face"), Out.Overlap);
    }
    Out.bOk = true;
    if (!bWrite || !Out.bHolds) return Out;
    FString Code, Error;
    Out.Pivot = Where.GetLocation();
    Out.Mesh = McpWriteStaticMesh(Csg.Boolean.Mesh, Csg.Materials, AssetPath, Out.Pivot, TEXT("complex"), Code, Error);
    Out.Asset = AssetPath;
    if (!Out.Mesh)
    {
        Out.bOk = Out.bHolds = false;
        Out.Why = FString::Printf(TEXT("%s: %s"), *Code, *Error);
    }
#else
    Out.bUnavailable = true;
    Out.Why = TEXT("this engine build has no Geometry Script, which the spatial core's mesh reads and writes go through");
#endif
    return Out;
}

AActor* SpawnShell(UWorld* World, const FKitSolid& Solid, const FString& Name)
{
    if (!World || !Solid.Mesh) return nullptr;
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Solid.Pivot), Params);
    if (!Actor) return nullptr;
    Actor->Modify();
    Actor->GetStaticMeshComponent()->SetStaticMesh(Solid.Mesh);
    Actor->SetActorLabel(Name);
    Actor->MarkPackageDirty();
    return Actor;
}

TSharedPtr<FJsonObject> KitSolidJson(const FKitSolid& Solid)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("manifold"), Solid.bManifold);
    Out->SetBoolField(TEXT("holds"), Solid.bHolds);
    Out->SetNumberField(TEXT("pieces"), Solid.Pieces);
    Out->SetNumberField(TEXT("repaired"), Solid.Repaired);
    Out->SetNumberField(TEXT("genus"), Solid.Genus);
    Out->SetNumberField(TEXT("shells"), Solid.Shells);
    Out->SetNumberField(TEXT("triangles"), Solid.Triangles);
    Out->SetNumberField(TEXT("volumeM3"), Solid.Volume * 1e-6);
    Out->SetNumberField(TEXT("pieceVolumeM3"), Solid.PieceVolume * 1e-6);
    Out->SetNumberField(TEXT("overlapCm3"), FMath::RoundToDouble(Solid.Overlap));
    if (!Solid.Asset.IsEmpty()) Out->SetStringField(TEXT("asset"), Solid.Asset);
    if (!Solid.Why.IsEmpty()) Out->SetStringField(TEXT("why"), Solid.Why);
    return Out;
}
} // namespace McpBuilding
