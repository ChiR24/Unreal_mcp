// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpSpatialMeshes
{
namespace
{
void Append(McpSpatial::FMesh& Into, McpSpatial::FMesh Part, int32 GroupOffset)
{
    // The parts of one actor may carry different UV channel counts: all are padded to the widest.
    if (Part.NumCornerProps > Into.NumCornerProps) WidenUvLayers(Into, UvLayersOf(Part));
    if (Into.NumCornerProps > Part.NumCornerProps) WidenUvLayers(Part, UvLayersOf(Into));
    const int32 Base = Into.Positions.Num();
    Into.Positions.Append(Part.Positions);
    for (int32 I : Part.Indices) Into.Indices.Add(Base + I);
    Into.CornerProps.Append(Part.CornerProps);
    for (int32 T = 0; T < Part.NumTriangles(); ++T) Into.TriGroups.Add(GroupOffset + (Part.TriGroups.IsValidIndex(T) ? Part.TriGroups[T] : 0));
}
} // namespace

bool ReadStaticMesh(UStaticMesh* Mesh, const FTransform& ToWorld, McpSpatial::FMesh& Out, FString& OutError)
{
    if (!Mesh)
    {
        OutError = TEXT("no static mesh");
        return false;
    }
    UDynamicMesh* Copy = NewObject<UDynamicMesh>(GetTransientPackage());
    FMcpGeometryScriptOutcome Outcome = EGeometryScriptOutcomePins::Failure;
    McpHandlerUtils::NoteMeshSource(Mesh);
    UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromStaticMesh(Mesh, Copy, FGeometryScriptCopyMeshFromAssetOptions(),
                                                                       FGeometryScriptMeshReadLOD(), Outcome);
    if (Outcome != EGeometryScriptOutcomePins::Success)
    {
        OutError = FString::Printf(TEXT("could not read the geometry of %s"), *Mesh->GetPathName());
        return false;
    }
    Copy->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Dyn) { Out = FromDynamicMesh(Dyn, ToWorld); });
    // The editable copy is let go at once, not when the garbage collector next runs: a read holds only what it returns.
    Copy->Reset();
    return true;
}

bool ReadActor(AActor* Actor, McpSpatial::FMesh& Out, TArray<UMaterialInterface*>& OutMaterials, FString& OutError)
{
    Out = McpSpatial::FMesh();
    Out.NumCornerProps = PropsFor(0);
    Out.NormalProp = NormalProp;
    OutMaterials.Reset();
    if (!Actor)
    {
        OutError = TEXT("no actor");
        return false;
    }
    TInlineComponentArray<UDynamicMeshComponent*> DynamicComponents(Actor);
    for (UDynamicMeshComponent* Component : DynamicComponents)
    {
        UDynamicMesh* Dyn = Component ? Component->GetDynamicMesh() : nullptr;
        if (!Dyn) continue;
        McpSpatial::FMesh Part;
        Dyn->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Part = FromDynamicMesh(M, Component->GetComponentTransform()); });
        int32 Slots = 1;
        for (int32 G : Part.TriGroups) Slots = FMath::Max(Slots, G + 1);
        const int32 Offset = OutMaterials.Num();
        for (int32 S = 0; S < Slots; ++S) OutMaterials.Add(Component->GetMaterial(S));
        Append(Out, Part, Offset);
    }
    TInlineComponentArray<UStaticMeshComponent*> StaticComponents(Actor);
    for (UStaticMeshComponent* Component : StaticComponents)
    {
        UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
        if (!Mesh) continue;
        McpSpatial::FMesh Local;
        if (!ReadStaticMesh(Mesh, FTransform::Identity, Local, OutError)) return false;
        const int32 Offset = OutMaterials.Num();
        const int32 Slots = FMath::Max(1, Mesh->GetStaticMaterials().Num());
        for (int32 S = 0; S < Slots; ++S) OutMaterials.Add(Component->GetMaterial(S));
        TArray<FTransform> Placements;
        if (UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Component))
        {
            for (int32 I = 0; I < Instanced->GetInstanceCount(); ++I)
            {
                FTransform T;
                if (Instanced->GetInstanceTransform(I, T, true)) Placements.Add(T);
            }
        }
        else
        {
            Placements.Add(Component->GetComponentTransform());
        }
        for (const FTransform& T : Placements)
        {
            McpSpatial::FMesh Placed = Local;
            const bool bMirror = Mirrors(T);
            for (FVector3d& P : Placed.Positions) P = T.TransformPosition(P);
            for (int32 C = 0; C < Placed.NumTriangles() * 3; ++C)
            {
                double* Props = &Placed.CornerProps[C * Placed.NumCornerProps];
                const FVector3d N = WorldNormal(T, FVector3d(Props[0], Props[1], Props[2]));
                Props[0] = N.X;
                Props[1] = N.Y;
                Props[2] = N.Z;
            }
            if (bMirror)
            {
                for (int32 Tri = 0; Tri < Placed.NumTriangles(); ++Tri)
                {
                    Swap(Placed.Indices[Tri * 3 + 1], Placed.Indices[Tri * 3 + 2]);
                    for (int32 K = 0; K < Placed.NumCornerProps; ++K)
                        Swap(Placed.CornerProps[(Tri * 3 + 1) * Placed.NumCornerProps + K], Placed.CornerProps[(Tri * 3 + 2) * Placed.NumCornerProps + K]);
                }
            }
            Append(Out, Placed, Offset);
        }
    }
    if (Out.NumTriangles() == 0)
    {
        OutError = FString::Printf(TEXT("%s has no static or dynamic mesh geometry"), *Actor->GetActorLabel());
        return false;
    }
    return true;
}

} // namespace McpSpatialMeshes

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
