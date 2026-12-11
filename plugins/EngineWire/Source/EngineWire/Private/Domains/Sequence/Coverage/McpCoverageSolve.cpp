// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage's set cover (McpCoverage.h) as a CP-SAT model.
#include "Domains/Sequence/Coverage/McpCoverage.h"

#include "Foundation/Solvers/CpSat/McpCpSat.h"

namespace McpCoverage
{
namespace CoverageSolve
{
constexpr double CostScale = 1000.0; // CP-SAT minimises integers: costs to a thousandth
} // namespace CoverageSolve

bool SolveCover(const FCoverModel& Model, FCoverPlan& Out, FString& OutCode, FString& OutWhy)
{
    using namespace CoverageSolve;
    Out = FCoverPlan();
    TArray<TArray<int32>> ByBeat; // per beat: indices into Model.Covers
    ByBeat.SetNum(Model.Beats);
    for (int32 I = 0; I < Model.Covers.Num(); ++I)
    {
        const FCover& C = Model.Covers[I];
        if (ByBeat.IsValidIndex(C.Beat) && C.Setup >= 0 && C.Setup < Model.Setups)
        {
            ByBeat[C.Beat].Add(I);
        }
    }
    for (int32 B = 0; B < Model.Beats; ++B)
    {
        if (ByBeat[B].IsEmpty())
        {
            Out.Uncovered.Add(B);
        }
    }
    if (!Out.Uncovered.IsEmpty())
    {
        OutCode = TEXT("NO_COVERAGE");
        OutWhy = FString::Printf(TEXT("%d beat(s) no setup covers"), Out.Uncovered.Num());
        return false;
    }
    if (!McpCpSat::Available(OutWhy))
    {
        OutCode = TEXT("SOLVER_UNAVAILABLE");
        return false;
    }
    McpCpSat::FModel M;
    TArray<int32> Y;
    for (int32 K = 0; K < Model.Setups; ++K)
    {
        Y.Add(M.NewBool(FString::Printf(TEXT("y%d"), K)));
    }
    const int32 Side = M.NewBool(TEXT("side")); // true: the +1 side of the line
    TArray<int32> A;
    McpCpSat::FExpr Objective;
    for (int32 K = 0; K < Model.Setups; ++K)
    {
        Objective.Add(Y[K], FMath::RoundToInt64(Model.SetupCost * CostScale));
    }
    for (int32 I = 0; I < Model.Covers.Num(); ++I)
    {
        const FCover& C = Model.Covers[I];
        const int32 Lit = M.NewBool(FString::Printf(TEXT("a%d_%d"), C.Beat, C.Setup));
        A.Add(Lit);
        M.Implies(Lit, {Y[C.Setup]});
        if (C.Side != 0)
        {
            M.Implies(Lit, {C.Side > 0 ? Side : McpCpSat::Not(Side)});
        }
        Objective.Add(Lit, FMath::RoundToInt64(FMath::Max(C.Cost, 0.0) * CostScale));
    }
    for (int32 B = 0; B < Model.Beats; ++B)
    {
        TArray<int32> Lits;
        for (const int32 I : ByBeat[B])
        {
            Lits.Add(A[I]);
        }
        M.ExactlyOne(Lits);
    }
    // Continuity: a cut the rules forbid is never two assignments on consecutive beats.
    for (int32 B = 0; B + 1 < Model.Beats && Model.CutAllowed; ++B)
    {
        for (const int32 I : ByBeat[B])
        {
            for (const int32 J : ByBeat[B + 1])
            {
                const int32 From = Model.Covers[I].Setup, To = Model.Covers[J].Setup;
                if (From != To && !Model.CutAllowed(B, From, To))
                {
                    M.BoolOr({McpCpSat::Not(A[I]), McpCpSat::Not(A[J])});
                    ++Out.ForbiddenCuts;
                }
            }
        }
    }
    // Among edits of equal cost, the one with the fewest cuts: a cut literal per pair of consecutive beats, forced on
    // when the setup changes, and the cost scaled past the most cuts an edit can have, so cuts only order edits whose
    // cost is the same (to the thousandth) and the edit never cuts where no framing asks it to.
    const int64 CutScale = FMath::Max(Model.Beats, 1);
    McpCpSat::FExpr Total;
    for (int32 I = 0; I < Objective.Vars.Num(); ++I)
    {
        Total.Add(Objective.Vars[I], Objective.Coeffs[I] * CutScale);
    }
    for (int32 B = 0; B + 1 < Model.Beats; ++B)
    {
        const int32 Cut = M.NewBool(FString::Printf(TEXT("cut%d"), B));
        for (const int32 I : ByBeat[B])
        {
            TArray<int32> Clause = {McpCpSat::Not(A[I]), Cut}; // a[b][k] and not a[b+1][k] => cut
            for (const int32 J : ByBeat[B + 1])
            {
                if (Model.Covers[J].Setup == Model.Covers[I].Setup)
                {
                    Clause.Add(A[J]);
                }
            }
            M.BoolOr(Clause);
        }
        Total.Add(Cut, 1);
    }
    M.Minimize(Total);
    McpCpSat::FParams Params;
    Params.Seconds = Model.Seconds;
    Params.Workers = 8;
    const McpCpSat::FResult R = McpCpSat::Solve(M, Params);
    Out.Variables = M.NumVars();
    Out.Constraints = M.NumConstraints();
    Out.Seconds = R.WallSeconds;
    if (!R.HasSolution())
    {
        OutCode = R.Status == McpCpSat::EStatus::Infeasible ? TEXT("INFEASIBLE") : TEXT("SOLVER_FAILED");
        OutWhy = R.Status == McpCpSat::EStatus::Infeasible
            ? TEXT("no edit covers every beat on one side of the line without a jump cut, a crossing or a flip")
            : FString::Printf(TEXT("CP-SAT: %s %s"), McpCpSat::StatusName(R.Status), *R.Why);
        return false;
    }
    Out.bOptimal = R.Status == McpCpSat::EStatus::Optimal;
    Out.Objective = R.Evaluate(Objective) / CostScale;
    Out.Side = R.True(Side) ? 1 : -1;
    Out.Setup.Init(INDEX_NONE, Model.Beats);
    for (int32 I = 0; I < Model.Covers.Num(); ++I)
    {
        if (R.True(A[I]))
        {
            Out.Setup[Model.Covers[I].Beat] = Model.Covers[I].Setup;
        }
    }
    for (const int32 K : Out.Setup)
    {
        Out.Used.AddUnique(K);
    }
    return true;
}
} // namespace McpCoverage
