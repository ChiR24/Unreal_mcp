#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

namespace McpGeometryHandlers
{
namespace
{
// Iterative Laplacian smoothing; smooth and relax differ only in their defaults. `strength` is the step.
bool ApplySmoothing(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                    TSharedPtr<FMcpBridgeWebSocket> Socket, int32 DefaultIterations, double DefaultStep,
                    const TCHAR* Message)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    // At most 1000 passes: any count above ran in full on the game thread.
    const int32 Iterations = FMath::Min(GetJsonIntField(Payload, TEXT("iterations"), DefaultIterations), 1000);
    const double Step = GetJsonNumberField(Payload, TEXT("strength"), DefaultStep);
    // The engine returns without a change for either: the reply said the smoothing was applied.
    if (Iterations < 1 || Step <= 0.0)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("iterations must be at least 1 and strength above 0. Nothing was changed."),
                                  TEXT("INVALID_ARGUMENT"));
        return true;
    }

    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;

    FGeometryScriptIterativeMeshSmoothingOptions SmoothOptions;
    SmoothOptions.NumIterations = Iterations;
    SmoothOptions.Alpha = Step;
    UGeometryScriptLibrary_MeshDeformFunctions::ApplyIterativeSmoothingToMesh(Target->Mesh, FGeometryScriptMeshSelection(), SmoothOptions, nullptr);
    RecomputeMeshNormals(Target->Mesh); // the engine's smoothing leaves the normals of the old shape
    Target->Component->NotifyMeshUpdated();

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetNumberField(TEXT("iterations"), Iterations);
    Result->SetNumberField(TEXT("strength"), Step);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
}

bool HandleSmooth(UEngineWireSubsystem* Self, const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return ApplySmoothing(Self, RequestId, Payload, Socket, 10, 0.2, TEXT("Smooth applied"));
}

bool HandleRelax(UEngineWireSubsystem* Self, const FString& RequestId,
                        const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return ApplySmoothing(Self, RequestId, Payload, Socket, 3, 0.5, TEXT("Relax applied"));
}

bool HandleStretch(UEngineWireSubsystem* Self, const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const double Factor = GetJsonNumberField(Payload, TEXT("strength"), 1.5);

    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;

    FVector ScaleVec = FVector::OneVector;
    ScaleVec[AxisIndexFromPayload(Payload)] = Factor;
    ScaleMesh(Target->Mesh, ScaleVec);
    Target->Component->NotifyMeshUpdated();

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetStringField(TEXT("axis"), GetJsonStringField(Payload, TEXT("axis"), TEXT("Z")).ToUpper());
    Result->SetNumberField(TEXT("factor"), Factor);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Stretch applied"), Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
