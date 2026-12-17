// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpPhysicsLatent.h"
#include "Orbits/McpOrbit.h"

// The validated orbit proofs (McpOrbitProof.cpp). Every bound holds for the real Kepler motion, rounding included:
// nothing here samples.
namespace McpOrbit
{
/** Periapsis and apoapsis over a box of insertion errors: the body's state at time 0 off by up to PositionErrorCm on
 *  each axis and up to VelocityErrorFraction of its speed on each axis. From the orbit's invariants (angular momentum
 *  and the eccentricity vector) in Taylor model arithmetic over the six errors. */
struct FApses
{
    bool bBound = false; // every orbit in the box is elliptic and the bounds hold
    double PeriapsisLo = 0.0;
    double ApoapsisHi = 0.0;
};
FApses ApsesOverBox(const FBody& Body, double PositionErrorCm, double VelocityErrorFraction);

/** The least distance between two bodies (or a body and the centre, Index INDEX_NONE) over [T0, T1], against Needed,
 *  in at most MaxSegments time segments and before Deadline. The span is cut into segments of at most an eighth of the
 *  fastest period involved, taken one at a time (none is held before it is reached), each halved at most MaxDepth
 *  times. */
struct FClearance
{
    enum class EVerdict : uint8
    {
        Proved,   // apart by at least Needed at every instant
        Violated, // a computed instant closer than Needed (a real approach, at AtTime)
        Unproved  // neither shown: Limit says which bound stopped it
    };
    enum class ELimit : uint8
    {
        None,
        Depth,    // a segment still undecided after MaxDepth halvings
        Segments, // MaxSegments spent before the span was covered
        Time      // the deadline passed before the span was covered
    };
    EVerdict Verdict = EVerdict::Unproved;
    ELimit Limit = ELimit::None;
    double LeastLo = 0.0; // a proved lower bound on the distance over the span (Proved)
    double AtTime = 0.0;  // the closest instant found
    double AtDistance = 0.0;
    int32 Segments = 0;   // time segments the proof took
};
FClearance ProveClearance(const FSystem& System, int32 A, int32 B, double T0, double T1, double Needed, int32 MaxDepth, int32 MaxSegments,
                          const McpPhysicsLatent::FDeadline& Deadline);
} // namespace McpOrbit
