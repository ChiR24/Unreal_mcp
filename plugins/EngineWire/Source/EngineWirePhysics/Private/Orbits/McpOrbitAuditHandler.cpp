// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_orbits: the director the call means (FindDirector), its system read back as the game will run
// it (ReadDirector: refused when its graph is another recipe's) with where each body's actor stands, then the audit
// (McpOrbitAudit.h) off the game thread within the request's budget. The reply finds the director again and answers
// only for the system the level still holds (FindProved). Nothing in the level changes.

#include "Engine/World.h"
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
    UWorld* World = OrbitWorld(Bridge, RequestId, Socket, false);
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
    FProved Proved;
    if (!ReadDirector(*Director, Proved.System, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    Proved.World = World;
    Proved.Director = Director->GetPathName();
    Proved.Placed = Options.Placed = PlacedOf(*Director);
    ProveOffThread(Bridge, RequestId, TEXT("animation_physics audit_orbits"), Proved.System, Options, Deadline,
                   [Socket, RequestId, Proved](UEngineWireSubsystem& Self, const TSharedPtr<FJsonObject>& Audit) {
                       FString Lost, LostCode;
                       const AActor* Again = FindProved(Proved, Lost, LostCode);
                       if (!Again)
                       {
                           Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Not audited: %s. Audit it again."), *Lost), LostCode);
                           return;
                       }
                       Audit->SetStringField(TEXT("director"), Again->GetActorLabel());
                       McpHandlerUtils::MarkNoAssetsChanged(Audit);
                       Self.SendAutomationResponse(Socket, RequestId, true,
                                                   FString::Printf(TEXT("Orbits audited: %s (%d bodies)."), *ProofSentence(Audit), Proved.System.Bodies.Num()), Audit);
                   });
    return true;
}
} // namespace McpOrbit
