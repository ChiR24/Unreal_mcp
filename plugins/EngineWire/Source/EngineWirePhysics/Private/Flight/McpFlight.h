// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpDual.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// 6-DOF flight (animation_physics compile_flight, audit_flight). A rigid aircraft in body axes (x forward, y right,
// z down; Etkin and Reid, Dynamics of Flight, ch. 4) under gravity, thrust and a linear stability-derivative
// aerodynamic model with a parabolic drag polar (Nelson, Flight Stability and Automatic Control, ch. 2-5). The model is
// written once over its number type: on double it flies, on dual numbers it trims (Newton) and linearizes (the exact
// Jacobian, whose eigenvalues are the flying-quality modes), on nested duals it gives each mode's sensitivity to the
// tuned derivatives for Levenberg-Marquardt, and on Taylor models it is the validated gust proof. Units: cm, kg, s,
// radians; forces kg cm/s^2 and moments kg cm^2/s^2, as Unreal's physics takes them.
namespace McpFlight
{
using McpValidated::FDual;

/** The aircraft: mass properties (from the physics body), geometry and nondimensional derivatives. */
struct FAircraft
{
    double Mass = 1000.0;
    double Ix = 0.0, Iy = 0.0, Iz = 0.0; // principal inertia about body x, y, z (kg cm^2)
    double Area = 0.0, Chord = 0.0, Span = 0.0;
    double Rho = 1.225e-6;               // air density, kg/cm^3
    double Gravity = 980.0;
    double MaxThrust = 0.0;              // kg cm/s^2 at full throttle
    double CL0 = 0.0, CLa = 4.44, CLq = 3.8, CLde = 0.355;
    double CD0 = 0.035, K = 0.09;
    double Cm0 = 0.0, Cma = -0.683, Cmq = -14.3, Cmde = -0.923;
    double CYb = -0.564, CYdr = 0.157;
    double Clb = -0.074, Clp = -0.410, Clr = 0.107, Clda = -0.134, Cldr = 0.107;
    double Cnb = 0.071, Cnp = -0.0575, Cnr = -0.125, Cnda = -0.0035, Cndr = -0.072;
    double MaxElevator = 0.35, MaxAileron = 0.35, MaxRudder = 0.35; // rad
    double StallAlpha = 0.27;            // rad: the linear lift slope holds below it
};

/** The derivatives Levenberg-Marquardt may move (the damping and weathercock terms: none of them changes the trim). */
enum ETuned : int32
{
    Cmq,
    Clp,
    Cnr,
    Cnb,
    Clb,
    NumTuned
};
const TCHAR* TunedName(int32 Index);
double& TunedRef(FAircraft& Aircraft, int32 Index);

/** Body state: velocity (u, v, w), rates (p, q, r), attitude (phi, theta). Heading does not enter the forces. */
template <typename T> struct TState
{
    T U, V, W, P, Q, R, Phi, Theta;
};

/** Elevator, aileron and rudder (rad) and throttle (0..1); duals when they are trim unknowns. */
template <typename K> struct TControls
{
    K Elevator = 0.0, Aileron = 0.0, Rudder = 0.0, Throttle = 0.0;
};
using FControls = TControls<double>;

/** The tuned derivatives as the model's number type (duals when tuning). */
template <typename T> struct TTuned
{
    T Values[NumTuned];
};
TTuned<double> TunedOf(const FAircraft& Aircraft);

/** dState/dt for state S (velocities relative to the air) and controls Ctl. A steady, uniform wind leaves these
 *  equations as they are (the air mass is an inertial frame), so a gust is the jump it makes in the air-relative state. */
template <typename T, typename C, typename K>
TState<T> Derivatives(const FAircraft& A, const TTuned<C>& Tuned, const TState<T>& S, const TControls<K>& Ctl)
{
    using McpValidated::Cos;
    using McpValidated::Sin;
    using McpValidated::Sqrt;
    const T W = S.W;
    const T Vxz = Sqrt(S.U * S.U + W * W);
    const T Speed = Sqrt(S.U * S.U + S.V * S.V + W * W);
    const T Alpha = W / S.U;          // tan(alpha): the linear model's angle of attack
    const T Beta = S.V / Speed;       // sin(beta)
    const T Qbar = Speed * Speed * (0.5 * A.Rho);
    const T Half = 1.0 / (Speed * 2.0);
    const T Ph = S.P * Half * A.Span, Qh = S.Q * Half * A.Chord, Rh = S.R * Half * A.Span;
    const T CL = Alpha * A.CLa + Qh * A.CLq + (Ctl.Elevator * A.CLde + A.CL0);
    const T CD = CL * CL * A.K + A.CD0;
    const T CY = Beta * A.CYb + Ctl.Rudder * A.CYdr;
    const T Cl = Beta * Tuned.Values[Clb] + Ph * Tuned.Values[Clp] + Rh * A.Clr + (Ctl.Aileron * A.Clda + Ctl.Rudder * A.Cldr);
    const T Cm = Alpha * A.Cma + Qh * Tuned.Values[Cmq] + (Ctl.Elevator * A.Cmde + A.Cm0);
    const T Cn = Beta * Tuned.Values[Cnb] + Ph * A.Cnp + Rh * Tuned.Values[Cnr] + (Ctl.Aileron * A.Cnda + Ctl.Rudder * A.Cndr);
    const T SinA = W / Vxz, CosA = S.U / Vxz;
    const T QS = Qbar * A.Area;
    const T X = QS * (CL * SinA - CD * CosA) + Ctl.Throttle * A.MaxThrust;
    const T Y = QS * CY;
    const T Z = (CL * CosA + CD * SinA) * QS * -1.0;
    const T SinT = Sin(S.Theta), CosT = Cos(S.Theta), SinP = Sin(S.Phi), CosP = Cos(S.Phi);
    const double G = A.Gravity, M = A.Mass;
    TState<T> D;
    D.U = S.R * S.V - S.Q * S.W + X / M - SinT * G;
    D.V = S.P * S.W - S.R * S.U + Y / M + SinP * CosT * G;
    D.W = S.Q * S.U - S.P * S.V + Z / M + CosP * CosT * G;
    D.P = (QS * Cl * A.Span + S.Q * S.R * (A.Iy - A.Iz)) / A.Ix;
    D.Q = (QS * Cm * A.Chord + S.P * S.R * (A.Iz - A.Ix)) / A.Iy;
    D.R = (QS * Cn * A.Span + S.P * S.Q * (A.Ix - A.Iy)) / A.Iz;
    D.Phi = S.P + (S.Q * SinP + S.R * CosP) * (SinT / CosT);
    D.Theta = S.Q * CosP - S.R * SinP;
    return D;
}

/** Steady wings-level flight at Speed: angle of attack, elevator and throttle by Newton on dual numbers. */
struct FTrim
{
    bool bTrimmed = false;
    double Speed = 0.0, Alpha = 0.0, Elevator = 0.0, Throttle = 0.0;
    int32 Iterations = 0;
    FString Why;
};
FTrim Trim(const FAircraft& Aircraft, double Speed);
TState<double> TrimState(const FTrim& Trim);

/** A mode of the linearized motion: a factor of the longitudinal or lateral Jacobian's characteristic polynomial at
 *  trim, named by what its eigenvectors move (McpFlightModeShapes.cpp). A second-order mode (short_period, phugoid,
 *  dutch_roll, roll_spiral) is a factor x^2 + a x + b: a conjugate pair, or two real roots once its pair has split. A
 *  first-order mode (roll, spiral, directional) is one real root. */
struct FMode
{
    FString Name;
    bool bSecondOrder = false;
    double Re = 0.0, Im = 0.0; // a root: the upper one of a pair, else the faster real root
    double Re2 = 0.0;           // the other root's real part: Re for a pair or a first-order mode, the slower split root
    double Damping = 1.0;   // a / (2 sqrt b): zeta, or a split pair's equivalent damping; 1 for a first-order mode, 0 when b <= 0
    double Frequency = 0.0; // sqrt b (omega_n), 0 when b <= 0; |lambda| for a first-order mode
    /** d(Damping) / d(tuned derivative), for tuning; where there is no damping (a first-order mode, or b <= 0) the
     *  gradient of the mode's larger real part, max(Re, Re2). */
    double Gradient[NumTuned] = {};
    double FreqGradient[NumTuned] = {};
    double Divergence() const { return FMath::Max(Re, Re2); }
    bool HasDamping() const { return bSecondOrder && Frequency > 0.0; }
};
struct FModes
{
    bool bFound = false;
    TArray<FMode> Modes;
    const FMode* Find(const TCHAR* Name) const& { return Modes.FindByPredicate([Name](const FMode& M) { return M.Name == Name; }); }
    /** Refused on a temporary: the pointer would outlive the modes it points into. */
    const FMode* Find(const TCHAR* Name) const&& = delete;
};
FModes ModesAt(const FAircraft& Aircraft, const FTrim& Trim);

/** The roots of the monic polynomial x^n + C[n-1] x^(n-1) + ... + C[0] (Durand-Kerner, then Newton polish). */
void PolyRoots(const TArray<double>& C, TArray<double>& OutRe, TArray<double>& OutIm);

/** The named modes of one 4 x 4 Jacobian M (longitudinal u, w, q, theta or lateral v, p, r, phi, at trim speed U0),
 *  from its characteristic polynomial x^4 + C[3] x^3 + ... + C[0] (C's derivatives by the tuned derivatives) and roots. */
void NameModes(const double M[4][4], const FDual C[4], const TArray<double>& Re, const TArray<double>& Im, bool bLateral, double U0, TArray<FMode>& Out);

bool HandleCompileFlight(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditFlight(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFlight
