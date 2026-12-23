// Copyright (c) 2025 EngineWire Contributors
// compile_vertical_slice's place off the game thread (McpAnytime.h): the slice and what place asks read on the game
// thread (ReadSpec, ReadPlace); the level's graph traced and the layout solved by CP-SAT and McpLockKey on a worker
// (SolvePlace) under a watch on the area read (McpWorldWatch.h); the actors moved on the game thread in one undo step
// (ApplyPlace), or the call read and solved again when the area changed meanwhile, at most twice; put back when the slice
// is then refused.
#include "Domains/Blueprint/Slice/McpSlicePlace.h"

#include "Domains/AI/Reach/McpReachGraph.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "Foundation/Solvers/Anytime/McpWorldWatch.h"

#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "UObject/StrongObjectPtr.h"

namespace McpSlice {
namespace {
// Times the area may change under a call before it is refused.
constexpr int32 MaxRedone = 2;

struct FPlaceRun {
  McpAnytime::FCall Call;
  FPlaceJob Job;
  int32 Redone = 0;
  double ReadMs = 0.0, SolvedAt = 0.0;
  /** Made and released on the game thread only. */
  TUniquePtr<McpAnytime::FWorldWatch> Watch;
  TUniquePtr<TArray<TStrongObjectPtr<UObject>>> Keep;
  TArray<TWeakObjectPtr<AActor>> Movers; // the actors place moves, and those it turns them to face
  McpAnytime::FMeter Meter;
  FPlaced Done;
};

void Commit(FPlaceRun &Run) {
  FPlaceJob &Job = Run.Job;
  const auto Refuse = [&Run, &Job](const FString &Why, const FString &Code) { Run.Done(Job.Spec, nullptr, Why, Code); };
  if (Run.Watch->Changed() || Run.Movers.ContainsByPredicate([](const TWeakObjectPtr<AActor> &A) { return A.IsStale(); })) {
    if (Run.Redone < MaxRedone && !Run.Watch->Gone()) {
      PlaceLater(Run.Call, Job.Payload, MoveTemp(Run.Done), Run.Redone + 1);
      return;
    }
    return Refuse(Run.Watch->Gone() ? FString(TEXT("The level was closed while the slice's items were placed."))
                                    : FString::Printf(TEXT("The level changed in the area read while the slice's items were placed, %d times running: call again once the level is still."), Run.Redone + 1),
                  TEXT("CONFLICT"));
  }
  if (!Job.Code.IsEmpty()) {
    return Refuse(Job.Why, Job.Code);
  }
  const double Committing = FPlatformTime::Seconds();
  TArray<TPair<TWeakObjectPtr<AActor>, FTransform>> Stood; // each actor place moves, where it stood
  for (const FAsked &A : Job.Asked) Stood.Emplace(A.Entity->Actor, A.Entity->Actor->GetActorTransform());
  TSharedPtr<FJsonObject> Report;
  {
    const FMcpScopedEditorTransaction Moves(FText::FromString(TEXT("Place Vertical Slice Items")), EMcpMutationDurability::EditorStateOnly, TArray<UObject *>());
    Report = ApplyPlace(Job);
  }
  const auto Round = [](double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; };
  const TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>(), Game = MakeShared<FJsonObject>();
  Timing->SetNumberField(TEXT("solveSeconds"), Round(Run.SolvedAt - Job.Began));
  Timing->SetNumberField(TEXT("seconds"), Round(FPlatformTime::Seconds() - Job.Began));
  Timing->SetNumberField(TEXT("redone"), Run.Redone);
  Game->SetNumberField(TEXT("readMs"), Round(Run.ReadMs));
  Game->SetNumberField(TEXT("commitMs"), Round((FPlatformTime::Seconds() - Committing) * 1000.0));
  Timing->SetObjectField(TEXT("gameThread"), Game);
  Report->SetObjectField(TEXT("timing"), Timing);
  if (!Run.Done(Job.Spec, Report, FString(), FString())) {
    // The slice was refused after its items moved: they go back where they stood, so the call leaves the level as it was.
    const FMcpScopedEditorTransaction Back(FText::FromString(TEXT("Put Back Vertical Slice Items")), EMcpMutationDurability::EditorStateOnly, TArray<UObject *>());
    for (const TPair<TWeakObjectPtr<AActor>, FTransform> &One : Stood) {
      if (AActor *Actor = One.Key.Get()) {
        Actor->Modify();
        Actor->SetActorTransform(One.Value);
      }
    }
  }
}
} // namespace

void PlaceLater(const McpAnytime::FCall &Call, const TSharedPtr<FJsonObject> &Payload, FPlaced Done, int32 Redone) {
  const TSharedRef<FPlaceRun, ESPMode::ThreadSafe> Run = MakeShared<FPlaceRun, ESPMode::ThreadSafe>();
  FPlaceJob &Job = Run->Job;
  Job.Began = FPlatformTime::Seconds();
  Job.Payload = Payload;
  Run->Call = Call;
  Run->Redone = Redone;
  Run->Done = MoveTemp(Done);
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  FString Why, Code = TEXT("EDITOR_NOT_READY");
  if (!World || !ReadSpec(*World, Payload, Job.Spec, Why, Code) || !ReadPlace(*World, Job, Why, Code)) {
    Run->Done(Job.Spec, nullptr, World ? Why : FString(TEXT("No editor world")), Code);
    return;
  }
  Job.World = World;
  // What the worker names, held from collection: placed pawns and the slice's actors; the actors moved, watched.
  Run->Keep = MakeUnique<TArray<TStrongObjectPtr<UObject>>>();
  for (const AActor *Actor : Job.Ignore) Run->Keep->Emplace(const_cast<AActor *>(Actor));
  for (const FEntity &Lock : Job.Spec.Locks) Run->Keep->Emplace(Lock.Actor);
  for (const FAsked &A : Job.Asked) {
    Run->Movers.Add(A.Entity->Actor);
    if (A.Faces) Run->Movers.Add(A.Faces);
  }
  // The widest area the graph may take, watched while it is traced and the layout solved.
  Run->Watch = MakeUnique<McpAnytime::FWorldWatch>(World, McpReach::Widen(Job.Bounds, Job.Margin));
  Run->ReadMs = (FPlatformTime::Seconds() - Job.Began) * 1000.0;
  McpAnytime::Launch(
      Run->Meter, Call,
      [Run]() {
        SolvePlace(Run->Job, Run->Watch.Get());
        Run->SolvedAt = FPlatformTime::Seconds();
      },
      [Run]() {
        Commit(*Run);
        Run->Watch.Reset();
        Run->Keep.Reset();
      });
}
} // namespace McpSlice
