// Copyright (c) 2025 EngineWire Contributors
//
// prove_reachable's handler (McpReach.h): the search over the graph's walk groups and the reply. The level is read on
// the game thread; the graph's traces and the search run on a worker under a watch on the area searched
// (McpWorldWatch.h), and the answer is sent back on the game thread, or computed again when the area changed meanwhile.

#include "Domains/AI/Reach/McpReach.h"

#include "Domains/AI/Reach/McpReachGraph.h"
#include "Domains/AI/Reach/McpReachJob.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Solvers/Anytime/McpWorldWatch.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/PlatformTime.h"
#include "UObject/StrongObjectPtr.h"

namespace McpReach
{
namespace
{
// Times the area may change under a call before it is refused.
constexpr int32 MaxRedone = 2;

bool StartReach(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, int32 Redone);

void CommitReach(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FReachJob& Job)
{
    const double Committing = FPlatformTime::Seconds();
    if (Job.Watch->Changed())
    {
        if (Job.Redone < MaxRedone && !Job.Watch->Gone())
        {
            StartReach(&Bridge, RequestId, Job.Payload, Socket, Job.Redone + 1);
            return;
        }
        Bridge.SendAutomationError(Socket, RequestId, Job.Watch->Gone() ? FString(TEXT("The level was closed while it was searched."))
            : FString::Printf(TEXT("The level changed in the area searched while it was searched, %d times running: call again once the level is still."), Job.Redone + 1), TEXT("CONFLICT"));
        return;
    }
    if (!Job.Code.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Job.Message, Job.Code);
        return;
    }
    const auto Round = [](double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; };
    const TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>(), Game = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("solveSeconds"), Round(Job.SolvedAt - Job.Began));
    Timing->SetNumberField(TEXT("seconds"), Round(FPlatformTime::Seconds() - Job.Began));
    Timing->SetNumberField(TEXT("redone"), Job.Redone);
    Game->SetNumberField(TEXT("readMs"), Round(Job.ReadMs));
    Game->SetNumberField(TEXT("commitMs"), Round((FPlatformTime::Seconds() - Committing) * 1000.0));
    Timing->SetObjectField(TEXT("gameThread"), Game);
    Job.Result->SetObjectField(TEXT("timing"), Timing);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Job.Message, Job.Result);
}

bool StartReach(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, int32 Redone)
{
    using namespace McpReachDetail;
    const double Began = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString PawnName;
    const ACharacter* Pawn = World ? PawnDefaults(World, Payload, PawnName) : nullptr;
    if (!Pawn)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is no Character class (prove_reachable reads a Character's movement: pass pawnClass, or give the level a game mode whose default pawn is one)."), *PawnName), TEXT("NOT_A_CHARACTER"));
        return true;
    }
    const FMover Mover = MoverOf(*Pawn, *World);
    if (Mover.Gravity <= 0.0)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' falls with no gravity (world gravity times its gravity scale is 0): no jump of it lands, so reach is not modelled."), *PawnName), TEXT("NO_GRAVITY"));
        return true;
    }
    FVector Start;
    FString StartName;
    TSharedPtr<FJsonValue> From = Payload->TryGetField(TEXT("from"));
    if (!From.IsValid())
    {
        // The first the caller may reach (PointOf finds no other).
        TActorIterator<APlayerStart> First(World);
        while (First && !McpCapabilityPrincipal::ActiveRequestPermitsObject(*First))
        {
            ++First;
        }
        if (First)
        {
            From = MakeShared<FJsonValueString>(First->GetActorLabel());
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* GoalValues = nullptr;
    if (!PointOf(World, From, Start, StartName) || !Payload->TryGetArrayField(TEXT("goals"), GoalValues) || GoalValues->Num() == 0)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("goals (actor labels or [x, y, z]) are required, and from must name an actor or a point (default: the level's player start, which it has none of)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TArray<FVector> Goals, Tops;
    TArray<FString> GoalNames;
    FBox Bounds(Start, Start);
    for (const TSharedPtr<FJsonValue>& Value : *GoalValues)
    {
        FVector Point, Top;
        FString Name;
        if (!PointOf(World, Value, Point, Name, &Top))
        {
            Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor named '%s' in the level."), *Name), TEXT("ACTOR_NOT_FOUND"));
            return true;
        }
        Goals.Add(Point);
        Tops.Add(Top);
        Bounds += Top;
        GoalNames.Add(Name);
        Bounds += Point;
    }
    const double Margin = Reach(Mover, 0.0) + 500.0;
    Bounds = FBox(Bounds.Min - FVector(Margin, Margin, 2000.0), Bounds.Max + FVector(Margin, Margin, Apex(Mover) + Mover.HalfHeight * 2.0 + 500.0));
    const TSharedRef<FReachJob, ESPMode::ThreadSafe> Job = MakeShared<FReachJob, ESPMode::ThreadSafe>();
    Job->Payload = Payload;
    Job->World = World;
    Job->PawnName = PawnName;
    Job->StartName = StartName;
    Job->Mover = Mover;
    Job->Start = Start;
    Job->Goals = MoveTemp(Goals);
    Job->Tops = MoveTemp(Tops);
    Job->GoalNames = MoveTemp(GoalNames);
    Job->Bounds = Bounds;
    Job->Margin = Margin;
    Job->Began = Began;
    Job->Redone = Redone;
    Job->Deadline = Began + FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 8000), 500, 20000) / 1000.0;
    Job->MaxCells = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 20000), 100, 100000);
    Job->Keep = MakeUnique<TArray<TStrongObjectPtr<UObject>>>();
    for (TActorIterator<APawn> It(World); It; ++It) // placed pawns are not floors
    {
        Job->Ignore.Add(*It);
        Job->Keep->Emplace(*It);
    }
    // The widest area the search may take (three widenings), watched while it runs.
    Job->Watch = MakeUnique<McpAnytime::FWorldWatch>(World, Widen(Bounds, 7.0 * Margin));
    Job->ReadMs = (FPlatformTime::Seconds() - Began) * 1000.0;
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    McpAnytime::Launch(
        Job->Meter, {RequestId, TEXT("manage_ai prove_reachable")}, [Job]() { Search(*Job); Job->SolvedAt = FPlatformTime::Seconds(); },
        [Job, WeakBridge, RequestId, Socket]() {
            if (UEngineWireSubsystem* Owner = WeakBridge.Get()) CommitReach(*Owner, RequestId, Socket, *Job);
            Job->Watch.Reset();
            Job->Keep.Reset();
        });
    return true;
}
} // namespace

bool HandleProveReachable(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return StartReach(Bridge, RequestId, Payload, Socket, 0);
}
} // namespace McpReach
