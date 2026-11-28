// Copyright (c) 2025 EngineWire Contributors
//
// The spin proof (McpVehicleProof.h): a validated flow per box of held inputs, then an invariant Lyapunov ellipse.

#include "Vehicle/McpVehicleProof.h"

#include "Vehicle/McpVehicleEllipse.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"
#include "Foundation/Solvers/Validated/McpTaylorFlow.h"
#include "Async/ParallelFor.h"
#include "HAL/PlatformTime.h"

namespace McpVehicle
{
namespace
{
using namespace Spin;

struct FBoxResult
{
    bool bProved = false;
    double SideSlipDeg = 0.0;
    double SettledBy = 0.0;
    FString Why;
};

FBoxResult ProveBox(const FVehicle& V, const FSpinBox& Box, const FInputs& In, bool bFromStart)
{
    FBoxResult Out;
    const double U = Box.Speed;
    const double MaxLat = U * FMath::Tan(FMath::DegreesToRadians(Box.SideSlipMaxDeg));
    FEllipse E;
    if (!EllipseAt(V, U, In, E))
    {
        Out.Why = TEXT("no stable steady turn at the box's middle input");
        return Out;
    }
    const int32 Order = 5;
    const TArray<FTaylorModel> Start = {FTaylorModel::Variable(4, Order, 0, 0.0, 1.0), FTaylorModel::Variable(4, Order, 1, 0.0, 0.002),
                                        FTaylorModel::Variable(4, Order, 2, 0.5 * (In.Lo + In.Hi), FMath::Max(1e-9, 0.5 * (In.Hi - In.Lo)))};
    McpValidated::FFlowSettings Settings;
    Settings.Order = Order;
    // Steps short against the fastest mode: a step's enclosure spans the motion over it, and where that motion crosses
    // a tyre's grip edge the relaxation of the clip grows with that span, so a long step that still verifies loses
    // the dependence that makes the flow contract.
    Settings.MaxStep = FMath::Clamp(0.15 / FMath::Max(E.Rate, 1.0), 0.0005, 0.05);
    Settings.Step = Settings.MaxStep;
    // a box whose flow needs steps far below that is failing to contract: it is split rather than crawled through
    Settings.MinStep = Settings.MaxStep / 1024.0;
    Settings.MaxWidth = 10.0 * MaxLat;
    double Worst = 0.0, NextTry = 0.3;
    bool bSettled = false;
    // Is the set reached (models over the start box) inside an ellipse that lies inside the bound and whose boundary
    // moves inwards for every input of the box? Then the motion never leaves it.
    auto Certify = [&](const TArray<FTaylorModel>& Reached, double At) {
        const double C0 = Level(E, Reached[0], Reached[1], Reached[2]).Bound().Hi;
        // larger ellipses until one is inward or reaches past the bound: where the box holds a wheel's grip edge its
        // steady turns leave the chord the centre follows, and only an ellipse that holds them all can be inward
        for (double Grow = 1.05; Grow < 1e6; Grow *= 2.0)
        {
            const double C = C0 * Grow;
            const double Reach = FMath::Max(FMath::Abs(E.Hat[0] + (In.Lo - E.Mid) * E.Grad[0]), FMath::Abs(E.Hat[0] + (In.Hi - E.Mid) * E.Grad[0])) * SV
                + SV * FMath::Sqrt(C * E.PinvVV);
            if (!FMath::IsFinite(C) || Reach > MaxLat)
            {
                return false;
            }
            if (Inwards(V, U, In, E, FMath::Sqrt(C), Box.bAffine, Box.MaxPatches))
            {
                Worst = FMath::Max(Worst, Reach);
                Out.SettledBy = At;
                bSettled = true;
                return true;
            }
        }
        return false;
    };
    const McpValidated::FFlowResult Run = McpValidated::Flow(
        Start,
        [&](const TArray<FTaylorModel>& X, TArray<FTaylorModel>& R) {
            FTaylorModel DLat, DYaw;
            RatesModel(V, U, X[0], X[1], SteerModels(In, X[2], Box.bAffine), DLat, DYaw);
            R = {DLat, DYaw, X[2] * 0.0};
        },
        Box.Settle, Settings,
        [&](const McpValidated::FFlowStep& Step) {
            Worst = FMath::Max(Worst, Step.Enclosure[0].Mag());
            if (Worst > MaxLat)
            {
                Out.Why = FString::Printf(TEXT("the sideslip bound grew past %.3g deg by %.2f s"), Box.SideSlipMaxDeg, Step.T1);
                return false;
            }
            if (Step.T1 < NextTry)
            {
                return true;
            }
            NextTry = Step.T1 + 0.3;
            TArray<FTaylorModel> End;
            for (const FTaylorModel& M : Step.Models)
            {
                End.Add(M.Substitute(3, 1.0));
            }
            return !Certify(End, Step.T1);
        });
    if (!bSettled && bFromStart)
    {
        // The flow did not settle (its enclosure grew through the transient): from straight running itself, an
        // ellipse about the box's turns that already holds the start needs no flow, at a looser bound.
        const FString FlowWhy = Out.Why;
        Worst = 0.0;
        if (!Certify(Start, 0.0))
        {
            Out.Why = FlowWhy;
        }
        else
        {
            Out.Why.Reset();
        }
    }
    Out.bProved = bSettled;
    Out.SideSlipDeg = FMath::RadiansToDegrees(FMath::Atan(Worst / U));
    if (!bSettled && Out.Why.IsEmpty())
    {
        Out.Why = Run.bProved ? FString::Printf(TEXT("not settled into an invariant ellipse by %.3g s"), Box.Settle) : Run.Why;
    }
    return Out;
}
/** Where the steady turn of a held input keeps a wheel at its grip edge (within 3%), the sideslip there is restored by
 *  nothing past it (a clipped wheel's force does not grow), so no ellipse about it is inward: said, for the why. */
FString EdgeOf(const FVehicle& V, double U, const TArray<double>& Delta)
{
    const FSteady Turn = SteadyTurn(V, U, Delta);
    FString Wheels;
    for (int32 I = 0; Turn.bFound && I < Turn.GripUse.Num(); ++I)
    {
        if (FMath::Abs(Turn.GripUse[I] - 1.0) < 0.03)
        {
            Wheels += FString::Printf(TEXT("%s%d (%s)"), Wheels.IsEmpty() ? TEXT("") : TEXT(", "), I, V.Wheels[I].Axle == 0 ? TEXT("front") : TEXT("rear"));
        }
    }
    return Wheels.IsEmpty() ? FString() : FString::Printf(TEXT("; its steady turn holds wheels %s at their grip edge, where a clipped tyre's force no longer restores the sideslip"), *Wheels);
}
} // namespace

double FlySideSlip(const FVehicle& Vehicle, double Speed, const TArray<double>& Delta, double Seconds)
{
    double X[2] = {0.0, 0.0}, Most = 0.0;
    const double H = 0.002;
    auto F = [&](const double* S, double* R) { Rates<double>(Vehicle, Speed, S[0], S[1], Delta, R[0], R[1]); };
    for (double T = 0.0; T < Seconds; T += H)
    {
        double K1[2], K2[2], K3[2], K4[2], Y[2];
        F(X, K1);
        Y[0] = X[0] + 0.5 * H * K1[0], Y[1] = X[1] + 0.5 * H * K1[1];
        F(Y, K2);
        Y[0] = X[0] + 0.5 * H * K2[0], Y[1] = X[1] + 0.5 * H * K2[1];
        F(Y, K3);
        Y[0] = X[0] + H * K3[0], Y[1] = X[1] + H * K3[1];
        F(Y, K4);
        for (int32 I = 0; I < 2; ++I)
        {
            X[I] += H / 6.0 * (K1[I] + 2.0 * K2[I] + 2.0 * K3[I] + K4[I]);
        }
        Most = FMath::Max(Most, FMath::Abs(FMath::RadiansToDegrees(FMath::Atan2(X[0], Speed))));
        if (!FMath::IsFinite(X[0]) || Most > 90.0)
        {
            return 90.0;
        }
    }
    return Most;
}

FSpinProof ProveSpin(const FVehicle& Vehicle, const FSpinBox& Box, FSteerLaw SteerAt)
{
    FSpinProof Out;
    // the inputs most likely to spin it, flown first
    for (const double Input : {1.0, -1.0, 0.75, -0.75, 0.5, -0.5, 0.25, -0.25})
    {
        TArray<double> Delta;
        SteerAt(Input * Box.InputMax, Delta);
        const double Flown = FlySideSlip(Vehicle, Box.Speed, Delta, Box.Settle);
        if (Flown > Out.FlownSideSlipDeg)
        {
            Out.FlownSideSlipDeg = Flown, Out.WorstInput = Input * Box.InputMax;
        }
    }
    if (Out.FlownSideSlipDeg > Box.SideSlipMaxDeg)
    {
        Out.Verdict = FSpinProof::EVerdict::Violated;
        Out.Why = FString::Printf(TEXT("a held input of %.2f reached %.1f deg of sideslip"), Out.WorstInput, Out.FlownSideSlipDeg);
        return Out;
    }
    struct FTodo { double Lo, Hi; int32 Depth; };
    TArray<FTodo> Todo = {{-Box.InputMax, 0.0, 0}, {0.0, Box.InputMax, 0}};
    const double Began = FPlatformTime::Seconds();
    // in rounds: every box of a round is proved at once (they are independent), the unproved ones split for the next
    while (Todo.Num() > 0)
    {
        TArray<FInputs> Inputs; // the steering law is read here, on the calling thread
        for (const FTodo& Each : Todo)
        {
            Inputs.Add(InputsOf(SteerAt, Each.Lo, Each.Hi));
        }
        TArray<FBoxResult> Results;
        Results.SetNum(Todo.Num());
        TArray<bool> bRan;
        bRan.Init(false, Todo.Num());
        ParallelFor(Todo.Num(), [&](int32 Index) {
            if (FPlatformTime::Seconds() - Began <= Box.MaxSeconds)
            {
                // the flow first, for the tightest bound; at the finest split, also straight from the start
                Results[Index] = ProveBox(Vehicle, Box, Inputs[Index], Todo[Index].Depth >= Box.MaxDepth);
                bRan[Index] = true;
            }
        });
        TArray<FTodo> Next;
        int32 Skipped = 0;
        for (int32 Index = 0; Index < Todo.Num(); ++Index)
        {
            const FTodo& Each = Todo[Index];
            const FBoxResult& Result = Results[Index];
            if (!bRan[Index])
            {
                ++Skipped;
                continue;
            }
            if (Result.bProved)
            {
                ++Out.Boxes;
                Out.ProvedSideSlipDeg = FMath::Max(Out.ProvedSideSlipDeg, Result.SideSlipDeg);
                Out.SettledBy = FMath::Max(Out.SettledBy, Result.SettledBy);
                continue;
            }
            if (Each.Depth < Box.MaxDepth)
            {
                const double Mid = 0.5 * (Each.Lo + Each.Hi);
                Next.Add({Each.Lo, Mid, Each.Depth + 1});
                Next.Add({Mid, Each.Hi, Each.Depth + 1});
                continue;
            }
            ++Out.Unproved;
            TArray<double> Delta;
            SteerAt(0.5 * (Each.Lo + Each.Hi), Delta);
            const double Flown = FlySideSlip(Vehicle, Box.Speed, Delta, Box.Settle);
            if (Flown > Out.FlownSideSlipDeg)
            {
                Out.FlownSideSlipDeg = Flown, Out.WorstInput = 0.5 * (Each.Lo + Each.Hi);
            }
            if (Out.Why.IsEmpty())
            {
                Out.Why = FString::Printf(TEXT("inputs %.4g to %.4g: %s%s"), Each.Lo, Each.Hi, *Result.Why, *EdgeOf(Vehicle, Box.Speed, Delta));
            }
        }
        if (Skipped > 0 || (Next.Num() > 0 && FPlatformTime::Seconds() - Began > Box.MaxSeconds))
        {
            // out of time: the boxes not run and every split left are unproved
            const int32 Left = Skipped + Next.Num();
            Out.Unproved += Left;
            Out.Why = FString::Printf(TEXT("the proof's %.0f s budget ran out with %d input boxes left (proofSeconds gives it more)%s%s"), Box.MaxSeconds, Left,
                                      Out.Why.IsEmpty() ? TEXT("") : TEXT("; "), *Out.Why);
            break;
        }
        Todo = MoveTemp(Next);
    }
    Out.Verdict = Out.FlownSideSlipDeg > Box.SideSlipMaxDeg ? FSpinProof::EVerdict::Violated
        : Out.Unproved == 0 ? FSpinProof::EVerdict::Proved : FSpinProof::EVerdict::Unproved;
    return Out;
}
} // namespace McpVehicle
