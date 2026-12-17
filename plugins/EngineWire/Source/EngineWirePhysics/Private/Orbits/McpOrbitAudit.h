// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpPhysicsLatent.h"
#include "Orbits/McpOrbit.h"

#include "Dom/JsonObject.h"

// audit_orbits' rules over a system (McpOrbitAudit.cpp), shared by compile_orbits' own proof:
//   elements    every orbit is an ellipse with a > 0 and 0 <= e < 1 (ReadDirector refuses one that is not)
//   impact      the periapsis, proved over a box of insertion errors (ApsesOverBox), clears what the body orbits:
//               its radius, the body's own and, about the centre, keepOutCm
//   third_law   the bodies about one parent imply one mu for it (n^2 a^3, Kepler's third law)
//   soi         a moon's apoapsis, proved over the same box, stays inside its parent's sphere of influence (Laplace,
//               taken at the parent's periapsis, where it is smallest)
//   clearance   no two bodies come closer than their radii added over the span: two bodies about one parent whose
//               apsis annuli do not overlap are proved apart by the triangle inequality; every other pair, and a moon
//               against the centre, by ProveClearance (validated, branch and bound in time), the segment budget shared
//               out evenly among those pairs (what one leaves goes to the rest), all of them within one deadline
//   placement   where each actor stands in the level against the system's position at time 0 (when given)
namespace McpOrbit
{
struct FAuditOptions
{
    double SpanSeconds = 0.0;            // orbit seconds proved from time 0; 0: the slowest body's period
    double PositionErrorCm = 0.0;        // the insertion box for impact and soi
    double VelocityErrorFraction = 0.0;
    int32 MaxDepth = 12;                 // halvings a clearance segment may take
    int32 MaxSegments = 20000;           // time segments all the clearance proofs together may take
    int32 BudgetMs = 15000;              // the request's deadline, from its start (reported; the deadline itself is passed)
    double ToleranceCm = 1.0;            // placement
    TArray<TOptional<TV3<double>>> Placed; // each body's actor location in the level (world space), when known
};

/** The audit's report: verdict ok (every rule proved), problems (a rule fails, with the counterexample) or unproved (no
 *  failure, but some pair could not be proved: at the finest segment, or with the segment budget or the deadline
 *  spent), problems[], notes[], bodies[], pairs[], the budgets and what was spent (proofMs: this proof's wall time).
 *  Pure data: it runs off the game thread. */
TSharedPtr<FJsonObject> AuditSystem(const FSystem& System, const FAuditOptions& Options, const McpPhysicsLatent::FDeadline& Deadline);

/** The slowest body's period, in orbit seconds. */
double LongestPeriod(const FSystem& System);
} // namespace McpOrbit
