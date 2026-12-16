// Copyright (c) 2025 EngineWire Contributors
//
// The engine in the loop (McpInterior.h; the one way of judging reach that matches the level's pathfinder, so it is
// kept). The room and its obstacles are built first, and the floor no door reaches on that nav mesh is kept from every
// piece's walkway: pieces only take floor away, so that floor stays unreached whatever is laid. Then each round CP-SAT
// lays the room, the floor pieces are stood in a probe world (McpInteriorNav.cpp) with the room's walls cut at its
// doors, Recast builds the nav mesh for the level's own nav agent and cells, and a path is asked from outside each door
// to a spot along the front of each piece. A piece no path reaches is cut, with the pieces standing round its front (a logic-based Benders
// cut: not this neighbourhood again, within a walkway), and the model solved again from the last layout. The rounds lay
// the first layout that holds the rules; the soft goals are minimised only after, from the layout that reaches the most
// pieces, which is kept unless the minimised one reaches as many. These cuts are the nav mesh's evidence, not a proof, so a room whose cuts run
// out is reported as reaching what it reached, never as impossible.

#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"
#include "Domains/Environment/Interiors/McpInteriorNav.h"

#include "Engine/StaticMesh.h"

#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "Misc/ScopeExit.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "HAL/PlatformTime.h"
#include "GameFramework/Actor.h"

