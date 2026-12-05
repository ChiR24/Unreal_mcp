// Copyright (c) 2025 EngineWire Contributors

// What the spatial tools share: a target read from an actor or an asset, a boolean's result written back into a
// dynamic mesh component, and the reply fields every Manifold result carries.

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Materials/MaterialInterface.h"

namespace McpSpatialMeshes
{
TArray<UMaterialInterface*> ComponentMaterials(UDynamicMeshComponent* Component, const McpSpatial::FMesh& Mesh)
{
    int32 Slots = FMath::Max(1, Component->GetNumMaterials());
    for (int32 G : Mesh.TriGroups) Slots = FMath::Max(Slots, G + 1);
    TArray<UMaterialInterface*> Out;
    for (int32 S = 0; S < Slots; ++S) Out.Add(Component->GetMaterial(S));
    return Out;
}

namespace
{
TArray<TSharedPtr<FJsonValue>> IntArrayJson(const TArray<int32>& Values)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (int32 V : Values) Out.Add(MakeShared<FJsonValueNumber>(V));
    return Out;
}

} // namespace

double Rounded(double V)
{
    return FMath::RoundToDouble(V * 1000.0) / 1000.0;
}

void SetCsgFields(const TSharedPtr<FJsonObject>& Result, const FMcpCsgResult& Csg)
{
    Result->SetStringField(TEXT("kernel"), TEXT("manifold"));
    Result->SetBoolField(TEXT("manifold"), Csg.bOk);
    Result->SetNumberField(TEXT("volume"), Rounded(Csg.Boolean.Volume));
    Result->SetNumberField(TEXT("surfaceArea"), Rounded(Csg.Boolean.SurfaceArea));
    Result->SetNumberField(TEXT("genus"), Csg.Boolean.Genus);
    Result->SetNumberField(TEXT("shells"), Csg.Boolean.Shells);
    Result->SetNumberField(TEXT("materialSlots"), FMath::Max(1, Csg.Materials.Num()));
    Result->SetArrayField(TEXT("repairedOperands"), IntArrayJson(Csg.RepairedOperands));
    Result->SetNumberField(TEXT("seconds"), Rounded(Csg.Boolean.Seconds));
}

void WriteBack(UDynamicMeshComponent* Component, UDynamicMesh* Mesh, const FMcpCsgResult& Csg)
{
    const FTransform ToWorld = Component->GetComponentTransform();
    Mesh->EditMesh([&](UE::Geometry::FDynamicMesh3& Out) { McpSpatialMeshes::ToDynamicMesh(Csg.Boolean.Mesh, ToWorld, Out); });
    Component->Modify();
    Component->ConfigureMaterialSet(Csg.Materials);
    Component->NotifyMeshUpdated();
}

McpSpatial::EBoolOp ParseOp(const FString& Name, bool& bOk)
{
    bOk = true;
    const FString Op = Name.ToLower();
    if (Op.IsEmpty() || Op == TEXT("union") || Op == TEXT("add")) return McpSpatial::EBoolOp::Union;
    if (Op == TEXT("subtract") || Op == TEXT("difference")) return McpSpatial::EBoolOp::Difference;
    if (Op == TEXT("intersect") || Op == TEXT("intersection")) return McpSpatial::EBoolOp::Intersection;
    bOk = false;
    return McpSpatial::EBoolOp::Union;
}

/** actorName (any mesh actor) or meshPath (a static mesh asset at the payload's location/rotation/scale). */
bool ReadTargetMesh(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                    const TSharedPtr<FJsonObject>& Payload, McpSpatial::FMesh& OutMesh, FString& OutName, bool bLocalSpace)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"));
    FString Error;
    if (!ActorName.IsEmpty() && !MeshPath.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Name one mesh: an actor (actorName or targetActor) or a static mesh asset (meshPath), not both."), TEXT("INVALID_ARGUMENT"));
        return false;
    }
    if (!ActorName.IsEmpty())
    {
        AActor* Actor = FindActorOfClassForMcp<AActor>(McpHandlerUtils::GetEditorWorld(), ActorName);
        if (!Actor)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Actor not found: %s"), *ActorName), TEXT("ACTOR_NOT_FOUND"));
            return false;
        }
        TArray<UMaterialInterface*> Materials;
        if (!McpSpatialMeshes::ReadActor(Actor, OutMesh, Materials, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("MESH_NOT_FOUND"));
            return false;
        }
        if (bLocalSpace)
        {
            const FTransform ToLocal = Actor->GetActorTransform().Inverse();
            for (FVector3d& P : OutMesh.Positions) P = ToLocal.TransformPosition(P);
        }
        OutName = ActorName;
        return true;
    }
    if (!MeshPath.IsEmpty())
    {
        UStaticMesh* Mesh = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(MeshPath)));
        if (!Mesh)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Static mesh not found: %s"), *MeshPath), TEXT("ASSET_NOT_FOUND"));
            return false;
        }
        if (!McpSpatialMeshes::ReadStaticMesh(Mesh, bLocalSpace ? FTransform::Identity : McpGeometryHandlers::ReadTransformFromPayload(Payload), OutMesh, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("MESH_READ_FAILED"));
            return false;
        }
        OutName = Mesh->GetPathName();
        return true;
    }
    Self->SendAutomationError(Socket, RequestId, TEXT("Give actorName (a placed mesh actor) or meshPath (a static mesh asset)."),
                              TEXT("INVALID_ARGUMENT"));
    return false;
}
} // namespace McpSpatialMeshes

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
