// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpInterval.h"

#include <cmath>

// The Rothermel (1972) surface fire spread model with the Albini (1976) changes, as Andrews (2018, RMRS-GTR-371) sets
// them out and BehavePlus runs them. Written once, generic over its number type T, and run three ways: in doubles (the
// point answer), in outward-rounded intervals (McpValidated::FInterval: every value the model takes over a box of
// weather, so a bound on spread time is proven, not sampled) and as Blueprint nodes (McpFireRecipe.cpp: the running
// game computes the same formula from the weather it draws). The fuel bed's own constants (McpFireFuels.cpp) are
// doubles; only what the weather moves is T. Units are the model's own: ft, lb, Btu, minutes; moisture a fraction.
namespace McpFire
{
using McpValidated::FInterval;

// --- point arithmetic
inline double FireExp(double X) { return std::exp(X); }
inline double FireSqrt(double X) { return std::sqrt(FMath::Max(0.0, X)); }
/** X^P for X >= 0 and P > 0 (0 at 0). */
inline double FirePow(double X, double P) { return X > 0.0 ? std::pow(X, P) : 0.0; }
inline double Min(double A, double B) { return FMath::Min(A, B); }
inline double Max(double A, double B) { return FMath::Max(A, B); }
inline double Clamp(double X, double Lo, double Hi) { return FMath::Clamp(X, Lo, Hi); }

// --- interval arithmetic (outward rounded, McpInterval.h)
inline FInterval FireExp(const FInterval& X) { return McpValidated::Exp(X); }
inline FInterval FireSqrt(const FInterval& X) { return McpValidated::Sqrt(FInterval(FMath::Max(0.0, X.Lo), FMath::Max(0.0, X.Hi))); }
/** X^P over X >= 0, P a point above 0: increasing in X, so its ends, each moved four steps out for pow's rounding. */
inline FInterval FirePow(const FInterval& X, const FInterval& P)
{
    const double Lo = FMath::Max(0.0, X.Lo), Hi = FMath::Max(0.0, X.Hi);
    if (P.Lo != P.Hi)
    {
        return Hi <= 0.0 ? FInterval(0.0) : McpValidated::Exp(P * McpValidated::Log(FInterval(Lo, Hi)));
    }
    return FInterval(Lo > 0.0 ? FMath::Max(0.0, McpValidated::Down(std::pow(Lo, P.Lo), 4)) : 0.0, Hi > 0.0 ? McpValidated::Up(std::pow(Hi, P.Lo), 4) : 0.0);
}
inline FInterval Min(const FInterval& A, const FInterval& B) { return FInterval(FMath::Min(A.Lo, B.Lo), FMath::Min(A.Hi, B.Hi)); }
inline FInterval Max(const FInterval& A, const FInterval& B) { return FInterval(FMath::Max(A.Lo, B.Lo), FMath::Max(A.Hi, B.Hi)); }
inline FInterval Clamp(const FInterval& X, const FInterval& Lo, const FInterval& Hi) { return Min(Max(X, Lo), Hi); }

// --- the model's monotone pieces. Each is written once over T; an interval gets the exact image of its ends instead
// of the natural extension, whose repeated variable would overestimate.

/** Moisture damping (Rothermel eq. 29) of r = M/Mx clamped to [0, 1]. Its slope -2.59 + 10.22 r - 10.56 r^2 has a
 *  negative discriminant (104.4 - 109.4), so it falls everywhere: an interval maps to [eta(hi), eta(lo)]. */
template <typename T> T MoistureDampingOf(const T& R) { return 1.0 - 2.59 * R + 5.11 * R * R - 3.52 * R * R * R; }
inline double MoistureDamping(double R) { return MoistureDampingOf(Clamp(R, 0.0, 1.0)); }
inline FInterval MoistureDamping(const FInterval& R)
{
    const FInterval C = Clamp(R, FInterval(0.0), FInterval(1.0));
    return FInterval(MoistureDampingOf(FInterval(C.Hi)).Lo, MoistureDampingOf(FInterval(C.Lo)).Hi);
}

/** Length to width of the fire's ellipse from the effective midflame wind in mi/h (Anderson 1983, as BehavePlus runs
 *  it, at most 8): both terms' sum rises with the wind (0.107 e^{0.1147u} > 0.0319 e^{-0.0692u} for u >= 0). */
template <typename T> T LengthToWidthOf(const T& Mph) { return Min(T(8.0), 0.936 * FireExp(0.1147 * Mph) + 0.461 * FireExp(-0.0692 * Mph) - 0.397); }
inline double LengthToWidth(double Mph) { return LengthToWidthOf(Max(0.0, Mph)); }
inline FInterval LengthToWidth(const FInterval& Mph)
{
    return FInterval(LengthToWidthOf(FInterval(FMath::Max(0.0, Mph.Lo))).Lo, LengthToWidthOf(FInterval(FMath::Max(0.0, Mph.Hi))).Hi);
}

/** The ellipse's eccentricity sqrt(1 - 1/LW^2) (Albini and Chase 1980): LW appears once, so intervals are exact. */
template <typename T> T Eccentricity(const T& LW) { return FireSqrt(Max(T(0.0), 1.0 - 1.0 / (LW * LW))); }

/** The share of the head rate a direction at cos C from the head gets, the ignition at the ellipse's rear focus:
 *  (1 - e) / (1 - e C). Its partials are (C - 1)/(1 - eC)^2 <= 0 in e and e(1 - e)/(1 - eC)^2 >= 0 in C. */
template <typename T> T EllipseFactorOf(const T& E, const T& C) { return (1.0 - E) / (1.0 - E * C); }
inline double EllipseFactor(double E, double C) { return EllipseFactorOf(E, C); }
inline FInterval EllipseFactor(const FInterval& E, const FInterval& C)
{
    return FInterval(EllipseFactorOf(FInterval(E.Hi), FInterval(C.Lo)).Lo, EllipseFactorOf(FInterval(E.Lo), FInterval(C.Hi)).Hi);
}

/** A fuel model's bed, everything the weather does not move (McpFireFuels.cpp). */
struct FFuelBed
{
    int32 Number = 0;
    FString Name;
    double DepthFt = 0.0;
    double MxDead = 0.0;        // dead moisture of extinction
    double Fd[3] = {}, Fl[2] = {};  // each size class's share of its category's surface area (f_ij)
    double Fine[3] = {};        // the dead classes' shares of the fine dead loading, w e^(-138/sigma) (Albini 1976)
    double DeadToLive = 0.0;    // W: fine dead over fine live loading, e^(-138/sigma) and e^(-500/sigma)
    bool bLive = false;
    double K0 = 0.0, K1 = 0.0;  // reaction intensity per unit moisture damping: Gamma' Wn_i h eta_s, Btu/ft^2/min
    double Sd[3] = {}, Sl[2] = {};  // heat sink weights rho_b f_i f_ij eps_ij, lb/ft^3, of each class's Qig
    double Xi = 0.0;            // propagating flux ratio
    double Beta = 0.0, BetaOp = 0.0, SigmaPrime = 0.0;
    double B = 0.0, C = 0.0, E = 0.0, F = 0.0;  // the wind factor phi_w = C U^B (beta/beta_op)^-E = (C/F) U^B
    double PhiSCoef = 0.0;      // the slope factor's 5.275 beta^-0.3 (times tan^2 slope)
    double Waf = 0.0;           // unsheltered wind adjustment, 20 ft to midflame (Andrews 2012, eq. 6)
};

/** The weather: dead moisture by timelag class, live herbaceous and woody moisture (fractions), the 20 ft wind
 *  (ft/min) and the unit direction it blows toward in the level's X, Y. */
template <typename T> struct TWeather
{
    T M1 = T(0.06), M10 = T(0.07), M100 = T(0.08), Herb = T(0.6), Woody = T(0.9);
    T Wind = T(0.0);
    T ToX = T(1.0), ToY = T(0.0);
};

/** A fuel under a weather: the no-wind, no-slope spread rate R0 (ft/min), reaction intensity, the wind factor at the
 *  wind limit (effective midflame wind at most 0.9 I_R ft/min) and the midflame wind (ft/min). */
template <typename T> struct TFuelState
{
    T R0 = T(0.0), IR = T(0.0), PhiCap = T(0.0), Midflame = T(0.0);
};

/** A fuel bed's coefficients as FuelState reads them: constants (C = double) for the solver and the proof, or the values
 *  the director reads from its arrays at run time (C = its expression type), so one formula serves every bed. bLive
 *  false skips the live term where it is known to be absent; a bed read at run time keeps it, its K1 zero when dead. */
template <typename C> struct TFuelCoefficients
{
    C MxDead = C(0.0), DeadToLive = C(0.0), K0 = C(0.0), K1 = C(0.0), Xi = C(0.0), CoverF = C(0.0), B = C(0.0), Waf = C(0.0);
    C Fd[3] = {C(0.0), C(0.0), C(0.0)}, Fl[2] = {C(0.0), C(0.0)}, Fine[3] = {C(0.0), C(0.0), C(0.0)};
    C Sd[3] = {C(0.0), C(0.0), C(0.0)}, Sl[2] = {C(0.0), C(0.0)};
    bool bLive = true;
};

/** The coefficients of a bed as constants; CoverF is C / F. */
inline TFuelCoefficients<double> CoefficientsOf(const FFuelBed& K)
{
    TFuelCoefficients<double> Out;
    Out.MxDead = K.MxDead, Out.DeadToLive = K.DeadToLive, Out.K0 = K.K0, Out.K1 = K.K1, Out.Xi = K.Xi, Out.CoverF = K.C / K.F, Out.B = K.B, Out.Waf = K.Waf;
    for (int32 J = 0; J < 3; ++J)
    {
        Out.Fd[J] = K.Fd[J], Out.Fine[J] = K.Fine[J], Out.Sd[J] = K.Sd[J];
    }
    for (int32 J = 0; J < 2; ++J)
    {
        Out.Fl[J] = K.Fl[J], Out.Sl[J] = K.Sl[J];
    }
    Out.bLive = K.bLive;
    return Out;
}

template <typename T, typename C> TFuelState<T> FuelStateOf(const TFuelCoefficients<C>& K, const TWeather<T>& W)
{
    TFuelState<T> S;
    const T Md = K.Fd[0] * W.M1 + K.Fd[1] * W.M10 + K.Fd[2] * W.M100;
    const T Ml = K.Fl[0] * W.Herb + K.Fl[1] * W.Woody;
    const T FineDead = K.Fine[0] * W.M1 + K.Fine[1] * W.M10 + K.Fine[2] * W.M100;
    // live moisture of extinction (Rothermel eq. 88 with Albini's change), never below the dead one
    const T MxLive = Max(T(K.MxDead), 2.9 * K.DeadToLive * (1.0 - FineDead * (1.0 / K.MxDead)) - 0.226);
    const T EtaDead = MoistureDamping(Md * (1.0 / K.MxDead));
    S.IR = K.K0 * EtaDead;
    if (K.bLive)
    {
        S.IR = S.IR + K.K1 * MoistureDamping(Ml / MxLive);
    }
    const T Sink = K.Sd[0] * (250.0 + 1116.0 * W.M1) + K.Sd[1] * (250.0 + 1116.0 * W.M10) + K.Sd[2] * (250.0 + 1116.0 * W.M100)
                   + K.Sl[0] * (250.0 + 1116.0 * W.Herb) + K.Sl[1] * (250.0 + 1116.0 * W.Woody);
    S.R0 = S.IR * K.Xi / Sink;
    S.PhiCap = K.CoverF * FirePow(0.9 * S.IR, T(K.B));
    S.Midflame = W.Wind * K.Waf;
    return S;
}

template <typename T> TFuelState<T> FuelState(const FFuelBed& K, const TWeather<T>& W) { return FuelStateOf(CoefficientsOf(K), W); }

/** One cell's ground: the slope's gradient (rise over run along X and Y), its slope factor phi_s for this fuel and the
 *  unit upslope direction on the slope's plane. */
template <typename T> struct TGround
{
    T Gx = T(0.0), Gy = T(0.0), PhiS = T(0.0), Ux = T(0.0), Uy = T(0.0), Uz = T(0.0);
};

/** The head of the fire on a cell: the combined wind and slope factor's vector on the slope's plane, its length, the
 *  factor after the wind limit, and the ellipse's eccentricity from the effective wind. Wind and slope add as vectors
 *  on that plane, as Rothermel's phi_w and phi_s add along the head. B, CoverF, InvB, FoverC are the fuel's wind
 *  constants (T for the recipe's sake). */
template <typename T> struct THead
{
    T Px = T(0.0), Py = T(0.0), Pz = T(0.0), PhiE = T(0.0), Phi = T(0.0), Ecc = T(0.0);
};
template <typename T> THead<T> HeadOf(const TFuelState<T>& S, const T& B, const T& CoverF, const T& InvB, const T& FoverC, const T& ToX, const T& ToY, const TGround<T>& G)
{
    THead<T> H;
    // phi_w of the midflame wind as given (BehavePlus scales no wind by the slope), along the wind's direction lifted
    // onto the slope's plane: (x, y, x gx + y gy) over its length
    const T Climb = ToX * G.Gx + ToY * G.Gy;
    const T Lift = FireSqrt(1.0 + Climb * Climb);
    const T PhiW = CoverF * FirePow(S.Midflame, B);
    H.Px = PhiW * (ToX / Lift) + G.PhiS * G.Ux;
    H.Py = PhiW * (ToY / Lift) + G.PhiS * G.Uy;
    H.Pz = PhiW * (Climb / Lift) + G.PhiS * G.Uz;
    H.PhiE = FireSqrt(H.Px * H.Px + H.Py * H.Py + H.Pz * H.Pz);
    H.Phi = Min(H.PhiE, S.PhiCap);
    const T Ueff = FirePow(H.Phi * FoverC, InvB);
    H.Ecc = Eccentricity(LengthToWidth(Ueff * (1.0 / 88.0)));
    return H;
}

/** The spread rate (ft/min) along the unit direction (Ex, Ey, Ez) on the ground's plane under the cell's head H: the
 *  head rate R0 (1 + phi) times the elliptical front's share at that direction's angle from the head. */
template <typename T> T RateAlong(const TFuelState<T>& S, const THead<T>& H, const T& Ex, const T& Ey, const T& Ez)
{
    // with no wind or slope the front is a circle (Ecc 0) and the direction does not matter
    const T Cos = Clamp((H.Px * Ex + H.Py * Ey + H.Pz * Ez) / Max(H.PhiE, T(1e-9)), T(-1.0), T(1.0));
    return S.R0 * (1.0 + H.Phi) * EllipseFactor(H.Ecc, Cos);
}
template <typename T> T SpreadRate(const TFuelState<T>& S, const T& B, const T& CoverF, const T& InvB, const T& FoverC, const T& ToX, const T& ToY, const TGround<T>& G,
                                   const T& Ex, const T& Ey, const T& Ez)
{
    return RateAlong(S, HeadOf(S, B, CoverF, InvB, FoverC, ToX, ToY, G), Ex, Ey, Ez);
}
} // namespace McpFire
