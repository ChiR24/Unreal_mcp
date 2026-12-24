#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Core/Compatibility/McpCompiledFeatures.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

namespace McpGeometryHandlers
{
#if MCP_HAS_GEOMETRY_SCRIPT_COLLISION
MCP_COMPILED_FEATURE(GEOMETRY_COLLISION)
// Generates simple collision from the mesh onto its component; returns the resulting shape count.
static int32 ApplyMeshCollision(UDynamicMesh* Mesh, UDynamicMeshComponent* DMC, EGeometryScriptCollisionGenerationMethod Method, int32 MaxHulls)
{
    FGeometryScriptCollisionFromMeshOptions CollisionOptions;
    CollisionOptions.bEmitTransaction = false;
    CollisionOptions.Method = Method;
    CollisionOptions.MaxConvexHullsPerMesh = MaxHulls;
    UGeometryScriptLibrary_CollisionFunctions::SetDynamicMeshCollisionFromMesh(Mesh, DMC, CollisionOptions, nullptr);
    return UGeometryScriptLibrary_CollisionFunctions::GetSimpleCollisionShapeCount(
        UGeometryScriptLibrary_CollisionFunctions::GetSimpleCollisionFromComponent(DMC, nullptr));
}
#endif

#if MCP_HAS_GEOMETRY_SCRIPT_COLLISION
// Collision asked for and none made is a failure, not "Collision generated" with a shapeCount of 0.
static bool SendNoShapes(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& ActorName, int32 Triangles)
{
    Self->SendAutomationError(Socket, RequestId, Triangles == 0
        ? FString::Printf(TEXT("%s's mesh has no triangles, so there is nothing to make collision from; nothing was changed."), *ActorName)
        : FString::Printf(TEXT("No collision shape came out of %s's %d triangles: the actor has no simple collision now. Try another collisionType (box, convex)."), *ActorName, Triangles),
        TEXT("NO_COLLISION_SHAPES"));
    return true;
}
#endif

bool HandleGenerateCollision(UEngineWireSubsystem* Self, const FString& RequestId,
                                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bComplex)
{
    // generate_complex_collision is convex decomposition into maxHullCount (or its own hullCount) hulls.
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const FString CollisionType = bComplex ? TEXT("convex_decomposition") : GetJsonStringField(Payload, TEXT("collisionType"), TEXT("convex"));

    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;

#if MCP_HAS_GEOMETRY_SCRIPT_COLLISION
    EGeometryScriptCollisionGenerationMethod Method = EGeometryScriptCollisionGenerationMethod::MinVolumeShapes;
    int32 MaxHulls = 1;
    if (CollisionType == TEXT("box")) Method = EGeometryScriptCollisionGenerationMethod::AlignedBoxes;
    else if (CollisionType == TEXT("sphere")) Method = EGeometryScriptCollisionGenerationMethod::MinimalSpheres;
    else if (CollisionType == TEXT("capsule")) Method = EGeometryScriptCollisionGenerationMethod::Capsules;
    else if (CollisionType == TEXT("convex")) Method = EGeometryScriptCollisionGenerationMethod::ConvexHulls;
    else if (CollisionType == TEXT("convex_decomposition"))
    {
        Method = EGeometryScriptCollisionGenerationMethod::ConvexHulls;
        MaxHulls = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxHullCount"), bComplex ? GetJsonIntField(Payload, TEXT("hullCount"), 8) : 8), 1, 64);
    }
    else
    {
        // An unknown type used to fall back to MinVolumeShapes while being echoed back as applied.
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("Unknown collisionType '%s'; use box, sphere, capsule, convex or convex_decomposition."), *CollisionType), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const int32 Triangles = Target->Mesh->GetTriangleCount();
    const int32 ShapeCount = Triangles > 0 ? ApplyMeshCollision(Target->Mesh, Target->Component, Method, MaxHulls) : 0;
    if (ShapeCount == 0) return SendNoShapes(Self, RequestId, Socket, ActorName, Triangles);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetStringField(TEXT("collisionType"), CollisionType);
    Result->SetNumberField(TEXT("shapeCount"), ShapeCount);
    McpHandlerUtils::AddVerification(Result, Target->Actor);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Collision generated"), Result);
#else
    Self->SendAutomationError(Socket, RequestId, TEXT("Collision generation requires UE 5.4+"), TEXT("VERSION_NOT_SUPPORTED"));
#endif
    return true;
}

bool HandleSimplifyCollision(UEngineWireSubsystem* Self, const FString& RequestId,
                                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const double SimplificationFactor = GetJsonNumberField(Payload, TEXT("simplificationFactor"), 0.5);
    const int32 TargetHullCount = GetJsonIntField(Payload, TEXT("targetHullCount"), 4);

    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;
    auto [TargetActor, DMC, Mesh] = *Target;

#if MCP_HAS_GEOMETRY_SCRIPT_COLLISION
    FGeometryScriptSimplifyMeshOptions SimplifyOptions;
    SimplifyOptions.Method = EGeometryScriptRemoveMeshSimplificationType::StandardQEM;
    SimplifyOptions.bAllowSeamCollapse = true;
    // Simplify a COPY: decimating the component mesh itself used to wreck the render geometry too.
    const int32 CurrentTris = Mesh->GetTriangleCount();
    if (CurrentTris == 0) return SendNoShapes(Self, RequestId, Socket, ActorName, 0);
    UDynamicMesh* CollisionSource = NewObject<UDynamicMesh>(GetTransientPackage());
    CollisionSource->SetMesh(Mesh->GetMeshRef());
    UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToTriangleCount(
        CollisionSource, FMath::Max(4, static_cast<int32>(CurrentTris * SimplificationFactor)), SimplifyOptions, nullptr);
    const int32 ShapeCount = ApplyMeshCollision(CollisionSource, DMC, EGeometryScriptCollisionGenerationMethod::ConvexHulls, FMath::Clamp(TargetHullCount, 1, 16));
    if (ShapeCount == 0) return SendNoShapes(Self, RequestId, Socket, ActorName, CurrentTris);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetNumberField(TEXT("collisionSourceTriangles"), CollisionSource->GetTriangleCount());
    Result->SetNumberField(TEXT("renderTriangles"), Mesh->GetTriangleCount());
    Result->SetNumberField(TEXT("shapeCount"), ShapeCount);
    McpHandlerUtils::AddVerification(Result, TargetActor);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Collision simplified"), Result);
#else
    Self->SendAutomationError(Socket, RequestId, TEXT("Collision simplification requires UE 5.4+"), TEXT("VERSION_NOT_SUPPORTED"));
#endif
    return true;
}

} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
