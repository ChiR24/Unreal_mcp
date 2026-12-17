// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpDual.h"
#include "Foundation/Solvers/Validated/McpInterval.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Orbital mechanics (animation_physics compile_orbits, audit_orbits). Bodies move on Kepler orbits about a centre or
// about another body (patched conics, as games that keep craft "on rails" do): each orbit is its six classical
// elements, its position at any time the solution of Kepler's equation M = E - e sin E. Transfers are solved as
// Lambert's problem (universal variables, Bate, Mueller and White 1971, ch. 5; Vallado, Fundamentals of
// Astrodynamics, algorithm 58) with Newton's method on dual-number derivatives. The proofs (McpOrbitProof.cpp) are
// validated: periapsis and apoapsis bounds over a box of insertion errors from the orbit's invariants in Taylor model
// arithmetic, and the clearance between every pair of bodies over a time span from Taylor models of Kepler's solution
// in time, cut into segments by branch and bound. Units: centimetres, seconds, mu in cm^3/s^2.
namespace McpOrbit
{
using McpValidated::FDual;

template <typename T> struct TV3
{
    T X, Y, Z;
};
template <typename T> TV3<T> operator+(const TV3<T>& A, const TV3<T>& B) { return {A.X + B.X, A.Y + B.Y, A.Z + B.Z}; }
template <typename T> TV3<T> operator-(const TV3<T>& A, const TV3<T>& B) { return {A.X - B.X, A.Y - B.Y, A.Z - B.Z}; }
template <typename T, typename S> TV3<T> Scale(const TV3<T>& A, const S& K) { return {A.X * K, A.Y * K, A.Z * K}; }
template <typename T> T Dot(const TV3<T>& A, const TV3<T>& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; }
template <typename T> TV3<T> Cross(const TV3<T>& A, const TV3<T>& B) { return {A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X}; }
template <typename T> T Norm(const TV3<T>& A) { return McpValidated::Sqrt(Dot(A, A)); }

/** Classical elements: semi-major axis (cm), eccentricity (0 <= e < 1, elliptic orbits), inclination, longitude of the
 *  ascending node, argument of periapsis and mean anomaly at time 0 (radians). */
struct FElements
{
    double A = 0.0;
    double E = 0.0;
    double I = 0.0;
    double Raan = 0.0;
    double ArgP = 0.0;
    double M0 = 0.0;
};

/** The perifocal axes in the parent's frame: P toward periapsis, Q 90 degrees ahead in the orbit's plane. */
void Axes(const FElements& El, TV3<double>& P, TV3<double>& Q);

/** Kepler's equation M = E - e sin E for any mean anomaly and every 0 <= e < 1, without iteration: Markley's starter
 *  ("Kepler equation solver", Celestial Mechanics 63, 1995: the root of a cubic) on M reduced to [-pi, pi], then one
 *  fifth-order correction from a residual computed free of cancellation. E is in [-pi, pi], the position it gives
 *  within about 6e-16 of the semi-major axis. */
double EccentricAnomaly(double MeanAnomaly, double Ecc);

/** The elements of the orbit through Pos with velocity Vel (elliptic only); false for e >= 1 or a degenerate state. */
bool ElementsFromState(const TV3<double>& Pos, const TV3<double>& Vel, double Mu, double Time, FElements& Out);

/** Lambert's problem: the velocities at R1 and R2 of the conic from R1 to R2 in TimeOfFlight, the short way round
 *  (prograde about +Z) or the long way. False when the Newton iteration finds no solution (a transfer of 180 degrees
 *  exactly, which fixes no plane). */
bool Lambert(const TV3<double>& R1, const TV3<double>& R2, double TimeOfFlight, double Mu, bool bLongWay, TV3<double>& OutV1,
             TV3<double>& OutV2, int32& OutIterations);

/** The radius inside which the parent's pull dominates its own parent's (Laplace's sphere of influence). */
inline double SphereOfInfluence(double ParentA, double ParentMu, double GrandMu) { return ParentA * FMath::Pow(ParentMu / GrandMu, 0.4); }

inline double MeanMotion(double A, double Mu) { return FMath::Sqrt(Mu / (A * A * A)); }

/** One body as compile_orbits places it. */
struct FBody
{
    FString Actor;
    int32 Parent = INDEX_NONE; // index into the list, or INDEX_NONE for the centre
    FElements El;
    double Mu = 0.0;           // this body's own gravitational parameter, when others orbit it
    double RadiusCm = 0.0;     // its bounding radius, for clearance
    double ParentMu = 0.0;     // what it orbits
    // What the director's arrays hold and the game evaluates (with El's a, e and M0): the semi-minor axis b, the mean
    // motion n and the perifocal axes P (toward periapsis) and Q. Every position here is made from these.
    double B = 0.0;
    double N = 0.0;
    TV3<double> P = {1.0, 0.0, 0.0};
    TV3<double> Q = {0.0, 1.0, 0.0};
};

/** Body's B, N, P and Q from its elements and ParentMu: b = a sqrt(1 - e^2), n = sqrt(mu / a^3), Axes. */
void Shape(FBody& Body);

/** Position and velocity relative to the parent at time T, by the director's arrays. */
void StateAt(const FBody& Body, double Time, TV3<double>& Pos, TV3<double>& Vel);

/** The system a director holds. */
struct FSystem
{
    FString Centre;
    TV3<double> CentreAt = {0.0, 0.0, 0.0};
    double CentreMu = 0.0;
    double CentreRadiusCm = 0.0;
    double KeepOutCm = 0.0; // above the centre's radius (an atmosphere)
    double TimeScale = 1.0; // orbit seconds per game second
    TArray<FBody> Bodies;   // parents before their moons
};

/** Each body's position at time T, relative to the system's centre. */
TArray<TV3<double>> Positions(const FSystem& System, double Time);

bool HandleCompileOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpOrbit
