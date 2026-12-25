// Copyright (c) 2025 EngineWire Contributors
//
// Laying the shell in the level (McpFloorPlan.h): as one static mesh actor per box, or, with solid, as one watertight
// mesh made by Manifold booleans. The solid is built a second way from the boxes: the walls laid whole, as
// if the plan had no openings, everything united, and each door and window cut out as a box through its wall. It must
// be a closed oriented manifold that crosses itself nowhere, and equal to the union of the cut boxes: what it has that
// the union lacks and what the union has that it lacks are each measured as a boolean's volume and must be nil, so no
// box stands in an opening and no opening is cut where a box was left. The shell is one mesh, not one per storey: a
// storey's floor closes the wall tops below it, and cut at the storey line the parts would meet only along edges. It
// is written as a static mesh asset whose render triangles are its collision, so the level's nav mesh walks it.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/McpGeometryScriptGuard.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"

namespace McpFloorPlan
{
namespace
{
// The box an opening is cut with: its span along the wall, through the wall's thickness and no further (a flight
// against the wall's face beside a door keeps its side), from its sill to its head (no higher than the wall's top).
FPiece Cutter(const FPlan& Plan, const FOpening& O)
{
    const int32 K = Plan.Rooms[O.A].Storey;
    const double Base = Plan.Elevation(K), Top = Plan.Heights[K] - Plan.Thickness;
    const double Bottom = O.Sill, Head = FMath::Min(O.Sill + O.Height, Top);
    FPiece Out;
    Out.Kind = EKind::Wall;
    Out.Storey = K;
    const FVector2D Mid = O.Axis == 0 ? FVector2D(0.5 * (O.Lo + O.Hi), O.Line) : FVector2D(O.Line, 0.5 * (O.Lo + O.Hi));
    Out.Center = FVector(FVector2D(Plan.Origin) + Mid, Base + 0.5 * (Bottom + Head));
    Out.Size = O.Axis == 0 ? FVector(O.Hi - O.Lo, Plan.Thickness, Head - Bottom) : FVector(Plan.Thickness, O.Hi - O.Lo, Head - Bottom);
    return Out;
}

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
TArray<FMcpCsgOperand> Operands(const TArray<FPiece>& Pieces, UStaticMesh& Mesh, McpSpatial::EBoolOp Op = McpSpatial::EBoolOp::Union)
{
    TArray<FMcpCsgOperand> Out;
    for (const FPiece& P : Pieces)
    {
        FMcpCsgOperand& Each = Out.AddDefaulted_GetRef();
        Each.StaticMesh = &Mesh;
        Each.Transform = FitMesh(Mesh, P);
        Each.Op = Op;
    }
    return Out;
}

// The volume of A less B, both world-space meshes (0 when nothing is left).
double Less(const McpSpatial::FMesh& A, const McpSpatial::FMesh& B)
{
    const McpSpatial::FBoolOperand Chain[] = {{&A, McpSpatial::EBoolOp::Union}, {&B, McpSpatial::EBoolOp::Difference}};
    const McpSpatial::FResult Left = McpSpatial::Boolean(Chain);
    return Left.bOk ? FMath::Abs(Left.Volume) : TNumericLimits<double>::Max();
}
#endif
} // namespace

void LayBoxes(UWorld* World, const TArray<FPiece>& Pieces, UStaticMesh& Mesh, const FString& Folder, const FName& Tag, TArray<FString>& OutSpawned)
{
    for (const FPiece& P : Pieces)
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FitMesh(Mesh, P), Params);
        if (!Actor) continue;
        Actor->Modify();
        Actor->GetStaticMeshComponent()->SetStaticMesh(&Mesh);
        Actor->SetActorTransform(FitMesh(Mesh, P));
        if (Actor->GetStaticMeshComponent()->GetStaticMesh() != &Mesh || !Actor->GetActorTransform().Equals(FitMesh(Mesh, P))) return;
        Actor->SetActorLabel(P.Label);
        Actor->SetFolderPath(FName(*Folder));
        Actor->Tags.AddUnique(Tag);
        Actor->MarkPackageDirty();
        OutSpawned.Add(Actor->GetActorLabel());
    }
}

