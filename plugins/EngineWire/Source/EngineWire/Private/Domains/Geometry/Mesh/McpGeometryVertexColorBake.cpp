// McpGeometryVertexColorBake.cpp — bake_vertex_colors: AO, edge, cavity and height masks into vertex colours.
//
// Every channel is a mask in 0..1, white where it has no effect, so a mesh that was never baked and a mesh whose
// masks are all quiet read the same in a material's VertexColor node:
//   R  ambient occlusion: 1 open, 0 fully occluded (hemisphere rays against the mesh's own AABB tree)
//   G  1 - convex edge: 1 on flat or concave surface, lower along an outward fold such as a rim or corner
//   B  1 - concave cavity: 1 on flat or convex surface, lower in a crease or crevice
//   A  height: 0 at the bottom of the bounds, 1 at the top, along the mesh's local Z
// The colours go into the mesh's primary colour overlay, the one the static-mesh conversion reads. Geometry
// Script converts with bTransformVtxColorsSRGBToLinear on (UE 5.1 and later), which cancels the sRGB encoding
// the static-mesh build applies, so the byte a vertex ends up with is the mask times 255.
#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"

namespace McpGeometryHandlers
{
static constexpr int32 MaxBakeBlurIterations = 16;
// Above this share of the surface in triangles longer than the occlusion reach, the reply warns (McpMeshMasks::FBaked).
static constexpr double CoarseShareWarning = 0.25;

bool HandleBakeVertexColors(UEngineWireSubsystem* Self, const FString& RequestId,
                            const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const int32 Blur = FMath::Clamp(GetJsonIntField(Payload, TEXT("blurIterations"), 1), 0, MaxBakeBlurIterations);
    const double CurvatureScale = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("curvatureScale"), 1.0));
    if (Payload->HasField(TEXT("aoDistance")) && !(GetJsonNumberField(Payload, TEXT("aoDistance"), 0.0) > 0.0))
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("aoDistance must be a positive number of centimetres."), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;
    if (Target->Mesh->GetTriangleCount() == 0)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("The mesh has no triangles to bake."), TEXT("MESH_EMPTY"));
        return true;
    }
    if (!GuardMeshBudget(Self, RequestId, Socket, 0, TEXT("Bake vertex colors"))) return true;

    McpMeshMasks::FSettings Settings;
    Settings.Rays = GetJsonIntField(Payload, TEXT("aoRays"), Settings.Rays);
    Settings.Distance = GetJsonNumberField(Payload, TEXT("aoDistance"), 0.0);
    Settings.CurvatureScale = CurvatureScale;
    Settings.Blur = Blur;
    McpMeshMasks::FBaked Baked;
    int32 VertexCount = 0;
    Target->Mesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Source)
    {
        VertexCount = Source.VertexCount();
        Baked = McpMeshMasks::Bake(Source, Settings);
    });
    Target->Mesh->EditMesh([&Baked](UE::Geometry::FDynamicMesh3& EditMesh) { McpMeshMasks::Put(EditMesh, Baked.Colors); });
    Target->Component->NotifyMeshUpdated();

    TSharedPtr<FJsonObject> Averages = McpHandlerUtils::CreateResultObject();
    Averages->SetNumberField(TEXT("r"), Baked.Mean.X);
    Averages->SetNumberField(TEXT("g"), Baked.Mean.Y);
    Averages->SetNumberField(TEXT("b"), Baked.Mean.Z);
    Averages->SetNumberField(TEXT("a"), Baked.Mean.W);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetNumberField(TEXT("vertexCount"), VertexCount);
    Result->SetNumberField(TEXT("aoRays"), Baked.Rays);
    Result->SetNumberField(TEXT("aoDistance"), Baked.Distance);
    Result->SetNumberField(TEXT("curvatureScale"), CurvatureScale);
    Result->SetNumberField(TEXT("blurIterations"), Blur);
    Result->SetObjectField(TEXT("averages"), Averages);
    Result->SetStringField(TEXT("channels"), TEXT("r ambient occlusion (1 open), g 1 minus convex edge, b 1 minus concave cavity, a height (0 bottom, 1 top); white means no effect except in height"));
    Result->SetNumberField(TEXT("coarseShare"), McpRoundTo(Baked.CoarseShare, 100.0));
    if (Baked.CoarseShare > CoarseShareWarning)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(
            TEXT("%.0f%% of the surface lies in triangles longer than aoDistance (%.0f cm): each takes its masks from its three corners, "
                 "so a large flat face reads as dark or as edged as the places it meets its neighbours. Add vertices inside the large "
                 "faces (loop_cut) and bake again."), Baked.CoarseShare * 100.0, Baked.Distance));
    }
    McpHandlerUtils::AddVerification(Result, Target->Actor);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Vertex colours baked"), Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
