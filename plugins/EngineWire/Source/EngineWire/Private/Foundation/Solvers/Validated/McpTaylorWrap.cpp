// Copyright (c) 2025 EngineWire Contributors
//
// Shrink wrapping (Makino and Berz, "Suppression of the wrapping effect by Taylor model-based verified integrators:
// long-term stabilization by shrink wrapping", 2005): when a flow's state x = P(v) + J has as many uncertain variables
// v as states, the remainder J is folded back into the polynomial by growing the box of v: P(v) + J lies inside
// P(q v) for v in [-1, 1]^m, so the next step starts from a pure polynomial and the remainder does not compound step
// after step (the wrapping effect). The factor q is proved, not estimated: with B an approximate inverse of P's
// linear part, every point P(v) + d is P(v + w) for some |w| <= delta, by the fixed point of
//   G(w) = w - B (P(v + w) - P(v) - d),
// which maps |w| <= delta into itself when ||I - B DP|| < 1 over the grown box and
//   delta >= || |B| |J| || / (1 - ||I - B DP||)      (Krawczyk-style contraction bound, infinity norms).

#include "Foundation/Solvers/Validated/McpTaylorFlow.h"
#include "Foundation/Solvers/Validated/McpDualTune.h"

namespace McpValidated
{
bool ShrinkWrap(TArray<FTaylorModel>& State, double& OutFactor)
{
    OutFactor = 1.0;
    const int32 M = State.Num();
    if (M == 0 || State[0].NumVars != M + 1)
    {
        return false;
    }
    double RemMag = 0.0;
    for (const FTaylorModel& Each : State)
    {
        RemMag = FMath::Max(RemMag, Each.Rem.Mag());
    }
    if (RemMag == 0.0)
    {
        return true;
    }
    // B: the inverse of the linear part, column by column
    TArray<TArray<double>> L;
    for (int32 I = 0; I < M; ++I)
    {
        TArray<double>& Row = L.AddDefaulted_GetRef();
        for (int32 J = 0; J < M; ++J)
        {
            Row.Add(State[I].Linear(J));
        }
    }
    TArray<TArray<double>> B;
    B.SetNum(M);
    for (int32 Col = 0; Col < M; ++Col)
    {
        TArray<double> Unit;
        Unit.SetNumZeroed(M);
        Unit[Col] = 1.0;
        TArray<double> X;
        if (!SolveLinear(L, Unit, X))
        {
            return false;
        }
        for (int32 Row = 0; Row < M; ++Row)
        {
            B[Row].Add(X[Row]);
        }
    }
    // || |B| |J| ||
    double BJ = 0.0;
    for (int32 I = 0; I < M; ++I)
    {
        FInterval Sum(0.0);
        for (int32 J = 0; J < M; ++J)
        {
            Sum += FInterval(FMath::Abs(B[I][J])) * FInterval(State[J].Rem.Mag());
        }
        BJ = FMath::Max(BJ, Sum.Hi);
    }
    TArray<TArray<FTaylorModel>> DP;
    for (int32 I = 0; I < M; ++I)
    {
        TArray<FTaylorModel>& Row = DP.AddDefaulted_GetRef();
        for (int32 J = 0; J < M; ++J)
        {
            Row.Add(State[I].Polynomial().Derivative(J));
        }
    }
    double Delta = Up(1.5 * BJ) + 1e-300;
    for (int32 Attempt = 0; Attempt < 8; ++Attempt)
    {
        const double Q = Up(1.0 + Delta);
        TArray<FInterval> Box;
        for (int32 J = 0; J < M; ++J)
        {
            Box.Add(FInterval(-Q, Q));
        }
        Box.Add(FInterval(0.0)); // the time variable: unused in a step's start
        TArray<TArray<FInterval>> D;
        for (int32 I = 0; I < M; ++I)
        {
            TArray<FInterval>& Row = D.AddDefaulted_GetRef();
            for (int32 J = 0; J < M; ++J)
            {
                Row.Add(DP[I][J].BoundOver(Box));
            }
        }
        double NormE = 0.0;
        for (int32 I = 0; I < M; ++I)
        {
            FInterval RowSum(0.0);
            for (int32 K = 0; K < M; ++K)
            {
                FInterval E(I == K ? 1.0 : 0.0);
                for (int32 J = 0; J < M; ++J)
                {
                    E = E - FInterval(B[I][J]) * D[J][K];
                }
                RowSum += FInterval(E.Mag());
            }
            NormE = FMath::Max(NormE, RowSum.Hi);
        }
        if (NormE >= 0.5)
        {
            return false;
        }
        const double Needed = Up(BJ / Down(1.0 - NormE));
        if (Needed <= Delta)
        {
            TArray<double> Factors;
            for (int32 J = 0; J < M; ++J)
            {
                Factors.Add(Q);
            }
            for (FTaylorModel& Each : State)
            {
                Each = Each.Polynomial().Rescale(Factors);
            }
            OutFactor = Q;
            return true;
        }
        Delta = Up(1.2 * Needed);
    }
    return false;
}
} // namespace McpValidated
