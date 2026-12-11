// Copyright (c) 2025 EngineWire Contributors
//
// Levenberg-Marquardt and Newton on dual-number Jacobians (see McpDualTune.h).

#include "Foundation/Solvers/Validated/McpDualTune.h"

namespace McpValidated
{
namespace
{
struct FEval
{
    TArray<double> R;
    TArray<TArray<double>> J; // J[i][k] = d r_i / d p_k
    double Cost = 0.0;
};

FEval Evaluate(const TArray<double>& X, FTuneModel Model)
{
    TArray<FDual> Params;
    for (int32 Index = 0; Index < X.Num(); ++Index)
    {
        Params.Add(FDual::Param(X[Index], Index));
    }
    TArray<FDual> Out;
    Model(Params, Out);
    FEval E;
    for (const FDual& Each : Out)
    {
        E.R.Add(Each.V);
        TArray<double>& Row = E.J.AddDefaulted_GetRef();
        for (int32 Index = 0; Index < X.Num(); ++Index)
        {
            Row.Add(Each.D[Index]);
        }
        E.Cost += 0.5 * Each.V * Each.V;
    }
    return E;
}

double Clamp(double X, const FTuneParam& P) { return FMath::Clamp(X, P.Min, P.Max); }
} // namespace

bool SolveLinear(TArray<TArray<double>> A, TArray<double> B, TArray<double>& OutX)
{
    const int32 N = B.Num();
    for (int32 Col = 0; Col < N; ++Col)
    {
        int32 Pivot = Col;
        for (int32 Row = Col + 1; Row < N; ++Row)
        {
            if (FMath::Abs(A[Row][Col]) > FMath::Abs(A[Pivot][Col]))
            {
                Pivot = Row;
            }
        }
        if (FMath::Abs(A[Pivot][Col]) < 1e-300)
        {
            return false;
        }
        Swap(A[Col], A[Pivot]);
        Swap(B[Col], B[Pivot]);
        for (int32 Row = Col + 1; Row < N; ++Row)
        {
            const double F = A[Row][Col] / A[Col][Col];
            for (int32 K = Col; K < N; ++K)
            {
                A[Row][K] -= F * A[Col][K];
            }
            B[Row] -= F * B[Col];
        }
    }
    OutX.SetNumZeroed(N);
    for (int32 Row = N - 1; Row >= 0; --Row)
    {
        double S = B[Row];
        for (int32 K = Row + 1; K < N; ++K)
        {
            S -= A[Row][K] * OutX[K];
        }
        OutX[Row] = S / A[Row][Row];
    }
    return true;
}

FTuneResult Tune(const TArray<FTuneParam>& Params, FTuneModel Model, int32 MaxIterations, double Tolerance)
{
    const int32 N = FMath::Min(Params.Num(), MaxDualParams);
    TArray<double> X;
    for (int32 Index = 0; Index < N; ++Index)
    {
        X.Add(Clamp(Params[Index].Start, Params[Index]));
    }
    FEval Current = Evaluate(X, Model);
    double Mu = -1.0;
    double Nu = 2.0;
    FTuneResult Result;
    for (Result.Iterations = 0; Result.Iterations < MaxIterations; ++Result.Iterations)
    {
        // normal equations J^T J and the gradient g = J^T r
        TArray<TArray<double>> A;
        TArray<double> G;
        A.SetNum(N);
        G.SetNumZeroed(N);
        for (int32 P = 0; P < N; ++P)
        {
            A[P].SetNumZeroed(N);
            for (int32 Q = 0; Q < N; ++Q)
            {
                for (int32 I = 0; I < Current.R.Num(); ++I)
                {
                    A[P][Q] += Current.J[I][P] * Current.J[I][Q];
                }
            }
            for (int32 I = 0; I < Current.R.Num(); ++I)
            {
                G[P] += Current.J[I][P] * Current.R[I];
            }
        }
        // a parameter at a bound whose gradient pushes it out takes no part (projected gradient)
        double GradNorm = 0.0;
        for (int32 P = 0; P < N; ++P)
        {
            const bool bHeld = (X[P] <= Params[P].Min && G[P] > 0.0) || (X[P] >= Params[P].Max && G[P] < 0.0);
            GradNorm = FMath::Max(GradNorm, bHeld ? 0.0 : FMath::Abs(G[P]));
        }
        if (GradNorm < Tolerance)
        {
            Result.bConverged = true;
            break;
        }
        if (Mu < 0.0)
        {
            double MaxDiag = 0.0;
            for (int32 P = 0; P < N; ++P)
            {
                MaxDiag = FMath::Max(MaxDiag, A[P][P]);
            }
            Mu = 1e-3 * FMath::Max(MaxDiag, 1e-12);
        }
        TArray<TArray<double>> Damped = A;
        TArray<double> MinusG;
        for (int32 P = 0; P < N; ++P)
        {
            Damped[P][P] += Mu * FMath::Max(A[P][P], 1e-12);
            MinusG.Add(-G[P]);
        }
        TArray<double> Step;
        if (!SolveLinear(Damped, MinusG, Step))
        {
            Mu *= Nu;
            Nu *= 2.0;
            continue;
        }
        TArray<double> Trial = X;
        double StepNorm = 0.0;
        for (int32 P = 0; P < N; ++P)
        {
            Trial[P] = Clamp(X[P] + Step[P], Params[P]);
            StepNorm = FMath::Max(StepNorm, FMath::Abs(Trial[P] - X[P]) / (1.0 + FMath::Abs(X[P])));
        }
        const FEval Next = Evaluate(Trial, Model);
        // gain ratio: actual decrease over the decrease the damped model predicted
        double Predicted = 0.0;
        for (int32 P = 0; P < N; ++P)
        {
            const double D = Trial[P] - X[P];
            Predicted += 0.5 * D * (Mu * FMath::Max(A[P][P], 1e-12) * D - G[P]);
        }
        const double Rho = Predicted > 0.0 ? (Current.Cost - Next.Cost) / Predicted : -1.0;
        if (Rho > 0.0)
        {
            X = Trial;
            Current = Next;
            Mu *= FMath::Max(1.0 / 3.0, 1.0 - FMath::Pow(2.0 * Rho - 1.0, 3.0));
            Nu = 2.0;
        }
        else
        {
            Mu *= Nu;
            Nu *= 2.0;
        }
        if (StepNorm < Tolerance * 1e-2 || Current.Cost < Tolerance * Tolerance)
        {
            Result.bConverged = true;
            break;
        }
    }
    Result.Values = X;
    Result.Residuals = Current.R;
    Result.Jacobian = Current.J;
    Result.Cost = Current.Cost;
    for (int32 P = 0; P < N; ++P)
    {
        Result.AtBound.Add(X[P] <= Params[P].Min || X[P] >= Params[P].Max);
    }
    return Result;
}

bool SolveNewton(TArray<double>& InOutX, FTuneModel Equations, int32 MaxIterations, double Tolerance)
{
    FEval Current = Evaluate(InOutX, Equations);
    for (int32 Iteration = 0; Iteration < MaxIterations; ++Iteration)
    {
        if (FMath::Sqrt(2.0 * Current.Cost) < Tolerance)
        {
            return true;
        }
        TArray<double> MinusR;
        for (const double R : Current.R)
        {
            MinusR.Add(-R);
        }
        TArray<double> Step;
        if (Current.R.Num() != InOutX.Num() || !SolveLinear(Current.J, MinusR, Step))
        {
            return false;
        }
        double Scale = 1.0;
        for (int32 Halving = 0; Halving < 30; ++Halving, Scale *= 0.5)
        {
            TArray<double> Trial = InOutX;
            for (int32 Index = 0; Index < Trial.Num(); ++Index)
            {
                Trial[Index] += Scale * Step[Index];
            }
            const FEval Next = Evaluate(Trial, Equations);
            if (Next.Cost < Current.Cost || Halving == 29)
            {
                InOutX = Trial;
                Current = Next;
                break;
            }
        }
    }
    return FMath::Sqrt(2.0 * Current.Cost) < Tolerance;
}
} // namespace McpValidated
