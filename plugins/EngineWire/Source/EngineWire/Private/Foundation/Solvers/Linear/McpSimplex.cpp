// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Linear/McpSimplex.h"

namespace McpSimplex
{
namespace
{
constexpr double Eps = 1.0e-9;
}

FSolution Maximize(const FProgram& Program)
{
    FSolution Solution;
    const int32 N = Program.Objective.Num();
    const int32 M = Program.Rows.Num();
    if (Program.Bounds.Num() != M)
    {
        return Solution;
    }
    for (int32 Row = 0; Row < M; ++Row)
    {
        if (Program.Rows[Row].Num() != N || Program.Bounds[Row] < 0.0)
        {
            return Solution;
        }
    }
    // Tableau: M constraint rows over N structural and M slack columns, then the right-hand side; the last row holds
    // the reduced costs (negated objective) and the value.
    const int32 Width = N + M + 1;
    TArray<double> T;
    T.SetNumZeroed((M + 1) * Width);
    auto At = [&T, Width](int32 Row, int32 Col) -> double& { return T[Row * Width + Col]; };
    TArray<int32> Basis;
    Basis.SetNumUninitialized(M);
    for (int32 Row = 0; Row < M; ++Row)
    {
        for (int32 Col = 0; Col < N; ++Col)
        {
            At(Row, Col) = Program.Rows[Row][Col];
        }
        At(Row, N + Row) = 1.0;
        At(Row, Width - 1) = Program.Bounds[Row];
        Basis[Row] = N + Row;
    }
    for (int32 Col = 0; Col < N; ++Col)
    {
        At(M, Col) = -Program.Objective[Col];
    }

    for (int32 Iteration = 0;; ++Iteration)
    {
        if (Iteration >= Program.MaxIterations)
        {
            Solution.Status = EStatus::IterationLimit;
            return Solution;
        }
        int32 Enter = INDEX_NONE; // Bland: the lowest column that improves
        for (int32 Col = 0; Col < N + M; ++Col)
        {
            if (At(M, Col) < -Eps)
            {
                Enter = Col;
                break;
            }
        }
        if (Enter == INDEX_NONE)
        {
            break;
        }
        int32 Leave = INDEX_NONE;
        double Best = 0.0;
        for (int32 Row = 0; Row < M; ++Row)
        {
            const double Coef = At(Row, Enter);
            if (Coef > Eps)
            {
                const double Ratio = At(Row, Width - 1) / Coef;
                if (Leave == INDEX_NONE || Ratio < Best - Eps || (FMath::Abs(Ratio - Best) <= Eps && Basis[Row] < Basis[Leave]))
                {
                    Leave = Row;
                    Best = Ratio;
                }
            }
        }
        if (Leave == INDEX_NONE)
        {
            Solution.Status = EStatus::Unbounded;
            return Solution;
        }
        const double Pivot = At(Leave, Enter);
        for (int32 Col = 0; Col < Width; ++Col)
        {
            At(Leave, Col) /= Pivot;
        }
        for (int32 Row = 0; Row <= M; ++Row)
        {
            const double Factor = Row == Leave ? 0.0 : At(Row, Enter);
            if (FMath::Abs(Factor) > 0.0)
            {
                for (int32 Col = 0; Col < Width; ++Col)
                {
                    At(Row, Col) -= Factor * At(Leave, Col);
                }
            }
        }
        Basis[Leave] = Enter;
    }
    Solution.Status = EStatus::Optimal;
    Solution.X.SetNumZeroed(N);
    for (int32 Row = 0; Row < M; ++Row)
    {
        if (Basis[Row] < N)
        {
            Solution.X[Basis[Row]] = FMath::Max(0.0, At(Row, Width - 1));
        }
    }
    for (int32 Col = 0; Col < N; ++Col)
    {
        Solution.Value += Program.Objective[Col] * Solution.X[Col];
    }
    return Solution;
}
} // namespace McpSimplex
