// Copyright (c) 2025 EngineWire Contributors
//
// One call's search (McpPuzzlePlan.h), on plain data so it runs off the game thread: the moves proven, the elements
// placed when the call asks to generate them, and the plan, every clingo call of it (each generation round, its plan,
// each step shrinking a conflict) bounded by what is left of one deadline of budgetSeconds. Grounding is not
// interrupted, so a call may overrun the deadline by its last grounding; the wall time spent is reported as it was.

#include "Puzzle/McpPuzzlePlan.h"

namespace McpPuzzle
{
namespace
{
bool SameBody(const FBody& A, const FBody& B)
{
    auto Same = [](const FInterval& X, const FInterval& Y) { return X.Lo == Y.Lo && X.Hi == Y.Hi; };
    return Same(A.Jump, B.Jump) && Same(A.Gravity, B.Gravity) && Same(A.Speed, B.Speed) && Same(A.Accel, B.Accel) && A.Radius == B.Radius &&
           A.HalfHeight == B.HalfHeight && A.StepCm == B.StepCm && A.WalkableDeg == B.WalkableDeg && A.MarginCm == B.MarginCm && A.AirControl == B.AirControl &&
           A.AirBrake == B.AirBrake && A.AirFriction == B.AirFriction && A.BoostBelow == B.BoostBelow && A.StepSeconds == B.StepSeconds && A.Terminal == B.Terminal &&
           A.ClassPath == B.ClassPath;
}
} // namespace

TArray<int32> ReachableFromStart(const FSpec& Spec, const FMoves& M)
{
    const int32 N = M.N;
    TArray<int32> Seen{Spec.Start};
    for (int32 Head = 0; Head < Seen.Num(); ++Head)
    {
        const int32 A = Seen[Head];
        for (int32 B = 0; B < N; ++B)
        {
            bool bLink = A != B && (M.Walk[A * N + B] || M.Jump[A * N + B].Reach == EReach::All ||
                                    (M.Step[A * N + B].Reach == EReach::All && M.Climb[A].Reach == EReach::All && Spec.Crates.Num() > 0));
            for (const FBridge& R : Spec.Bridges)
            {
                bLink |= ((R.A == A && R.B == B) || (R.A == B && R.B == A)) && BridgeOf(Spec, R.A, R.B, R.Length).bFits;
            }
            if (bLink && !Seen.Contains(B))
            {
                Seen.Add(B);
            }
        }
    }
    Seen.Sort();
    return Seen;
}

FSearch Search(const FSpec& Spec, bool bGenerate, const FAsk& Ask)
{
    const McpPhysicsLatent::FDeadline Deadline(Spec.BudgetSeconds);
    FSearch Out;
    Out.Spec = Spec, Out.bGenerate = bGenerate, Out.Ask = Ask;
    Out.M = MovesOf(Out.Spec);
    if (bGenerate)
    {
        Out.Made = Generate(Out.Spec, Out.M, Ask, Deadline);
        Out.Plan = Out.Made.Plan;
    }
    else
    {
        Out.Plan = Solve(Out.Spec, Out.M, Deadline);
    }
    Out.WallSeconds = Deadline.Spent();
    return Out;
}

FString VerdictOf(const FSearch& S, FString& Code)
{
    if (S.bGenerate && S.Made.Outcome != FGenerated::Placed)
    {
        static const TCHAR* const Outcomes[] = {TEXT("placed"), TEXT("unplaceable"), TEXT("exhausted"), TEXT("timeout"), TEXT("error")};
        static const TCHAR* const OutcomeCodes[] = {TEXT(""), TEXT("PUZZLE_UNPLACEABLE"), TEXT("PUZZLE_EXHAUSTED"), TEXT("PUZZLE_TIMEOUT"), TEXT("PUZZLE_ERROR")};
        Code = OutcomeCodes[S.Made.Outcome];
        return Outcomes[S.Made.Outcome];
    }
    static const TCHAR* const Verdicts[] = {TEXT("solvable"), TEXT("unsolvable"), TEXT("timeout"), TEXT("error")};
    static const TCHAR* const VerdictCodes[] = {TEXT("PROOF_FAULT"), TEXT("PUZZLE_UNSOLVABLE"), TEXT("PUZZLE_TIMEOUT"), TEXT("PUZZLE_ERROR")};
    Code = S.Plan.Verdict == FPlan::Solvable && S.Plan.bReplayed ? FString() : FString(VerdictCodes[S.Plan.Verdict]);
    return Verdicts[S.Plan.Verdict];
}

bool SameLevel(const FSpec& Now, const FSpec& Then)
{
    if (Now.Platforms.Num() != Then.Platforms.Num() || Now.Start != Then.Start || Now.Goal != Then.Goal || !SameBody(Now.Body, Then.Body))
    {
        return false;
    }
    for (int32 P = 0; P < Now.Platforms.Num(); ++P)
    {
        const FPlatform& A = Now.Platforms[P];
        const FPlatform& B = Then.Platforms[P];
        if (A.Name != B.Name || A.Min != B.Min || A.Max != B.Max || A.Top != B.Top)
        {
            return false;
        }
    }
    return true;
}
} // namespace McpPuzzle
