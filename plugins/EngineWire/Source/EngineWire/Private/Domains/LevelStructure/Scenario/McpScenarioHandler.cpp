// Copyright (c) 2025 EngineWire Contributors
//
// generate_scenario's handler (McpScenario.h): the scenario read (inline or from its file) and posed, each variant's
// ground traced on the game thread, the variants solved on a worker within budgetMs, and the reply sent back on the
// game thread (McpScenarioJob.h).

#include "Domains/LevelStructure/Scenario/McpScenarioJob.h"

#include "Algo/Accumulate.h"
#include "Async/Async.h"
#include "Editor.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpScenario
{
namespace
{
constexpr int32 MaxInstances = 500;
constexpr double MinSolveSeconds = 0.05; // less than this left, a variant is not tried
} // namespace

bool HandleGenerateScenario(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    const auto Refuse = [&](const FString& Message, const TCHAR* Code)
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    const TSharedPtr<FJsonObject>* Inline = nullptr;
    const FString File = GetJsonStringField(Payload, TEXT("scenarioFile"));
    if (Payload->TryGetObjectField(TEXT("scenario"), Inline) == !File.IsEmpty())
    {
        return Refuse(TEXT("Give a scenario inline (scenario) or by its file name (scenarioFile), one of the two."), TEXT("INVALID_ARGUMENT"));
    }
    const TSharedPtr<FJsonObject> Json = Inline ? *Inline : Load(File);
    if (!Json.IsValid())
    {
        return Refuse(FString::Printf(TEXT("No scenario file '%s' under Saved/EngineWire/Scenarios (save one with saveAs)."), *File), TEXT("NOT_FOUND"));
    }
    FSpec Spec;
    FString Error;
    if (!Parse(Json, Spec, Error))
    {
        return Refuse(Error, TEXT("INVALID_ARGUMENT"));
    }
    const int32 Most = Algo::Accumulate(Spec.Objects, 0, [](int32 Sum, const FObject& Object) { return Sum + Object.CountMax(); });
    if (Most > MaxInstances)
    {
        return Refuse(FString::Printf(TEXT("A variant may hold up to %d objects; this one can hold %d."), MaxInstances, Most), TEXT("INVALID_ARGUMENT"));
    }
    FJob Job;
    Job.SaveAs = GetJsonStringField(Payload, TEXT("saveAs"));
    Job.Seed = FMath::Max(0, GetJsonIntField(Payload, TEXT("seed"), 0));
    Job.Variants = GetJsonIntField(Payload, TEXT("variants"), 1);
    Job.bSpawn = !GetJsonBoolField(Payload, TEXT("dryRun"), false);
    const double Budget = FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 10000), 200, 60000) / 1000.0;
    Job.Deadline = Began + Budget;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    Job.World = World;
    if (Job.Variants < 1 || Job.Variants > 50)
    {
        return Refuse(FString::Printf(TEXT("variants must be 1 to 50 (got %d)."), Job.Variants), TEXT("INVALID_ARGUMENT"));
    }
    if (!World)
    {
        return Refuse(TEXT("No editor level is open."), TEXT("NO_WORLD"));
    }
    TArray<TArray<UObject*>> Assets;
    Error = Measure(Spec, Assets);
    if (!Error.IsEmpty())
    {
        return Refuse(Error, TEXT("ASSET_NOT_FOUND"));
    }
    if (!Pose(Spec, Job.Problem, Error))
    {
        return Refuse(Error, TEXT("INVALID_ARGUMENT"));
    }
    Error = Job.bSpawn ? Taken(World, Spec) : FString();
    if (!Error.IsEmpty())
    {
        return Refuse(Error, TEXT("NAME_TAKEN"));
    }
    if (!Job.SaveAs.IsEmpty() && Inline && Stored(Job.SaveAs) && !GetJsonBoolField(Payload, TEXT("replaceSaved"), false))
    {
        return Refuse(FString::Printf(TEXT("A scenario named '%s' is already kept: send replaceSaved true to write over it, or another saveAs."), *Job.SaveAs),
                      TEXT("NAME_TAKEN"));
    }
    if (!Job.SaveAs.IsEmpty() && (!Inline || !Store(Job.SaveAs, Json)))
    {
        return Refuse(Inline ? TEXT("saveAs must be letters, digits and underscores, and the file writable.") : TEXT("saveAs keeps an inline scenario."),
                      TEXT("INVALID_ARGUMENT"));
    }
    // The ground is read here, on the game thread, within the budget; whatever variants it reaches are solved.
    const FVector Step = ExtractVectorField(Payload, TEXT("variantOffset"), FVector(Spec.Region.GetSize().X + 1000.0, 0.0, 0.0));
    const FGround Ground = [World](const FVector2D& At, double Top, double Bottom, double& OutZ)
    {
        FHitResult Hit;
        const bool bHit = World->LineTraceSingleByChannel(Hit, FVector(At, Top), FVector(At, Bottom), ECC_Visibility, FCollisionQueryParams(TEXT("McpScenarioGround")));
        OutZ = Hit.ImpactPoint.Z;
        return bHit;
    };
    for (int32 Variant = 0; Variant < Job.Variants; ++Variant)
    {
        FDraw Draw;
        if (!Prepare(Job.Problem, Job.Seed + Variant, Step * Variant, Ground, Job.Deadline, Draw))
        {
            break;
        }
        Job.Draws.Add(MoveTemp(Draw));
    }
    // clingo runs off the game thread, so the editor keeps drawing while it searches; each variant gets an equal share
    // of the budget left.
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    Async(EAsyncExecution::Thread, [WeakBridge, RequestId, Socket, Job = MoveTemp(Job)]() mutable
    {
        TArray<FSolved> Solved;
        Solved.SetNum(Job.Variants);
        for (int32 Variant = 0; Variant < Job.Draws.Num(); ++Variant)
        {
            const double Left = Job.Deadline - FPlatformTime::Seconds();
            if (Left > MinSolveSeconds)
            {
                Solved[Variant] = Solve(Job.Problem, Job.Draws[Variant], Left / (Job.Draws.Num() - Variant));
            }
        }
        AsyncTask(ENamedThreads::GameThread, [WeakBridge, RequestId, Socket, Job = MoveTemp(Job), Solved = MoveTemp(Solved)]()
        {
            if (UEngineWireSubsystem* Owner = WeakBridge.Get())
            {
                // Spawned as the request: the caller's paths, save checks, undo and change journal hold for what it writes.
                Owner->RunLatentReply(RequestId, TEXT("manage_level_structure generate_scenario"), [Owner, RequestId, Socket, Job, Solved]() { Finish(Owner, RequestId, Socket, Job, Solved); });
            }
        });
    });
    return true;
}
} // namespace McpScenario
