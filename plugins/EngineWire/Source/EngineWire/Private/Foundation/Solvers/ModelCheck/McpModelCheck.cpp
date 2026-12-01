// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

#include "Algo/Reverse.h"
#include "Foundation/Datalog/McpRuleSets.h"

namespace McpModelCheck
{
namespace
{
struct FGraph
{
    TArray<FState> States;
    TArray<int32> Parent;     // the state each was first reached from (breadth first, so along a shortest play)
    TArray<int32> ParentMove; // the label of that move
    TArray<int32> EdgeFrom;   // every move found, as (from, to)
    TArray<int32> EdgeTo;
    int32 Expanded = 0;       // states whose moves were listed
    bool bExhausted = false;
};

FGraph Explore(const FModel& Model)
{
    FGraph Graph;
    TMap<FState, int32> Index;
    auto Visit = [&Graph, &Index](const FState& State, int32 From, int32 Label) -> int32
    {
        if (const int32* Known = Index.Find(State))
        {
            return *Known;
        }
        const int32 New = Graph.States.Add(State);
        Graph.Parent.Add(From);
        Graph.ParentMove.Add(Label);
        Index.Add(State, New);
        return New;
    };
    Visit(Model.Initial, INDEX_NONE, INDEX_NONE);
    TArray<FMove> Moves;
    for (int32 At = 0; At < Graph.States.Num(); ++At)
    {
        if (Graph.States.Num() > Model.MaxStates)
        {
            Graph.Expanded = At;
            return Graph; // bExhausted stays false
        }
        Moves.Reset();
        Model.Successors(Graph.States[At], Moves);
        for (const FMove& Move : Moves)
        {
            const int32 To = Visit(Move.To, At, Move.Label);
            Graph.EdgeFrom.Add(At);
            Graph.EdgeTo.Add(To);
        }
    }
    Graph.Expanded = Graph.States.Num();
    Graph.bExhausted = true;
    return Graph;
}

FTrace TraceTo(const FGraph& Graph, int32 State)
{
    FTrace Trace;
    for (int32 At = State; At != INDEX_NONE; At = Graph.Parent[At])
    {
        Trace.States.Add(Graph.States[At]);
        if (Graph.Parent[At] != INDEX_NONE)
        {
            Trace.Labels.Add(Graph.ParentMove[At]);
        }
    }
    Algo::Reverse(Trace.States);
    Algo::Reverse(Trace.Labels);
    return Trace;
}

// The search's graph as facts for rule set model_check (Resources/Rules/model_check.dl).
McpDatalog::FFactSet FactsOf(const FModel& Model, const FGraph& Graph)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    const int32 Num = Graph.States.Num();
    const auto N = [](int64 V) { return FValue::Number(V); };
    TArray<int32> Into;
    Into.Init(0, Num);
    for (int32 At = 0; At < Num; ++At)
    {
        Facts.Add(TEXT("state"), {N(At), N(Graph.States[At].Loc)});
        if (At < Graph.Expanded)
        {
            Facts.Add(TEXT("expanded"), {N(At)});
        }
        if (Model.IsTerminal && Model.IsTerminal(Graph.States[At]))
        {
            Facts.Add(TEXT("terminal"), {N(At)});
        }
        for (int32 Goal = 0; Goal < Model.Goals.Num(); ++Goal)
        {
            if (Model.Goals[Goal](Graph.States[At]))
            {
                Facts.Add(TEXT("goal_at"), {N(At), N(Goal)});
            }
        }
    }
    for (int32 Edge = 0; Edge < Graph.EdgeTo.Num(); ++Edge)
    {
        const int32 From = Graph.EdgeFrom[Edge], To = Graph.EdgeTo[Edge];
        Facts.Add(TEXT("edge"), {N(From), N(To)});
        Facts.Add(TEXT("pred_at"), {N(To), N(Into[To]++), N(From)});
    }
    for (int32 At = 0; At < Num; ++At)
    {
        Facts.Add(TEXT("in_degree"), {N(At), N(Into[At])});
    }
    for (int32 Goal = 0; Goal < Model.Goals.Num(); ++Goal)
    {
        Facts.Add(TEXT("goal"), {N(Goal)});
    }
    for (int32 Loc = 0; Loc < Model.NumLocations; ++Loc)
    {
        Facts.Add(TEXT("location"), {N(Loc)});
    }
    if (Graph.bExhausted)
    {
        Facts.Add(TEXT("exhausted"), {});
    }
    if (Model.IsTerminal)
    {
        Facts.Add(TEXT("judges_livelock"), {});
    }
    return Facts;
}
} // namespace

FResult Check(const FModel& Model)
{
    FResult Result;
    if (!Model.Successors)
    {
        return Result;
    }
    const FGraph Graph = Explore(Model);
    Result.bExhausted = Graph.bExhausted;
    Result.States = Graph.States.Num();
    Result.Edges = Graph.EdgeTo.Num();
    Result.Goals.SetNum(Model.Goals.Num());

    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("model_check"), FactsOf(Model, Graph), Rules, Result.Error))
    {
        return Result;
    }
    Result.Deadlocks = int32(McpRuleSets::FirstNumber(Rules, TEXT("deadlocks"), 0));
    const int64 FirstDeadlock = McpRuleSets::FirstNumber(Rules, TEXT("first_deadlock"));
    if (FirstDeadlock != INDEX_NONE)
    {
        Result.Deadlock = TraceTo(Graph, int32(FirstDeadlock));
    }
    for (const TArray<McpDatalog::FValue>& Row : Rules.Rows(TEXT("first_goal")))
    {
        FGoalResult& Out = Result.Goals[int32(Row[0].Int)];
        Out.bReachable = true;
        Out.Witness = TraceTo(Graph, int32(Row[1].Int));
    }
    for (const TArray<McpDatalog::FValue>& Row : Rules.Rows(TEXT("first_stuck")))
    {
        FGoalResult& Out = Result.Goals[int32(Row[0].Int)];
        Out.bSoftLock = true;
        Out.SoftLock = TraceTo(Graph, int32(Row[1].Int));
    }
    const int64 Loop = McpRuleSets::FirstNumber(Rules, TEXT("first_loop"));
    Result.bLivelock = Loop != INDEX_NONE;
    if (Result.bLivelock)
    {
        Result.Livelock = TraceTo(Graph, int32(Loop));
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("unvisited")))
    {
        Result.Unvisited.Add(int32(Row[0].Int));
    }
    return Result;
}
} // namespace McpModelCheck
