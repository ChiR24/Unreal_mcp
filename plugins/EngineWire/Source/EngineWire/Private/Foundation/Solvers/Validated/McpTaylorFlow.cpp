// Copyright (c) 2025 EngineWire Contributors
//
// The validated flow (see McpTaylorFlow.h): Picard iteration on Taylor models, the Schauder test for the remainder,
// and step control.

#include "Foundation/Solvers/Validated/McpTaylorFlow.h"

namespace McpValidated
{
namespace
{
/** x0 + h/2 * integral over tau of f(X): the Picard operator on models. */
TArray<FTaylorModel> Picard(const TArray<FTaylorModel>& Start, const TArray<FTaylorModel>& X, FOdeField Field, double HalfStep,
                            int32 TimeVar, bool bPolynomialOnly)
{
    TArray<FTaylorModel> Rate;
    Field(X, Rate);
    TArray<FTaylorModel> Out;
    for (int32 Index = 0; Index < Start.Num(); ++Index)
    {
        const FTaylorModel Integral = Rate[Index].Integrate(TimeVar) * HalfStep;
        Out.Add(bPolynomialOnly ? (Start[Index].Polynomial() + Integral.Polynomial()) : (Start[Index] + Integral));
    }
    return Out;
}

/** A guess widened around its middle: twice its radius plus a small floor, so a test can land strictly inside. */
FInterval Widen(const FInterval& Range, double Factor)
{
    const double Mid = Range.Mid();
    const double Radius = 0.5 * (Range.Hi - Range.Lo) * Factor + 1e-15 * (1.0 + FMath::Abs(Mid)) + 1e-300;
    return FInterval(Down(Mid - Radius), Up(Mid + Radius));
}

/** One step of length H from Start; false when no remainder could be proved. */
bool TryStep(const TArray<FTaylorModel>& Start, FOdeField Field, double H, int32 TimeVar, int32 Order, TArray<FTaylorModel>& OutModels,
             int32& OutTries)
{
    const double HalfStep = 0.5 * H;
    TArray<FTaylorModel> P;
    for (const FTaylorModel& Each : Start)
    {
        P.Add(Each.Polynomial());
    }
    for (int32 Iteration = 0; Iteration <= Order; ++Iteration)
    {
        P = Picard(Start, P, Field, HalfStep, TimeVar, true);
    }
    // the first guess: what the operator adds to P when the remainder is 0
    TArray<FInterval> J;
    {
        const TArray<FTaylorModel> Q = Picard(Start, P, Field, HalfStep, TimeVar, false);
        for (int32 Index = 0; Index < P.Num(); ++Index)
        {
            J.Add(Widen((Q[Index] - P[Index]).Bound(), 2.0));
        }
    }
    for (OutTries = 1; OutTries <= 12; ++OutTries)
    {
        TArray<FTaylorModel> Y;
        for (int32 Index = 0; Index < P.Num(); ++Index)
        {
            Y.Add(AddInterval(P[Index], J[Index]));
        }
        const TArray<FTaylorModel> Q = Picard(Start, Y, Field, HalfStep, TimeVar, false);
        bool bInside = true;
        TArray<FInterval> D;
        for (int32 Index = 0; Index < P.Num(); ++Index)
        {
            D.Add((Q[Index] - P[Index]).Bound());
            bInside = bInside && D[Index].IsFinite() && J[Index].ContainsInterior(D[Index]);
        }
        if (bInside)
        {
            // the fixed point lies in the image, so the tighter D is a proved remainder too; and lying in P + D it
            // lies in the image of that as well: a few more applications tighten D to near the operator's own fixed
            // point (the remainder a step truly adds), instead of carrying the widened guess into the next step
            for (int32 Refine = 0; Refine < 4; ++Refine)
            {
                TArray<FTaylorModel> Z;
                for (int32 Index = 0; Index < P.Num(); ++Index)
                {
                    Z.Add(AddInterval(P[Index], D[Index]));
                }
                const TArray<FTaylorModel> R = Picard(Start, Z, Field, HalfStep, TimeVar, false);
                bool bTighter = false;
                for (int32 Index = 0; Index < P.Num(); ++Index)
                {
                    const FInterval Next = (R[Index] - P[Index]).Bound();
                    const FInterval Both(FMath::Max(D[Index].Lo, Next.Lo), FMath::Min(D[Index].Hi, Next.Hi));
                    bTighter = bTighter || Both.Width() < 0.9 * D[Index].Width();
                    D[Index] = Both;
                }
                if (!bTighter)
                {
                    break;
                }
            }
            OutModels.Reset();
            for (int32 Index = 0; Index < P.Num(); ++Index)
            {
                OutModels.Add(AddInterval(P[Index], D[Index]));
            }
            return true;
        }
        for (int32 Index = 0; Index < P.Num(); ++Index)
        {
            if (!D[Index].IsFinite())
            {
                return false;
            }
            // widen only where the image left the guess: widening every state inflates the others' images too, and
            // the inflated image would be carried on as the step's remainder
            if (!J[Index].ContainsInterior(D[Index]))
            {
                J[Index] = Widen(Hull(J[Index], D[Index]), 2.0);
            }
        }
    }
    return false;
}
} // namespace

FFlowResult Flow(const TArray<FTaylorModel>& Initial, FOdeField Field, double Duration, const FFlowSettings& Settings,
                 TFunctionRef<bool(const FFlowStep&)> OnStep)
{
    FFlowResult Result;
    if (Initial.Num() == 0 || Initial[0].NumVars < 1 || Initial[0].NumVars > MaxTaylorVars || Settings.Order < 1
        || Settings.Order > MaxTaylorOrder)
    {
        Result.Why = TEXT("the initial state needs 1 to 8 model variables (the last kept for time) and an order of 1 to 12");
        return Result;
    }
    const int32 TimeVar = Initial[0].NumVars - 1;
    TArray<FTaylorModel> State = Initial;
    double T = 0.0;
    double H = FMath::Min(Settings.Step, Settings.MaxStep);
    while (T < Duration)
    {
        if (Result.Steps >= Settings.MaxSteps)
        {
            Result.Why = FString::Printf(TEXT("stopped at t=%g after %d steps (MaxSteps)"), T, Result.Steps);
            break;
        }
        const double Length = FMath::Min(H, Duration - T);
        TArray<FTaylorModel> Models;
        int32 Tries = 0;
        if (!TryStep(State, Field, Length, TimeVar, Settings.Order, Models, Tries))
        {
            H = 0.5 * Length;
            if (H < Settings.MinStep)
            {
                Result.Why = FString::Printf(TEXT("no remainder proved at t=%g even with a step of %g"), T, Length);
                break;
            }
            continue;
        }
        FFlowStep Step;
        Step.T0 = T;
        Step.T1 = T + Length;
        bool bTooWide = false;
        for (FTaylorModel& Model : Models)
        {
            const FInterval Range = Model.Bound();
            Step.Enclosure.Add(Range);
            bTooWide = bTooWide || !Range.IsFinite() || Range.Width() > Settings.MaxWidth;
        }
        if (bTooWide)
        {
            Result.Why = FString::Printf(TEXT("the enclosure passed %g wide at t=%g: the uncertainty or the duration is too large to prove"),
                                         Settings.MaxWidth, T);
            break;
        }
        Step.Models = Models;
        ++Result.Steps;
        State.Reset();
        for (const FTaylorModel& Model : Models)
        {
            State.Add(Model.Substitute(TimeVar, 1.0));
        }
        double Factor = 1.0;
        if (Settings.bShrinkWrap && ShrinkWrap(State, Factor) && Factor > 1.0)
        {
            ++Result.Wraps;
        }
        T = Step.T1;
        Result.ReachedTime = T;
        if (!OnStep(Step))
        {
            Result.bStopped = true;
            break;
        }
        H = FMath::Min(Settings.MaxStep, Tries == 1 ? Length * 1.2 : Length);
    }
    Result.bProved = Result.Why.IsEmpty();
    Result.Final = State;
    return Result;
}
} // namespace McpValidated
