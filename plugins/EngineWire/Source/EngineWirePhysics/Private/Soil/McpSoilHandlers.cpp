// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_soil_sinkage and compile_soil_sinkage (McpSoil.h). The audit reads the call
// (McpSoilSpec.cpp), proves each body's sinkage over the soil box (McpSoilProof.cpp) and reports, writing nothing. The
// compile refuses a proof at fault, a body that may sink without bound and one too stiff to settle under a per-frame
// force; then it plans its writes, refusing before the first (McpSoilCompile.cpp), and writes the director
// (McpSoilRecipe.cpp), the soil's material and the level's soil (McpSoilBuild.cpp) and keeps a Play test: each body
// comes to rest inside its proven sinkage, and the rut under it is as deep.

#include "Soil/McpSoilDirector.h"

#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpSoil
{
namespace
{
TSharedPtr<FJsonObject> ReadAndProve(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
                                     UWorld*& World, FSpec& Spec, TArray<FSinkage>& Sink)
{
    World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the soil is read from the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    FString Why, Code;
    if (!ReadSpec(*World, Payload, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return nullptr;
    }
    for (const FBody& B : Spec.Bodies)
    {
        Sink.Add(Prove(Spec, B));
    }
    return Report(Spec, Sink);
}
} // namespace

bool HandleAuditSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = nullptr;
    FSpec Spec;
    TArray<FSinkage> Sink;
    const TSharedPtr<FJsonObject> Out = ReadAndProve(Bridge, RequestId, Socket, Payload, World, Spec, Sink);
    if (Out)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Out);
        Bridge.SendAutomationResponse(Socket, RequestId, true,
                                      FString::Printf(TEXT("Sinkage %s for %d bodies on %s (nothing written)."), *GetJsonStringField(Out, TEXT("verdict")), Spec.Bodies.Num(), *Spec.Soil.Name), Out);
    }
    return true;
}

bool HandleCompileSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = nullptr;
    FSpec Spec;
    TArray<FSinkage> Sink;
    const TSharedPtr<FJsonObject> Report = ReadAndProve(Bridge, RequestId, Socket, Payload, World, Spec, Sink);
    if (!Report)
    {
        return true;
    }
    const FString Verdict = GetJsonStringField(Report, TEXT("verdict"));
    if (Verdict != TEXT("proven") || !Report->GetBoolField(TEXT("settlesInGame")))
    {
        const bool bFault = Verdict == TEXT("fault"), bUnbounded = Verdict == TEXT("unbounded");
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      bFault ? TEXT("A sampled soil sank a body outside the proven interval; nothing was written.")
                                      : bUnbounded ? TEXT("A body may sink past its axle or through the soil's depth (see bodies[].why); nothing was written.")
                                                   : TEXT("A body would ring instead of settling under a per-frame soil force (settleRateRadS too high): give it more mass or a softer soil; nothing was written."),
                                      Report, bFault ? TEXT("PROOF_FAULT") : bUnbounded ? TEXT("SOIL_UNBOUNDED") : TEXT("SOIL_TOO_STIFF"));
        return true;
    }
    FSoilPlan Plan;
    FString Why, Code;
    if (!PlanSoil(*World, Payload, Spec, Plan, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why, Report, Code);
        return true;
    }
    CompileSoil(Bridge, RequestId, Socket, Payload, *World, Plan, Spec, Sink, Report);
    return true;
}
} // namespace McpSoil
