// Copyright (c) 2025 EngineWire Contributors
//
// The flight model's trim and polynomial roots (McpFlight.h).

#include "Flight/McpFlight.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"
#include "Foundation/Solvers/Validated/McpInterval.h"

#include <complex>

namespace McpFlight
{
const TCHAR* TunedName(int32 Index)
{
    static const TCHAR* const Names[NumTuned] = {TEXT("Cmq"), TEXT("Clp"), TEXT("Cnr"), TEXT("Cnb"), TEXT("Clb")};
    return Index >= 0 && Index < NumTuned ? Names[Index] : TEXT("");
}

double& TunedRef(FAircraft& Aircraft, int32 Index)
{
    double* const Slots[NumTuned] = {&Aircraft.Cmq, &Aircraft.Clp, &Aircraft.Cnr, &Aircraft.Cnb, &Aircraft.Clb};
    return *Slots[FMath::Clamp(Index, 0, NumTuned - 1)];
}

TTuned<double> TunedOf(const FAircraft& Aircraft)
{
    FAircraft Copy = Aircraft;
    TTuned<double> Out;
    for (int32 Index = 0; Index < NumTuned; ++Index)
    {
        Out.Values[Index] = TunedRef(Copy, Index);
    }
    return Out;
}

TState<double> TrimState(const FTrim& T)
{
    TState<double> S = {};
    S.U = T.Speed * FMath::Cos(T.Alpha);
    S.W = T.Speed * FMath::Sin(T.Alpha);
    S.Theta = T.Alpha; // level flight: the flight path is horizontal, so pitch equals the angle of attack
    return S;
}

FTrim Trim(const FAircraft& Aircraft, double Speed)
{
    FTrim Out;
    Out.Speed = Speed;
    if (Speed <= 0.0 || Aircraft.Mass <= 0.0 || Aircraft.Area <= 0.0 || Aircraft.Iy <= 0.0)
    {
        Out.Why = TEXT("Trim needs a speed, a mass, a wing area and inertia above 0.");
        return Out;
    }
    const TTuned<double> Tuned = TunedOf(Aircraft);
    // unknowns: angle of attack, elevator, throttle; equations: no acceleration along x and z, no pitching
    TArray<double> X = {0.05, 0.0, 0.3};
    auto Equations = [&](const TArray<FDual>& P, TArray<FDual>& R) {
        TState<FDual> S = {};
        S.U = McpValidated::Cos(P[0]) * Speed;
        S.W = McpValidated::Sin(P[0]) * Speed;
        S.Theta = P[0];
        TControls<FDual> C;
        C.Elevator = P[1];
        C.Throttle = P[2];
        const TState<FDual> D = Derivatives(Aircraft, Tuned, S, C);
        R = {D.U / Aircraft.Gravity, D.W / Aircraft.Gravity, D.Q};
    };
    const bool bSolved = McpValidated::SolveNewton(X, Equations, 60, 1e-11);
    Out.Alpha = X[0];
    Out.Elevator = X[1];
    Out.Throttle = X[2];
    if (!bSolved)
    {
        Out.Why = FString::Printf(TEXT("No steady level flight at %.0f cm/s: Newton did not converge."), Speed);
    }
    else if (Out.Alpha >= Aircraft.StallAlpha)
    {
        Out.Why = FString::Printf(TEXT("Level flight at %.0f cm/s needs %.1f degrees angle of attack, past the stall at %.1f: fly faster."), Speed,
                                  FMath::RadiansToDegrees(Out.Alpha), FMath::RadiansToDegrees(Aircraft.StallAlpha));
    }
    else if (Out.Throttle < 0.0 || Out.Throttle > 1.0)
    {
        Out.Why = FString::Printf(TEXT("Level flight at %.0f cm/s needs throttle %.2f: %s."), Speed, Out.Throttle,
                                  Out.Throttle > 1.0 ? TEXT("more thrust than maxThrust gives") : TEXT("less than no thrust (it glides faster)"));
    }
    else if (FMath::Abs(Out.Elevator) > Aircraft.MaxElevator)
    {
        Out.Why = FString::Printf(TEXT("Level flight at %.0f cm/s needs %.1f degrees of elevator, past its %.1f."), Speed, FMath::RadiansToDegrees(Out.Elevator),
                                  FMath::RadiansToDegrees(Aircraft.MaxElevator));
    }
    else
    {
        Out.bTrimmed = true;
    }
    return Out;
}

void PolyRoots(const TArray<double>& C, TArray<double>& OutRe, TArray<double>& OutIm)
{
    using FC = std::complex<double>;
    const int32 N = C.Num();
    auto Eval = [&C, N](const FC& X, FC& Slope) {
        FC P(1.0, 0.0);
        Slope = FC(0.0, 0.0);
        for (int32 K = N - 1; K >= 0; --K)
        {
            Slope = Slope * X + P;
            P = P * X + C[K];
        }
        return P;
    };
    // Durand-Kerner (Weierstrass) from points on a circle of the Cauchy bound, then Newton to polish each root
    double Bound = 1.0;
    for (const double Each : C)
    {
        Bound = FMath::Max(Bound, 1.0 + FMath::Abs(Each));
    }
    TArray<FC> Z;
    for (int32 K = 0; K < N; ++K)
    {
        Z.Add(std::polar(Bound, 2.0 * McpValidated::Pi * K / N + 0.4));
    }
    for (int32 Pass = 0; Pass < 500; ++Pass)
    {
        double Moved = 0.0;
        for (int32 I = 0; I < N; ++I)
        {
            FC Slope, Den(1.0, 0.0);
            for (int32 J = 0; J < N; ++J)
            {
                Den *= I == J ? FC(1.0, 0.0) : Z[I] - Z[J];
            }
            const FC Step = Eval(Z[I], Slope) / Den;
            Z[I] -= Step;
            Moved = FMath::Max(Moved, std::abs(Step) / FMath::Max(1.0, std::abs(Z[I])));
        }
        if (Moved < 1e-15)
        {
            break;
        }
    }
    OutRe.Reset();
    OutIm.Reset();
    for (FC Root : Z)
    {
        for (int32 Step = 0; Step < 3; ++Step)
        {
            FC Slope;
            const FC P = Eval(Root, Slope);
            if (std::abs(Slope) > 0.0)
            {
                Root -= P / Slope;
            }
        }
        OutRe.Add(Root.real());
        OutIm.Add(FMath::Abs(Root.imag()) < 1e-12 * FMath::Max(1.0, std::abs(Root)) ? 0.0 : Root.imag());
    }
}
} // namespace McpFlight
