// Copyright (c) 2025 EngineWire Contributors
//
// compile_orbits' and audit_orbits' shared request work (McpOrbitRequest.h). The proof is the expensive part: every pair
// not settled by its apsis annuli is proved in time segments of Taylor models, so it runs on a worker thread, bounded
// three ways (maxDepth halvings per segment, maxSegments over the whole proof, and budgetMs of wall time for the whole
// request, counted from its start), and answers back on the game thread.

#include "Orbits/McpOrbitRequest.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Actor.h"
#include "Orbits/McpOrbitDirector.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpOrbit
{
namespace
{
/** A whole-number option, clamped while it is still a double (no huge value overflows the integer). */
int32 RequestInt(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, double Default, double Lo, double Hi)
{
    const double Value = GetJsonNumberField(Payload, Field, Default);
    return FMath::RoundToInt32(FMath::Clamp(FMath::IsFinite(Value) ? Value : Default, Lo, Hi));
}
} // namespace

UWorld* OrbitWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the orbits are read from the editor level.") : TEXT("No editor world."),
                                   World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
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
