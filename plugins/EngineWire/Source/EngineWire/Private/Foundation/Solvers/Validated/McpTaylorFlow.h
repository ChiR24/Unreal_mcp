// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpTaylorModel.h"

// Validated flow of an ordinary differential equation x' = f(x) (Foundation/Solvers/Validated): the Taylor model
// integrator of Berz and Makino ("Verified integration of ODEs and flows using differential algebraic methods on
// high-order Taylor models", Reliable Computing 1998). The initial state is a vector of Taylor models in up to 7
// uncertain quantities (an insertion error, a release angle, a speed range), so one run covers every start in the box.
// Each step of length h maps time to the last model variable tau in [-1, 1] (t = t0 + h (tau + 1) / 2) and:
//   1. iterates the Picard operator  x(t) = x0 + integral of f(x)  on polynomials Order + 1 times: the flow's Taylor
//      polynomial in the start and the time;
//   2. proves a remainder J by the Schauder fixed-point test: the operator applied to P + J must land strictly inside
//      P + J, so the true solution of every start in the box lies in it; J is widened and tried again a few times,
//      and the step halved if it never lands inside;
//   3. evaluates P + J at tau = 1: the next step's start, still a model of the uncertain quantities.
// The enclosure of each step (every state over the step's whole time span, every start) is what a caller checks a
// safety or reach claim against. With one uncertain variable per state (a box of starts of full dimension), each
// step's remainder is folded back into the polynomial by shrink wrapping (McpTaylorWrap.cpp), so it does not compound;
// with fewer variables, or where the proof of a wrap fails, the remainder is carried and grows, and the run stops,
// unproved, once a bound passes MaxWidth. Not done: QR preconditioning (Makino and Berz 2009).
namespace McpValidated
{
/** f: the rate of each state, given the states (models over the uncertain quantities and tau). Autonomous: a time
 *  dependence is a state of its own whose rate is 1. */
using FOdeField = TFunctionRef<void(const TArray<FTaylorModel>& State, TArray<FTaylorModel>& OutRate)>;

struct FFlowSettings
{
    int32 Order = 6;
    double Step = 0.1;       // first step; grows by a fifth after a step proved at the first try, halves on a failure
    double MinStep = 1e-6;   // below this the run stops, unproved
    double MaxStep = 1e30;
    double MaxWidth = 1e9;   // a state's enclosure wider than this stops the run, unproved
    int32 MaxSteps = 5000;
    bool bShrinkWrap = true; // fold each step's remainder into the box when there are as many variables as states
};

struct FFlowStep
{
    double T0 = 0.0;
    double T1 = 0.0;
    TArray<FInterval> Enclosure; // each state over [T0, T1] and every start
    TArray<FTaylorModel> Models; // each state as a model of the uncertain quantities and tau
};

struct FFlowResult
{
    bool bProved = false;     // every step proved up to the duration (or until OnStep stopped it)
    bool bStopped = false;    // OnStep asked to stop
    double ReachedTime = 0.0;
    int32 Steps = 0;
    int32 Wraps = 0;          // steps whose remainder was folded into the box
    FString Why;              // when not proved
    TArray<FTaylorModel> Final; // the states at ReachedTime, models of the uncertain quantities
};

/** Folds State's remainders into its polynomials by growing the box of its first State.Num() variables (the last is
 *  time); false, State untouched, when the states and variables do not match or the fold cannot be proved. */
ENGINEWIRE_API bool ShrinkWrap(TArray<FTaylorModel>& State, double& OutFactor);

/** The flow from Initial (models whose last variable is kept for time and unused) for Duration. OnStep sees every
 *  proved step in order and returns false to stop (a claim decided early). */
ENGINEWIRE_API FFlowResult Flow(const TArray<FTaylorModel>& Initial, FOdeField Field, double Duration,
                                const FFlowSettings& Settings, TFunctionRef<bool(const FFlowStep&)> OnStep);
} // namespace McpValidated
