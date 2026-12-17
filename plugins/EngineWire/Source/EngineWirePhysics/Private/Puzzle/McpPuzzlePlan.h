// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpAsp.h"
#include "McpPhysicsLatent.h"
#include "Puzzle/McpPuzzle.h"

// The puzzle's plan (McpPuzzleProgram.cpp, McpPuzzleSolve.cpp), its generation (McpPuzzleGenerate.cpp) and the call
// (McpPuzzleSpec.cpp, McpPuzzleReport.cpp, McpPuzzleHandlers.cpp, McpPuzzleCompile.cpp). The search runs off the game
// thread on plain data (McpPuzzleSearch.cpp), every clingo call of one request under that request's one deadline.
namespace McpPuzzle
{
struct FAction
{
    enum EKind : uint8 { Walk, Jump, Step, Bridge, Shove } Kind = Walk;
    int32 From = 0, To = 0;       // platforms (for Shove, the crate's location before and after: platform or plate)
    int32 Crate = -1, Via = -1;   // the crate shoved or stepped from; the bridge crossed
    bool bToPlate = false, bFromPlate = false;
};

struct FPlan
{
    enum EVerdict : uint8 { Solvable, Unsolvable, Timeout, Error } Verdict = Error;
    TArray<FAction> Steps;
    bool bReplayed = false;        // the independent replay agreed with every step
    FString ReplayWhy;
    TArray<FString> Conflict;      // on Unsolvable: the elements (gate:<name>, goal) that cannot all hold
    bool bMinimal = false;         // every step of shrinking the conflict finished: none of it can be left out
    TArray<int32> Reachable;       // on Unsolvable: the platforms the body can reach with every gate removed
    bool bOptimal = false;         // the plan is proven shortest
    double Seconds = 0.0;          // clingo's grounding and solving, over every call the plan made
    FString Fault;                 // the solver's message, on Error
};

// The clingo calls (McpPuzzleSolve.cpp), shared by the planner and the generator; every one bounded by the request's
// deadline.
int32 Number(const FString& Text);
McpAsp::FResult Run(const FString& Text, const TArray<FString>& Assume, int32 Models, double Budget, const TArray<FString>& Options = {});
struct FShrunk
{
    TArray<FString> Core;
    bool bMinimal = true;  // every step finished: none of Core can be left out
    double Seconds = 0.0;  // clingo's time over the steps
};
/** Drops each assumption the conflict holds without, so what is left is a minimal conflict; the steps share what is
 *  left of Deadline, and a step that does not finish keeps its assumption and makes the result not minimal. */
FShrunk Shrink(const FString& Text, TArray<FString> Core, const McpPhysicsLatent::FDeadline& Deadline, const TArray<FString>& Options = {});

FString Program(const FSpec& Spec, const FMoves& M);
// The program's parts the generator shares (McpPuzzleProgram.cpp): the platforms and every proven move, the planning
// rules, and the gate walls (of any pair a gate may stand between) in the way of a bridge plank falling from A to B.
FString GroundFacts(const FSpec& Spec, const FMoves& M);
FString PlanRules();
void PlankWallFacts(FString& Out, const FSpec& Spec, const FMoves& M, int32 A, int32 B, double Length);
/** The shortest plan, or the proof there is none within the horizon (its conflict shrunk when bShrink), every clingo
 *  call bounded by Deadline. */
FPlan Solve(const FSpec& Spec, const FMoves& M, const McpPhysicsLatent::FDeadline& Deadline, bool bShrink = true);
/** The platforms the body reaches from the start with every gate open (a plan's Reachable on Unsolvable). */
TArray<int32> ReachableFromStart(const FSpec& Spec, const FMoves& M);
bool Replay(const FSpec& Spec, const FMoves& M, const TArray<FAction>& Steps, FString& Why);

/** Generation: counts of each element; the placements come from clingo under the rules (all on by default). */
struct FAsk
{
    int32 Crates = 1, Plates = 1, Gates = 1, Bridges = 0, Seed = 1;
};
struct FGenerated
{
    enum EOutcome : uint8
    {
        Placed,      // a placement whose proven-shortest plan uses every element
        Unplaceable, // no placement satisfies every rule (Conflict names the rules)
        Exhausted,   // every placement tried was dropped (Rejected says why) and none is left, or MaxRounds were tried
        Timeout,     // the deadline passed first
        Error        // clingo failed
    } Outcome = Error;
    TArray<FString> Conflict;
    bool bMinimal = false;
    FString Why;
    TArray<FString> Rejected; // each placement dropped, and why
    int32 Rounds = 0;
    FPlan Plan;               // on Placed: the kept placement's plan
    double Seconds = 0.0;     // clingo's time over every round
};
const TArray<FString>& GenerateRules();
FString GenerateProgram(const FSpec& Spec, const FMoves& M, const FAsk& Ask);
FGenerated Generate(FSpec& Spec, const FMoves& M, const FAsk& Ask, const McpPhysicsLatent::FDeadline& Deadline);

/** What one call searched for, and found: the moves, the elements (generated when asked) and the plan. */
struct FSearch
{
    FSpec Spec;
    FMoves M;
    FPlan Plan;
    bool bGenerate = false;
    FAsk Ask;
    FGenerated Made;
    double WallSeconds = 0.0;
};
/** The search of one call, on any thread: the moves proven, the elements placed when asked, and the plan, all under
 *  one deadline of Spec.BudgetSeconds. */
FSearch Search(const FSpec& Spec, bool bGenerate, const FAsk& Ask);
/** The search's verdict: solvable, unsolvable, timeout, error; or, when generation placed nothing, unplaceable,
 *  exhausted, timeout or error. Code is its refusal code for a compile (empty for a replayed solvable plan). */
FString VerdictOf(const FSearch& S, FString& Code);

bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FAsk& Ask, bool& bGenerate, FString& Why, FString& Code);
/** The editor world a puzzle call reads, or null with the refusal sent (no editor world; Play running). */
UWorld* PuzzleWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** The call read on the game thread and searched on a worker; Then gets the search back on the game thread as the
 *  request's latent reply. A call that does not read is refused at once. True: the request is answered or under way. */
bool SearchOffThread(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                     const TCHAR* Action, TFunction<void(UEngineWireSubsystem&, FSearch&)> Then);
/** The same level and body as Then: the platforms' footprints and tops, the start, goal and body. */
bool SameLevel(const FSpec& Now, const FSpec& Then);
TSharedPtr<FJsonObject> Report(const FSearch& S);
FString Describe(const FSpec& Spec, const FAction& A);
} // namespace McpPuzzle
