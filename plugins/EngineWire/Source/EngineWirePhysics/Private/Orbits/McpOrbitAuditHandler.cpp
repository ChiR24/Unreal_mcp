// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_orbits: the director the call means (FindDirector), its system read back as the game will run
// it (ReadDirector: refused when its graph is another recipe's) with where each body's actor stands, then the audit
// (McpOrbitAudit.h) off the game thread within the request's budget. Nothing in the level changes.

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "GameFramework/Actor.h"
#include "Orbits/McpOrbitDirector.h"
#include "Orbits/McpOrbitRequest.h"

namespace McpOrbit
{
bool HandleAuditOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = OrbitWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return true;
    }
    FString Why, Code;
    FAuditOptions Options;
    if (!ReadProofOptions(Payload, Options, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const McpPhysicsLatent::FDeadline Deadline(Options.BudgetMs / 1000.0);
    const AActor* Director = FindDirector(*World, GetJsonStringField(Payload, TEXT("blueprintPath")), GetJsonStringField(Payload, TEXT("actorName")), Why, Code);
    if (!Director)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    FSystem System;
    if (!ReadDirector(*Director, System, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    Options.Placed = PlacedOf(*Director);
    const FString Label = Director->GetActorLabel();
    const int32 Count = System.Bodies.Num();
    ProveOffThread(Bridge, RequestId, TEXT("animation_physics audit_orbits"), System, Options, Deadline,
                   [Socket, RequestId, Label, Count](UEngineWireSubsystem& Self, const TSharedPtr<FJsonObject>& Audit) {
                       Audit->SetStringField(TEXT("director"), Label);
                       McpHandlerUtils::MarkNoAssetsChanged(Audit);
                       Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Orbits audited: %s (%d bodies)."), *ProofSentence(Audit), Count), Audit);
                   });
    return true;
}
} // namespace McpOrbit
