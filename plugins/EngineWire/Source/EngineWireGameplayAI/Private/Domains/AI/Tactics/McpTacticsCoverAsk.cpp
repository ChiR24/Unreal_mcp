// Copyright (c) 2025 EngineWire Contributors
// The leader's part of the squad's cover in its event graph (the functions it calls: McpTacticsCoverGraphs.cpp):
// the asks, their answers as they come back, the search a slice a frame, and the points onto the Blackboards.
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"

namespace McpTactics::PlanGraph {
namespace {
const TCHAR *const Wrapper = TEXT("/Script/AIModule.EnvQueryInstanceBlueprintWrapper");
const TCHAR *const Paths = TEXT("/Script/NavigationSystem.NavigationSystemV1");
const TCHAR *const PathClass = TEXT("/Script/NavigationSystem.NavigationPath");
FString Cover() { return FString::FromInt(int32(EOrder::Cover)); }

} // namespace

void CoverAsk(FWriter &W, const FString &CoverQuery) {
  // A new round of asks only once the last one is settled.
  W.If(And(W, IntIs(W, W.Get(Vars::Pending), TEXT("0")), Not(W, W.Get(Vars::Solving))));
  for (const TCHAR *Array : {Vars::For, Vars::Asks, Vars::At, Vars::Owner, Vars::Cost}) {
    Clear(W, Array);
  }
  W.ForEach(W.Get(Vars::Squad), [&](const FString &Each) {
    const FString Index = IndexOf(Each);
    const FString Of = Board(W, Each);
    W.If(And(W, IsValid(W, Of), IntIs(W, W.At(Vars::Next, Index), Cover())));
    const FString Has = W.Pure(TEXT("IsVectorValueSet"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}});
    W.If(Or(W, Not(W, Has), And(W, Not(W, W.At(Vars::Hidden, Index)), Not(W, W.At(Vars::Moving, Index)))));
    W.Call(TEXT("ClearValue"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}});
    Append(W, Vars::For, Each);
  });
  W.ForEach(W.Get(Vars::For), [&](const FString &Each) {
    const FString Ask = W.Call(TEXT("RunEQSQuery"), TEXT("/Script/AIModule.EnvQueryManager"),
                               {{TEXT("QueryTemplate"), CoverQuery}, {TEXT("Querier"), Each}, {TEXT("RunMode"), TEXT("AllMatching")}});
    const FString Answer = FWriter::PinOf(Ask, TEXT("ReturnValue"));
    Append(W, Vars::Asks, Answer);
    W.Add(Vars::Pending, TEXT("1"));
    const FString Bind = W.Id();
    W.S.Node(Bind, TEXT("BindEvent"), TEXT("OnQueryFinishedEvent"), Wrapper)->SetStringField(TEXT("eventName"), Found);
    W.S.Link(Answer, FWriter::PinOf(Bind, TEXT("self")));
    W.Join(Bind);
    W.Open = {FWriter::PinOf(Bind, TEXT("then"))};
    // An answer: the points this soldier reaches in full, with their path lengths; the search once all are in.
    const TArray<FString> Asked = W.Open;
    W.Open = {FString::Printf(TEXT("$%s_event.then"), *Bind)};
    const FString Instance = FString::Printf(TEXT("$%s_event.QueryInstance"), *Bind);
    const FString K = W.Pure(TEXT("Array_Find"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Asks)}, {TEXT("ItemToFind"), Instance}});
    W.If(W.Op(TEXT("GreaterEqual_IntInt"), K, TEXT("0")));
    W.Add(Vars::Pending, TEXT("-1"));
    const FString Results = W.Call(TEXT("GetQueryResultsAsLocations"), Wrapper, {{TEXT("self"), Instance}});
    const FString Soldier = W.At(Vars::For, K);
    W.ForEach(FWriter::PinOf(Results, TEXT("ResultLocations")), [&](const FString &Point) {
      const FString From = W.Pure(TEXT("K2_GetActorLocation"), McpRecipeSteps::ActorClass, {{TEXT("self"), Soldier}});
      const FString Path = W.Call(TEXT("FindPathToLocationSynchronously"), Paths, {{TEXT("PathStart"), From}, {TEXT("PathEnd"), Point}, {TEXT("PathfindingContext"), Soldier}});
      const FString Route = FWriter::PinOf(Path, TEXT("ReturnValue"));
      W.If(IsValid(W, Route));
      W.If(And(W, W.Pure(TEXT("IsValid"), PathClass, {{TEXT("self"), Route}}), Not(W, W.Pure(TEXT("IsPartial"), PathClass, {{TEXT("self"), Route}}))));
      W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::At)}, {TEXT("NewItem"), Point}});
      Append(W, Vars::Owner, K);
      W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Cost)}, {TEXT("NewItem"), W.Pure(TEXT("GetPathLength"), PathClass, {{TEXT("self"), Route}})}});
    });
    W.If(IntIs(W, W.Get(Vars::Pending), TEXT("0")));
    W.Set(Vars::Soldiers, W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::For)}}));
    W.Call(Prepare, FString(), {});
    // A slice of the search a frame (a latent Delay back into it); once it ends, each soldier's point onto its
    // Blackboard unless it has moved on.
    const FString Slice = W.Call(Search, FString(), {});
    const FString Ended = W.If(W.Get(Vars::Solving));
    W.Call(TEXT("Delay"), SystemLib, {{TEXT("Duration"), TEXT("0")}});
    for (const FString &Open : W.Open) {
      W.S.Link(Open, FWriter::PinOf(Slice, TEXT("execute")));
    }
    W.Open = {Ended};
    W.ForEach(W.Get(Vars::For), [&](const FString &Each) {
      const FString P = W.At(Vars::Pick, IndexOf(Each));
      W.If(W.Op(TEXT("GreaterEqual_IntInt"), P, TEXT("0")));
      const FString Of = Board(W, Each);
      W.If(IsValid(W, Of));
      W.If(IntIs(W, W.Pure(TEXT("GetValueAsInt"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), OrderKey}}), Cover()));
      W.If(Not(W, W.Pure(TEXT("IsVectorValueSet"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}})));
      W.Call(TEXT("SetValueAsVector"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}, {TEXT("VectorValue"), W.At(Vars::At, P)}});
    });
    W.Open = Asked;
  });
}
} // namespace McpTactics::PlanGraph