FSolid LaySolid(UWorld* World, const FPlan& Plan, const TArray<FPiece>& Pieces, UStaticMesh& Mesh, const FSolidTarget& Target, TArray<FString>& OutSpawned)
{
    FSolid Out;
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    if (!McpGeometryScriptReady())
    {
        Out.bUnavailable = true;
        Out.Why = McpGeometryScriptOffReason;
        return Out;
    }
    FPlan Whole = Plan;
    Whole.Openings.Reset();
    TArray<FPiece> Uncut, Cutters;
    LaySlabs(Whole, Uncut);
    LayWalls(Whole, Uncut);
    LayStairs(Whole, Uncut);
    for (const FOpening& O : Plan.Openings) Cutters.Add(Cutter(Plan, O));
    TArray<FMcpCsgOperand> Chain = Operands(Uncut, Mesh);
    Chain.Append(Operands(Cutters, Mesh, McpSpatial::EBoolOp::Difference));
    const FMcpCsgResult Solid = McpRunCsg(Chain, false), Boxes = McpRunCsg(Operands(Pieces, Mesh), false);
    if (!Solid.bOk || !Boxes.bOk)
    {
        const FMcpCsgResult& Bad = Solid.bOk ? Boxes : Solid;
        Out.Why = FString::Printf(TEXT("%s: %s"), *Bad.ErrorCode, *Bad.Error);
        return Out;
    }
    const McpSpatial::FTopology Topology = McpSpatialMeshes::SurfaceTopology(Solid.Boolean.Mesh, true);
    FBox Bounds(ForceInit);
    for (const FPiece& P : Pieces)
    {
        Out.BoxVolume += P.Size.X * P.Size.Y * P.Size.Z;
        Bounds += FBox::BuildAABB(P.Center, 0.5 * P.Size);
    }
    Out.Openings = Cutters.Num();
    Out.Volume = Solid.Boolean.Volume;
    Out.Genus = Solid.Boolean.Genus;
    Out.Shells = Solid.Boolean.Shells;
    Out.Triangles = Solid.Boolean.Mesh.NumTriangles();
    Out.Extra = Less(Solid.Boolean.Mesh, Boxes.Boolean.Mesh);
    Out.Missing = Less(Boxes.Boolean.Mesh, Solid.Boolean.Mesh);
    Out.bManifold = Topology.bManifold && Topology.SelfIntersections == 0;
    // Manifold rounds in floats at heart: a slab holds to about 1e-6 of its own volume.
    const double Slack = 1e-6 * Out.Volume + 1.0;
    Out.bHolds = Out.bManifold && Out.Extra <= Slack && Out.Missing <= Slack;
    if (!Out.bManifold)
    {
        Out.Why = FString::Printf(TEXT("the shell is not a closed manifold (%d open, %d non-manifold and %d flipped edges, %d pinched vertices, %d crossings)"),
                                  Topology.BoundaryEdges, Topology.NonManifoldEdges, Topology.InconsistentEdges, Topology.NonManifoldVertices, Topology.SelfIntersections);
    }
    else if (!Out.bHolds)
    {
        Out.Why = FString::Printf(TEXT("it has %.0f cm3 the boxes lack and lacks %.0f cm3 they have"), Out.Extra, Out.Missing);
    }
    Out.bOk = true;
    if (!Target.bApply || !Out.bHolds) return Out;
    Out.Asset = FString::Printf(TEXT("%s/SM_%s_Shell"), *Target.AssetFolder, *Target.Name);
    FString Code, Error;
    if (!McpCheckNewAssetPath(Out.Asset, Error, Code)) {
        if (Code != TEXT("ASSET_ALREADY_EXISTS")) { Out.bOk = Out.bHolds = false; Out.Why = Error; return Out; }
        Out.Asset += TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        if (!McpCheckNewAssetPath(Out.Asset, Error, Code)) { Out.bOk = Out.bHolds = false; Out.Why = Error; return Out; }
    }
    UStaticMesh* Written = McpWriteStaticMesh(Solid.Boolean.Mesh, Solid.Materials, Out.Asset, Bounds.Min, TEXT("complex"), Code, Error);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AStaticMeshActor* Actor = Written ? World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Bounds.Min), Params) : nullptr;
    if (Actor) {
        Actor->Modify();
        Actor->GetStaticMeshComponent()->SetStaticMesh(Written);
    }
    if (!Actor || Actor->GetStaticMeshComponent()->GetStaticMesh() != Written)
    {
        const bool bRemoved = !Actor || World->EditorDestroyActor(Actor, true);
        Out.bOk = Out.bHolds = false;
        Out.Why = Written ? TEXT("the shell's actor could not be spawned") : FString::Printf(TEXT("%s: %s"), *Code, *Error);
        if (Written && (!bRemoved || !McpSafeOperations::McpDeleteAssetAndFile(Out.Asset))) Out.Why += TEXT("; cleanup incomplete: ") + Out.Asset;
        return Out;
    }
    Actor->SetActorLabel(Target.Name + TEXT("_Shell"));
    Actor->SetFolderPath(FName(*Target.Folder));
    Actor->Tags.AddUnique(Target.Tag);
    Actor->MarkPackageDirty();
    OutSpawned.Add(Actor->GetActorLabel());
    Out.Actor = Actor->GetActorLabel();
#else
    Out.bUnavailable = true;
    Out.Why = TEXT("this engine build has no Geometry Script, which the spatial core's mesh reads and writes go through");
#endif
    return Out;
}

TSharedPtr<FJsonObject> SolidJson(const FSolid& Solid)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("manifold"), Solid.bManifold);
    Out->SetBoolField(TEXT("holds"), Solid.bHolds);
    Out->SetNumberField(TEXT("openingsCut"), Solid.Openings);
    Out->SetNumberField(TEXT("genus"), Solid.Genus);
    Out->SetNumberField(TEXT("shells"), Solid.Shells);
    Out->SetNumberField(TEXT("triangles"), Solid.Triangles);
    Out->SetNumberField(TEXT("volumeM3"), Solid.Volume * 1e-6);
    Out->SetNumberField(TEXT("boxVolumeM3"), Solid.BoxVolume * 1e-6);
    Out->SetNumberField(TEXT("extraCm3"), Solid.Extra);
    Out->SetNumberField(TEXT("missingCm3"), Solid.Missing);
    if (!Solid.Asset.IsEmpty()) Out->SetStringField(TEXT("asset"), Solid.Asset);
    if (!Solid.Actor.IsEmpty()) Out->SetStringField(TEXT("actor"), Solid.Actor);
    if (!Solid.Why.IsEmpty()) Out->SetStringField(TEXT("why"), Solid.Why);
    return Out;
}
} // namespace McpFloorPlan
