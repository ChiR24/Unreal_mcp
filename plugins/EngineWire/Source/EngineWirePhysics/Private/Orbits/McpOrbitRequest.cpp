// Copyright (c) 2025 EngineWire Contributors
//
// compile_orbits' and audit_orbits' shared request work (McpOrbitRequest.h). The proof is the expensive part: every pair
// not settled by its apsis annuli is proved in time segments of Taylor models, so it runs on a worker thread, bounded
// three ways (maxDepth halvings per segment, maxSegments over the whole proof, and budgetMs of wall time for the whole
// request, counted from its start), and answers back on the game thread.

#include "Orbits/McpOrbitRequest.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Orbits/McpOrbitDirector.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpOrbit
{
namespace
{
/** How far a body may stand from where it stood when its proof started and still be the level proved (far below any
 *  move, far above the rounding of a location read twice). */
constexpr double StillCm = 0.01;

/** A whole-number option, clamped while it is still a double (no huge value overflows the integer). */
int32 RequestInt(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, double Default, double Lo, double Hi)
{
    const double Value = GetJsonNumberField(Payload, Field, Default);
    return FMath::RoundToInt32(FMath::Clamp(FMath::IsFinite(Value) ? Value : Default, Lo, Hi));
}
} // namespace

UWorld* OrbitWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, bool bChanges)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor world."), TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId,
                                   bChanges ? TEXT("Play started before the call ran: the orbits are compiled into the editor level, only outside Play. Call again once Play has ended.")
                                            : TEXT("Stop Play first: the orbits are read from the editor level."),
                                   bChanges ? TEXT("EDITOR_STATE_MISMATCH") : TEXT("PIE_ACTIVE"));
        return nullptr;
    }
    return World;
}

bool ReadProofOptions(const TSharedPtr<FJsonObject>& Payload, FAuditOptions& Out, FString& Why)
{
    Out.SpanSeconds = GetJsonNumberField(Payload, TEXT("spanSeconds"), 0.0);
    if (!FMath::IsFinite(Out.SpanSeconds) || Out.SpanSeconds < 0.0 || Out.SpanSeconds > MaxSpanSeconds)
    {
        Why = FString::Printf(TEXT("spanSeconds is game seconds from 0 to %.0f (0: one period of the slowest body)."), MaxSpanSeconds);
        return false;
    }
    Out.PositionErrorCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("insertionErrorCm"), 0.0));
    Out.VelocityErrorFraction = FMath::Clamp(GetJsonNumberField(Payload, TEXT("velocityErrorFraction"), 0.0), 0.0, 0.5);
    Out.MaxDepth = RequestInt(Payload, TEXT("maxDepth"), 12.0, 0.0, 20.0);
    Out.MaxSegments = RequestInt(Payload, TEXT("maxSegments"), 20000.0, 1.0, 1000000.0);
    Out.BudgetMs = RequestInt(Payload, TEXT("budgetMs"), 120000.0, 100.0, 600000.0);
    Out.ToleranceCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("toleranceCm"), 1.0));
    return true;
}

TArray<TOptional<TV3<double>>> PlacedOf(const AActor& Director)
{
    TArray<TOptional<TV3<double>>> Out;
    const McpRecipeSteps::FVars V(*Director.GetClass(), &Director);
    for (UObject* Each : V.Objects(Vars::Bodies))
    {
        const AActor* Actor = Cast<AActor>(Each);
        const FVector At = Actor ? Actor->GetActorLocation() : FVector::ZeroVector;
        Out.Add(Actor ? TOptional<TV3<double>>(TV3<double>{At.X, At.Y, At.Z}) : TOptional<TV3<double>>());
    }
    return Out;
}

void ProveOffThread(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action, const FSystem& System, FAuditOptions Options,
                    const McpPhysicsLatent::FDeadline& Deadline, TFunction<void(UEngineWireSubsystem&, const TSharedPtr<FJsonObject>&)> Then)
{
    Options.SpanSeconds *= System.TimeScale;
    McpPhysicsLatent::Run<TSharedPtr<FJsonObject>>(
        Bridge, RequestId, Action, [System, Options, Deadline]() { return AuditSystem(System, Options, Deadline); },
        [Reply = MoveTemp(Then), Deadline](UEngineWireSubsystem& Self, TSharedPtr<FJsonObject>& Audit) {
            Audit->SetNumberField(TEXT("elapsedMs"), FMath::RoundToDouble(Deadline.Spent() * 1000.0));
            Reply(Self, Audit);
        });
}

const AActor* FindProved(const FProved& Proved, FString& Why, FString& Code)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || World != Proved.World.Get())
    {
        Why = TEXT("another level was opened while the proof ran"), Code = TEXT("LEVEL_CHANGED");
        return nullptr;
    }
    const AActor* Again = FindActorByNameInWorldForMcp(World, Proved.Director, true);
    if (!Again || !IsOrbitDirector(*Again->GetClass()))
    {
        Why = TEXT("the director left the level while its proof ran (undone or deleted)"), Code = TEXT("ACTOR_NOT_FOUND");
        return nullptr;
    }
    FSystem Now;
    FString Unread, UnreadCode;
    const TArray<TOptional<TV3<double>>> Standing = PlacedOf(*Again);
    bool bStill = ReadDirector(*Again, Now, Unread, UnreadCode) && SameSystem(Now, Proved.System) && Standing.Num() == Proved.Placed.Num();
    for (int32 Index = 0; bStill && Index < Standing.Num(); ++Index)
    {
        const TOptional<TV3<double>>& Is = Standing[Index];
        const TOptional<TV3<double>>& Was = Proved.Placed[Index];
        bStill = Is.IsSet() == Was.IsSet() && (!Is.IsSet() || Norm(Is.GetValue() - Was.GetValue()) <= StillCm);
    }
    if (!bStill)
    {
        Why = TEXT("the level changed while the proof ran (an undo, an edit or another compile): the director no longer holds the system proved, or a body moved");
        Code = TEXT("LEVEL_CHANGED");
        return nullptr;
    }
    return Again;
}

FString ProofSentence(const TSharedPtr<FJsonObject>& Audit)
{
    const FString Spent = GetJsonStringField(Audit, TEXT("budgetSpent"), TEXT("none"));
    FString Out = GetJsonStringField(Audit, TEXT("verdict"));
    if (Spent != TEXT("none"))
    {
        Out += FString::Printf(TEXT(" (the proof's %s budget ran out after %.0f ms and %.0f segments: raise %s or shorten spanSeconds)"),
                               Spent == TEXT("budgetMs") ? TEXT("time") : TEXT("segment"), GetJsonNumberField(Audit, TEXT("proofMs")),
                               GetJsonNumberField(Audit, TEXT("clearanceSegments")), *Spent);
    }
    return Out;
}
} // namespace McpOrbit
