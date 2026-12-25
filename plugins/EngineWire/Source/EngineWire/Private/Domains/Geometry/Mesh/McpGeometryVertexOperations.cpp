#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "DynamicMesh/MeshNormals.h"

namespace McpGeometryHandlers
{
bool HandleAppendVertex(UEngineWireSubsystem* Self, const FString& RequestId,
                               const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const FVector Position = ExtractVectorField(Payload, TEXT("position"), FVector::ZeroVector);
    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;

    const int32 VertexIndex = Target->Mesh->GetMeshRef().AppendVertex(UE::Geometry::FVertexInfo(Position));
    Target->Component->NotifyMeshUpdated();

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetNumberField(TEXT("vertexIndex"), VertexIndex);
    Result->SetNumberField(TEXT("vertexCount"), Target->Mesh->GetMeshRef().VertexCount());
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Vertex appended"), Result);
    return true;
}

// get/set_vertex_position: the target mesh and a vertex id that exists on it; unset after replying otherwise.
static TOptional<FMcpGeometryTarget> ResolveVertex(UEngineWireSubsystem* Self, const FString& RequestId,
                                                   const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                                   int32& OutVertexIndex)
{
    OutVertexIndex = GetJsonIntField(Payload, TEXT("vertexIndex"), -1);
    TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, GetJsonStringField(Payload, TEXT("actorName")), Socket);
    if (Target && !Target->Mesh->GetMeshRef().IsVertex(OutVertexIndex))
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("Invalid vertex index: %d (the dynamic mesh has %d vertices; build or import geometry first)"),
                            OutVertexIndex, Target->Mesh->GetMeshRef().VertexCount()), TEXT("INVALID_VERTEX"));
        return {};
    }
    return Target;
}

static bool SendVertexPosition(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                               const TSharedPtr<FJsonObject>& Payload, int32 VertexIndex, const FVector& Position, const TCHAR* Message)
{
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), GetJsonStringField(Payload, TEXT("actorName")));
    Result->SetNumberField(TEXT("vertexIndex"), VertexIndex);
    Result->SetObjectField(TEXT("position"), McpHandlerUtils::VectorToJson(Position));
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}

bool HandleGetVertexPosition(UEngineWireSubsystem* Self, const FString& RequestId,
                                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    int32 VertexIndex = INDEX_NONE;
    const TOptional<FMcpGeometryTarget> Target = ResolveVertex(Self, RequestId, Payload, Socket, VertexIndex);
    if (!Target) return true;
    return SendVertexPosition(Self, RequestId, Socket, Payload, VertexIndex,
                              FVector(Target->Mesh->GetMeshRef().GetVertex(VertexIndex)), TEXT("Vertex position retrieved"));
}

bool HandleSetVertexPosition(UEngineWireSubsystem* Self, const FString& RequestId,
                                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    int32 VertexIndex = INDEX_NONE;
    const TOptional<FMcpGeometryTarget> Target = ResolveVertex(Self, RequestId, Payload, Socket, VertexIndex);
    if (!Target) return true;
    const FVector Position = ExtractVectorField(Payload, TEXT("position"), FVector::ZeroVector);
    UE::Geometry::FDynamicMesh3& Moved = Target->Mesh->GetMeshRef();
    Moved.SetVertex(VertexIndex, Position);
    // The faces round it have turned: their normals turn with them, and every other normal of the mesh stays as it is.
    if (UE::Geometry::FDynamicMeshNormalOverlay* Normals = Moved.HasAttributes() ? Moved.Attributes()->PrimaryNormals() : nullptr)
    {
        TSet<int32> Around;
        for (const int32 Triangle : Moved.VtxTrianglesItr(VertexIndex))
        {
            const UE::Geometry::FIndex3i Corners = Normals->GetTriangle(Triangle); // -1 each where the triangle has none
            Around.Append({Corners.A, Corners.B, Corners.C});
        }
        Around.Remove(INDEX_NONE);
        for (const int32 Normal : Around)
        {
            Normals->SetElement(Normal, FVector3f(UE::Geometry::FMeshNormals::ComputeOverlayNormal(Moved, Normals, Normal)));
        }
    }
    Target->Component->NotifyMeshUpdated();
    return SendVertexPosition(Self, RequestId, Socket, Payload, VertexIndex, Position, TEXT("Vertex position set"));
}

} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
