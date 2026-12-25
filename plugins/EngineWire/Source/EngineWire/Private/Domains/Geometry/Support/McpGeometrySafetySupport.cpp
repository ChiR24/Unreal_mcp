#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Foundation/Diagnostics/McpLowMemory.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

namespace McpGeometryHandlers
{
UE::Geometry::FDynamicMeshUVOverlay* EnsureUvLayerOrReply(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                                          UDynamicMesh* Mesh, int32 Channel)
{
    if (Channel < 0 || Channel > 7)
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("uvChannel must be 0 to 7; got %d. Nothing was changed."), Channel), TEXT("INVALID_ARGUMENT"));
        return nullptr;
    }
    UE::Geometry::FDynamicMesh3& EditMesh = Mesh->GetMeshRef();
    if (!EditMesh.HasAttributes())
    {
        EditMesh.EnableAttributes();
    }
    if (EditMesh.Attributes()->NumUVLayers() <= Channel)
    {
        EditMesh.Attributes()->SetNumUVLayers(Channel + 1);
    }
    return EditMesh.Attributes()->GetUVLayer(Channel);
}

UE::Geometry::FDynamicMeshUVOverlay* ExistingUvLayerOrReply(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                                            UDynamicMesh* Mesh, int32 Channel)
{
    if (Channel < 0 || Channel > 7)
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("uvChannel must be 0 to 7; got %d. Nothing was changed."), Channel), TEXT("INVALID_ARGUMENT"));
        return nullptr;
    }
    const UE::Geometry::FDynamicMesh3& EditMesh = Mesh->GetMeshRef();
    const int32 Layers = EditMesh.HasAttributes() ? EditMesh.Attributes()->NumUVLayers() : 0;
    if (Channel >= Layers)
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("The mesh has no UV channel %d (it has %d). Nothing was changed."), Channel, Layers), TEXT("UV_CHANNEL_MISSING"));
        return nullptr;
    }
    return Mesh->GetMeshRef().Attributes()->GetUVLayer(Channel);
}

bool GuardMeshBudget(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                     int64 EstimatedTriangles, const TCHAR* OpName)
{
    // Starting a heavy mesh op on a starved system can take the editor (and unsaved work) down.
    const FString Low = McpLowMemory::Refusal(OpName);
    if (!Low.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, Low, TEXT("MEMORY_PRESSURE"));
        return false;
    }
    if (EstimatedTriangles > MAX_TRIANGLES_PER_DYNAMIC_MESH)
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("%s would produce ~%lld triangles (max %d)."), OpName, EstimatedTriangles, MAX_TRIANGLES_PER_DYNAMIC_MESH),
            TEXT("POLYGON_LIMIT_EXCEEDED"));
        return false;
    }
    return true;
}

int32 DeformVertices(UDynamicMesh* Mesh, TFunctionRef<FVector(const FVector&)> Move)
{
    int32 Moved = 0;
    Mesh->EditMesh([&](UE::Geometry::FDynamicMesh3& EditMesh)
    {
        for (int32 VID : EditMesh.VertexIndicesItr())
        {
            const FVector Before(EditMesh.GetVertex(VID));
            const FVector After = Move(Before);
            if (!After.Equals(Before, 0.0))
            {
                EditMesh.SetVertex(VID, FVector3d(After));
                ++Moved;
            }
        }
    });
    return Moved;
}

void RecomputeMeshNormals(UDynamicMesh* Mesh, const FGeometryScriptCalculateNormalsOptions& Options)
{
#if MCP_RECOMPUTE_NORMALS_TAKES_DEFER_NOTIFICATIONS
    UGeometryScriptLibrary_MeshNormalsFunctions::RecomputeNormals(Mesh, Options, false, nullptr);
#else
    UGeometryScriptLibrary_MeshNormalsFunctions::RecomputeNormals(Mesh, Options, nullptr);
#endif
}

bool LacksNormals(const UDynamicMesh* Mesh)
{
    const UE::Geometry::FDynamicMesh3& Read = Mesh->GetMeshRef();
    const UE::Geometry::FDynamicMeshNormalOverlay* Normals = Read.HasAttributes() ? Read.Attributes()->PrimaryNormals() : nullptr;
    if (!Normals)
    {
        return true;
    }
    for (const int32 Triangle : Read.TriangleIndicesItr())
    {
        if (!Normals->IsSetTriangle(Triangle))
        {
            return true;
        }
    }
    return false;
}

int32 ClampSegments(int32 Value, int32 Default)
{
    return FMath::Clamp(Value <= 0 ? Default : Value, 1, MAX_SEGMENTS);
}

int32 DeclaredSegments(const TSharedPtr<FJsonObject>& Payload, std::initializer_list<const TCHAR*> Names, int32 Default)
{
    for (const TCHAR* Name : Names)
    {
        if (Payload->HasField(Name))
        {
            return ClampSegments(GetJsonIntField(Payload, Name, Default), Default);
        }
    }
    return ClampSegments(Default, Default);
}

double ClampDimension(double Value, double Default)
{
    if (Value <= 0.0) Value = Default;
    return FMath::Clamp(Value, MIN_DIMENSION, MAX_DIMENSION);
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
