// Copyright (c) 2025 EngineWire Contributors
//
// A jump's flight as CharacterMovement moves it (McpPuzzleAir.h). In the air (PhysFalling) the vertical speed falls
// by gravity each step and the position moves by the steps' mean speed, so the height is the parabola at every step;
// a step of at most StepSeconds (MaxSimulationTimeStep) is swept in a straight line, which lies below the parabola by
// at most g dt^2 / 8.
// The horizontal speed (CalcVelocity with the falling friction and braking):
//   held forward, it grows by AirControl times the run acceleration (GetFallingLateralAcceleration clamps that push to
//   the run acceleration itself, so AirControl counts up to 1; with none, nothing pushes and the body brakes as with
//   no input) until it reaches the run speed, so the flight is
//   X(t) = V t + p t^2 / 2 - p max(0, t - tc)^2 / 2, tc = (cap - V) / p; the most uses the most push and speed, the
//   least the least. A launch of at least AirControlBoostVelocityThreshold is never boosted.
//   with no input, ApplyVelocityBraking takes Euler substeps of at most 1/20 s: v <- v - (k v + D) dt, and stops it
//   below BRAKE_TO_STOP_VELOCITY (10 cm/s; 0.01 with no braking). One substep of length h is the exact solution of
//   v' = -k' v - D'' over h for k' = -ln(1 - k h) / h, D'' = D k' / k, and a shorter one never slows it more (both are
//   concave in the step), so v stays above the solution w of that equation; less the stopping speed its integral,
//   (V + B)(1 - e^(-k' t)) / k' - (B + v_s) t with B = D'' / k', is the least distance until w reaches v_s.
// Both are bounds over every body of the box at once: X grows with the push and the cap, and the least ignores the
// input (a forward input only adds to it).

#include "Puzzle/McpPuzzleAir.h"

