// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpDual.h"

// Dual-number tuning (Foundation/Solvers/Validated): fits up to MaxDualParams parameters of a model so its residuals
// (each a target missed, already divided by its tolerance) come out least in squares. The model runs on dual numbers,
// so each pass gives the residuals and their exact Jacobian at once; the step is Levenberg-Marquardt's
// (J^T J + mu diag(J^T J)) dp = -J^T r with Nielsen's damping update (Nielsen 1999, as in Madsen, Nielsen and
// Tingleff, "Methods for non-linear least squares problems", 2004), each parameter held within its bounds by
// projection. The Jacobian at the answer is kept: how much each target moves per unit of each parameter.
namespace McpValidated
{
struct FTuneParam
{
    FString Name;
    double Start = 0.0;
    double Min = -HUGE_VAL;
    double Max = HUGE_VAL;
};

struct FTuneResult
{
    TArray<double> Values;
    TArray<double> Residuals;          // at the answer
    TArray<TArray<double>> Jacobian;   // residual by parameter, at the answer
    double Cost = 0.0;                 // half the sum of squared residuals
    int32 Iterations = 0;
    bool bConverged = false;           // gradient or step below tolerance (a local least-squares answer)
    TArray<bool> AtBound;              // each parameter held at a bound at the answer
};

/** Model: the parameters as duals in, the residuals out (each Param(Values[i], i)). */
using FTuneModel = TFunctionRef<void(const TArray<FDual>& Params, TArray<FDual>& OutResiduals)>;

ENGINEWIRE_API FTuneResult Tune(const TArray<FTuneParam>& Params, FTuneModel Model, int32 MaxIterations = 100, double Tolerance = 1e-10);

/** Newton's method with exact dual-number derivatives for N equations in N unknowns (N <= MaxDualParams), with a
 *  halving line search on the residual norm. True when the residuals fell below Tolerance. */
ENGINEWIRE_API bool SolveNewton(TArray<double>& InOutX, FTuneModel Equations, int32 MaxIterations = 50, double Tolerance = 1e-12);

/** Dense solve of A x = b by Gaussian elimination with partial pivoting; false when A is singular to working precision. */
ENGINEWIRE_API bool SolveLinear(TArray<TArray<double>> A, TArray<double> B, TArray<double>& OutX);
} // namespace McpValidated