namespace McpInterior
{
FVector LocationAt(const FAsked& Asked, const FPose& Pose, double FloorZ)
{
    const FVector2D Mid(Asked.Local.GetCenter());
    const double C = FMath::Cos(Pose.Foot.Yaw), S = FMath::Sin(Pose.Foot.Yaw);
    return FVector(Pose.Foot.Center - FVector2D(Mid.X * C - Mid.Y * S, Mid.X * S + Mid.Y * C), FloorZ - Asked.Local.Min.Z);
}

FLayout SolveInEngine(const FLayoutSpec& Asks, const TArray<FAsked>& Asked, const TArray<AActor*>& Obstacles, int32 Rounds, FNavCheck& Check)
{
    using namespace Nav;
    // The room and its obstacles on their own first: the floor no door reaches is kept from every walkway. The probe
    // world is the engine's, so it is built, changed and torn down on the game thread in short hops (McpAnytime.h) while
    // this solve may run on a worker; a hop that builds waits first for the editor's asset compiles (OnGameThreadSettled).
    FLayoutSpec Spec = Asks;
    TUniquePtr<McpNavProbe::FProbe> Probe;
    ON_SCOPE_EXIT
    {
        if (Probe && !McpAnytime::OnGameThread([&Probe]() { Probe.Reset(); }))
        {
            (void)Probe.Release(); // the editor is closing: leak the probe rather than closing its world on this worker
        }
    };
    bool bProbe = false;
    const auto Hop = [&Check](TFunctionRef<void()> Fn) {
        if (McpAnytime::OnGameThreadSettled(Fn)) return true;
        Check.Why = TEXT("the game thread did not take the nav mesh build (the editor is closing)");
        return false;
    };
    Hop([&]() {
        Probe = MakeUnique<McpNavProbe::FProbe>();
        bProbe = Rounds > 0 && Begin(*Probe, Spec.Room, Check);
        for (AActor* Obstacle : bProbe ? Obstacles : TArray<AActor*>())
        {
            if (IsValid(Obstacle)) Probe->AddActor(*Obstacle);
        }
        if (bProbe && Probe->Build(Check.Why)) Spec.Unreached = Unreached(*Probe, Spec.Room);
    });
    // The budget is for all the rounds' solving together.
    const double Ends = FPlatformTime::Seconds() + Spec.BudgetSeconds, WaitedAt = McpAnytime::WaitedSeconds();
    TArray<FWalkCut> Learned;
    // Reach first: every round lays the first layout that holds the rules (no objective, so CP-SAT stops at it) and the
    // nav mesh judges it, until each piece is reached; only then are the soft goals minimised, from that layout and with
    // every cut kept, in the budget left. Minimising first spent the whole budget before the nav mesh was asked once.
    const bool bNav = bProbe && Check.Why.IsEmpty();
    FLayout Best = Solve(Spec, {}, Spec.Hint, &Learned, !bNav);
    if (Best.Outcome != EOutcome::Layout || !bNav) return Best;
    // A solid per floor piece: its mesh, or a box of what the actor draws.
    TArray<int32> Solid;
    TArray<const FAsked*> Floor;
    Floor.SetNum(Spec.Items.Num());
    for (const FAsked& One : Asked)
    {
        if (One.Floor != INDEX_NONE) Floor[One.Floor] = &One;
    }
    if (!Hop([&]() {
            for (const FAsked* One : Floor) Solid.Add(One->Mesh ? Probe->AddMesh(*One->Mesh, FTransform(FQuat::Identity, FVector::ZeroVector, One->Scale))
                                                                : Probe->AddBox(FVector::ZeroVector, One->Local.GetExtent(), 0.0));
        }))
    {
        return Best;
    }
    TArray<bool> Front, Access;
    for (const FItem& Item : Spec.Items)
    {
        Front.Add(Item.bFront);
        Access.Add(true);
    }
    // The layout's pieces stood in the probe world and walked to from the doors: how many are reached (-1: no nav mesh).
    TArray<McpBoxSat::FFootprint> Feet;
    const auto Walk = [&](const FLayout& Layout) -> int32
    {
        Feet.Reset();
        TArray<TPair<int32, FTransform>> Moves;
        for (int32 I = 0; I < Spec.Items.Num(); ++I)
        {
            const FPose& Pose = Layout.Chosen[I];
            Feet.Add(Pose.Foot);
            const FQuat Turn(FVector::UpVector, Pose.Foot.Yaw);
            const FVector At = Floor[I]->Mesh ? LocationAt(*Floor[I], Pose, Spec.Room.FloorZ)
                                              : FVector(Pose.Foot.Center, Spec.Room.FloorZ + Floor[I]->Local.GetExtent().Z);
            Moves.Emplace(Solid[I], FTransform(Turn, At));
        }
        bool bBuilt = false;
        if (!Hop([&]() {
                for (const TPair<int32, FTransform>& Move : Moves) Probe->Move(Move.Key, Move.Value);
                bBuilt = Probe->Build(Check.Why);
                if (bBuilt) Judge(*Probe, Spec.Room, Feet, Front, Access, Check);
            }) || !bBuilt)
        {
            return -1;
        }
        int32 Reached = 0;
        for (const bool bReached : Check.Reached) Reached += bReached ? 1 : 0;
        Check.ReachedByRound.Add(Reached);
        Check.BuildSeconds += Probe->BuildSeconds;
        Check.Rounds += 1;
        return Reached;
    };
    TArray<FCut> Cuts;
    FLayout Layout = Best;
    int32 BestReached = -1;
    FNavCheck BestCheck;
    for (int32 Round = 0; Round < Rounds && Layout.Outcome == EOutcome::Layout; ++Round)
    {
        const int32 Reached = Walk(Layout);
        if (Reached < 0) return Best;
        if (Reached > BestReached)
        {
            BestReached = Reached;
            Best = Layout;
            BestCheck = Check;
        }
        if (Reached == Spec.Items.Num()) break;
        // Cut each piece cut off together with the pieces standing round its front.
        for (int32 K = 0; K < Spec.Items.Num(); ++K)
        {
            if (Check.Reached[K]) continue;
            // Round its front, or round all of it for a piece reached at any side.
            McpBoxSat::FFootprint Zone = Feet[K];
            if (Front[K])
            {
                Zone.Center += FVector2D(FMath::Cos(Zone.Yaw), FMath::Sin(Zone.Yaw)) * (Zone.Half.X + 0.5 * Spec.Room.WalkwayCm);
                Zone.Half.X = 0.5 * Spec.Room.WalkwayCm;
                Zone.Half.Y += Spec.Room.WalkwayCm;
            }
            else
            {
                Zone.Half += FVector2D(Spec.Room.WalkwayCm);
            }
            FCut& Cut = Cuts.AddDefaulted_GetRef();
            Cut.Slack = FMath::Clamp(FMath::RoundToInt(Spec.Room.WalkwayCm), 10, 150);
            for (int32 J = 0; J < Spec.Items.Num(); ++J)
            {
                if (J == K || McpBoxSat::Separation(Feet[J], Zone) <= Spec.Room.WalkwayCm) Cut.Poses.Add({J, Layout.Chosen[J]});
            }
        }
        Spec.BudgetSeconds = McpAnytime::SolveLeft(Ends, WaitedAt);
        if (Spec.BudgetSeconds < 0.2) break;
        Layout = Solve(Spec, Cuts, Layout.Chosen, &Learned, false);
    }
    // Then the soft goals, from the layout that reached the most, with every cut kept; the nav mesh judges what that
    // lays, and it is kept only when it reaches as many pieces.
    Spec.BudgetSeconds = McpAnytime::SolveLeft(Ends, WaitedAt);
    if (BestReached >= 0 && Spec.BudgetSeconds >= 0.2)
    {
        const FLayout Minimised = Solve(Spec, Cuts, Best.Chosen, &Learned, true);
        const FNavCheck Before = Check;
        if (Minimised.Outcome == EOutcome::Layout && Walk(Minimised) >= BestReached)
        {
            Best = Minimised;
            BestCheck = Check;
        }
        Check.Why = Before.Why; // a nav mesh that failed on the minimised layout leaves the reached one standing
    }
    const int32 Rounds_ = Check.Rounds;
    const TArray<int32> ByRound = Check.ReachedByRound;
    const double Seconds = Check.BuildSeconds;
    Check = BestCheck;
    Check.Rounds = Rounds_;
    Check.ReachedByRound = ByRound;
    Check.BuildSeconds = Seconds;
    return Best;
}
double CellThatHolds(const FLayoutSpec& Spec, double AskedWalkwayCm, double Ends, double& OutWalkwayCm)
{
    // Recast marks solid every cell a solid touches and pulls the floor in by the radius rounded up to cells, so on the
    // level's cells the agent may need far more than its own width (a 35 cm radius walks 114 cm on 19 cm cells, 80 cm
    // on 5 cm ones). The finer cells that narrow the walkway, coarsest first, since a finer nav mesh costs more.
    TArray<FLayoutSpec> Finer;
    for (const double Cell : {10.0, 5.0, 2.5, 1.0})
    {
        FLayoutSpec One = Spec;
        One.Room.Agent.CellSize = Cell;
        One.Room.WalkwayCm = FMath::Max(AskedWalkwayCm, McpNavProbe::PassableGap(One.Room.Agent));
        One.BudgetSeconds = Spec.BudgetSeconds;
        if (Cell < Spec.Room.Agent.CellSize && One.Room.WalkwayCm < Spec.Room.WalkwayCm - 0.5) Finer.Add(MoveTemp(One));
    }
    // A narrower walkway only loosens the rules, so the finest cell is asked first: when no layout holds there, none
    // holds on a coarser one, and the answer comes in one solve. Then the coarser ones, coarsest first.
    const auto Holds = [Ends](const FLayoutSpec& One) {
        FLayoutSpec Timed = One;
        Timed.BudgetSeconds = FMath::Min(One.BudgetSeconds, Ends - FPlatformTime::Seconds());
        return Timed.BudgetSeconds >= 0.25 && Solve(Timed, {}, {}, nullptr, false).Outcome == EOutcome::Layout;
    };
    if (Finer.Num() == 0 || !Holds(Finer.Last())) return 0.0;
    int32 Kept = Finer.Num() - 1;
    for (int32 Index = 0; Index < Kept; ++Index)
    {
        if (Holds(Finer[Index]))
        {
            Kept = Index;
            break;
        }
    }
    OutWalkwayCm = Finer[Kept].Room.WalkwayCm;
    return Finer[Kept].Room.Agent.CellSize;
}
bool FitCells(UWorld* World, FLayoutSpec& Spec, double CellCm, double AskedWalkwayCm, FString& OutWhy)
{
    const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Interior: nav cells")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    if (!McpNavProbe::SetLevelCells(World, CellCm, OutWhy)) return false;
    // The agent as the level now builds for it (the cell as stored, matched to the tile), and its walkway on those cells.
    Spec.Room.Agent = McpNavProbe::LevelAgent(World);
    Spec.Room.WalkwayCm = FMath::Max(AskedWalkwayCm, McpNavProbe::PassableGap(Spec.Room.Agent));
    return true;
}
} // namespace McpInterior
