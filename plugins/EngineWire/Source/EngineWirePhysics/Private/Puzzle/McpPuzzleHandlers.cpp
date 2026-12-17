// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_physics_puzzle (and the search compile_physics_puzzle shares, McpPuzzleCompile.cpp). The call
// and the level are read on the game thread (McpPuzzleSpec.cpp) into plain data; the search (McpPuzzleSearch.cpp: the
// moves proven, the elements placed when asked to generate them, the plan, all under the call's one deadline) runs on
// a worker, so the editor keeps drawing and answering other calls while clingo works; the answer comes back on the game
// thread as the request's latent reply. The audit reports and writes nothing.

#include "Puzzle/McpPuzzlePlan.h"

#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpPuzzle
{
UWorld* PuzzleWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the puzzle is read from the editor level.") : TEXT("No editor world."),
                                   World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    return World;
}

bool SearchOffThread(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                     const TCHAR* Action, TFunction<void(UEngineWireSubsystem&, FSearch&)> Then)
{
    UWorld* World = PuzzleWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return true;
    }
    FSpec Spec;
    FAsk Ask;
    bool bGenerate = false;
    FString Why, Code;
    if (!ReadSpec(*World, Payload, Spec, Ask, bGenerate, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpPhysicsLatent::Run<FSearch>(Bridge, RequestId, Action, [Spec, bGenerate, Ask]() { return Search(Spec, bGenerate, Ask); }, MoveTemp(Then));
    return true;
}

bool HandleAuditPuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return SearchOffThread(Bridge, RequestId, Payload, Socket, TEXT("animation_physics audit_physics_puzzle"), [RequestId, Socket](UEngineWireSubsystem& Self, FSearch& S) {
        const TSharedPtr<FJsonObject> Out = Report(S);
        McpHandlerUtils::MarkNoAssetsChanged(Out);
        FString Code;
        const FString Verdict = VerdictOf(S, Code);
        const int32 N = S.Spec.Platforms.Num();
        const bool bFault = S.Plan.Verdict == FPlan::Solvable && !S.Plan.bReplayed;
        const FString Found = bFault ? FString::Printf(TEXT("has a plan of %d steps that failed its replay: %s"), S.Plan.Steps.Num(), *S.Plan.ReplayWhy)
                              : S.Plan.Verdict == FPlan::Solvable   ? FString::Printf(TEXT("is solvable in %d steps"), S.Plan.Steps.Num())
                              : S.Plan.Verdict == FPlan::Unsolvable ? FString::Printf(TEXT("has no solution within %d actions"), S.Spec.Horizon)
                              : S.Plan.Verdict == FPlan::Timeout    ? FString::Printf(TEXT("was not settled within its %g seconds"), S.Spec.BudgetSeconds)
                                                                    : FString::Printf(TEXT("could not be searched: %s"), *S.Plan.Fault);
        const FString Message = S.bGenerate && S.Made.Outcome != FGenerated::Placed
                                    ? FString::Printf(TEXT("No puzzle was placed on %d platforms (%s: %s); nothing written."), N, *Verdict, *S.Made.Why)
                                    : FString::Printf(TEXT("Puzzle on %d platforms %s (nothing written)."), N, *Found);
        Self.SendAutomationResponse(Socket, RequestId, true, Message, Out);
    });
}
} // namespace McpPuzzle