namespace McpPuzzle
{
namespace
{
constexpr double BrakeStep = 0.0500000008; // ApplyVelocityBraking's longest substep, 1/20 s as a float holds it

FInterval AirMax0(const FInterval& A) { return FInterval(FMath::Max(0.0, A.Lo), FMath::Max(0.0, A.Hi)); }

/** X(T) with the input held forward, pushed by Push up to Cap: an interval whose Lo and Hi bound it. */
FInterval AirForward(double V, double Cap, const FInterval& Push, const FInterval& T)
{
    if (Push.Lo <= 0.0)
    {
        return FInterval(V) * T;
    }
    const FInterval Tc = AirMax0((FInterval(Cap) - FInterval(V)) / Push);
    const FInterval Over = AirMax0(T - Tc);
    return FInterval(V) * T + FInterval(0.5) * Push * Sqr(T) - FInterval(0.5) * Push * Sqr(Over);
}

/** The least distance with no input by time T. */
double AirCoast(const FAir& Air, double T)
{
    if (Air.bMayStop)
    {
        return 0.0;
    }
    const double V = Air.V;
    if (Air.Kp == 0.0 && Air.Dp == 0.0)
    {
        return (FInterval(V) * FInterval(T)).Lo;
    }
    const double Ahead = FMath::Max(0.0, V - Air.VStop);
    if (Air.Kp == 0.0)
    {
        // w = V - D'' t: the distance it makes above the stopping speed, until w reaches it
        const double Tau = McpValidated::Down(Ahead / Air.Dp, 2);
        const FInterval Tt(FMath::Min(T, Tau));
        return (FInterval(Ahead) * Tt - FInterval(0.5) * FInterval(Air.Dp) * Sqr(Tt)).Lo;
    }
    const FInterval K(Air.Kp), B = FInterval(Air.Dp) / K;
    const double Tau = V > Air.VStop ? McpValidated::Down(std::log((V + B.Hi) / (B.Hi + Air.VStop)) / Air.Kp, 8) : 0.0;
    const FInterval Tt(FMath::Min(T, FMath::Max(0.0, Tau)));
    const FInterval Kept = FInterval(1.0) - Exp(-(K * Tt));
    return ((FInterval(V) + B) * Kept / K - (B + FInterval(Air.VStop)) * Tt).Lo;
}

/** The first T in [0, Until] at which Reached(T) holds (it holds from some time on), or Until. */
double AirSearch(double Until, TFunctionRef<bool(double)> Reached, bool bLatest)
{
    double Lo = 0.0, Hi = Until;
    if (!Reached(Until))
    {
        return Until;
    }
    for (int32 Step = 0; Step < 60 && Hi - Lo > 1e-9; ++Step)
    {
        const double Mid = 0.5 * (Lo + Hi);
        (Reached(Mid) ? Hi : Lo) = Mid;
    }
    return bLatest ? Hi : Lo;
}
} // namespace

FAir AirOf(const FBody& Body, double V, bool bHandsFree)
{
    FAir Air;
    const double Control = FMath::Clamp(Body.AirControl, 0.0, 1.0);
    // with no air control a held input pushes nothing, and CalcVelocity brakes a body with no push as with no input
    Air.V = V, Air.bHandsFree = bHandsFree || Control <= 0.0;
    Air.PushLo = Control > 0.0 ? FInterval(Control) * FInterval(Body.Accel.Lo) : FInterval(0.0);
    Air.PushHi = Control > 0.0 ? FInterval(Control) * FInterval(Body.Accel.Hi) : FInterval(0.0);
    Air.CapLo = Body.Speed.Lo, Air.CapHi = Body.Speed.Hi;
    const FInterval Chord = Sqr(FInterval(Body.StepSeconds)) / FInterval(8.0);
    Air.SlackMost = (Air.PushHi * Chord).Hi;
    const double K = FMath::Max(0.0, Body.AirFriction), D = FMath::Max(0.0, Body.AirBrake);
    if (Air.bHandsFree && (K > 0.0 || D > 0.0))
    {
        const double Kh = McpValidated::Up(K * BrakeStep);
        Air.bMayStop = Kh >= 1.0;
        Air.VStop = D > 0.0 ? 10.0 : 0.01;
        if (!Air.bMayStop && K > 0.0)
        {
            const double L = McpValidated::Up(-std::log1p(-Kh), 4);
            Air.Kp = McpValidated::Up(L / BrakeStep, 2);
            Air.Dp = McpValidated::Up(D * McpValidated::Up(L / McpValidated::Down(K * BrakeStep), 2), 2);
        }
        else
        {
            Air.Dp = D;
        }
    }
    Air.SlackLeast = Air.bHandsFree ? ((FInterval(Air.Kp) * FInterval(V) + FInterval(Air.Dp)) * Chord).Hi : (Air.PushLo * Chord).Hi;
    return Air;
}

double AirMost(const FAir& Air, double T)
{
    return McpValidated::Up(AirForward(Air.V, Air.CapHi, Air.PushHi, FInterval(FMath::Max(0.0, T))).Hi + Air.SlackMost);
}

double AirLeast(const FAir& Air, double T)
{
    const double Made = Air.bHandsFree ? AirCoast(Air, FMath::Max(0.0, T)) : AirForward(Air.V, Air.CapLo, Air.PushLo, FInterval(FMath::Max(0.0, T))).Lo;
    return McpValidated::Down(Made - Air.SlackLeast);
}

double AirFirstAt(const FAir& Air, double X, double Until)
{
    return AirSearch(Until, [&Air, X](double T) { return AirMost(Air, T) >= X; }, false);
}

double AirLastAt(const FAir& Air, double X, double Until)
{
    return AirSearch(Until, [&Air, X](double T) { return AirLeast(Air, T) >= X; }, true);
}

double AirLowest(const FBody& Body, double T)
{
    const FInterval Tt(T);
    const FInterval Z = FInterval(Body.Jump.Lo) * Tt - FInterval(0.5) * FInterval(Body.Gravity.Hi) * Sqr(Tt);
    return McpValidated::Down(Z.Lo - (FInterval(Body.Gravity.Hi) * Sqr(FInterval(Body.StepSeconds)) / FInterval(8.0)).Hi);
}
} // namespace McpPuzzle
