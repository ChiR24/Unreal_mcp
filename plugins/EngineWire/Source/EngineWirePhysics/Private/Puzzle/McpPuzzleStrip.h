// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Puzzle/McpPuzzle.h"

// Rectangles in plan (McpPuzzleCorridor.cpp), for what a jump, a plank or a gate's wall sweeps or stands on: a centre,
// the unit direction of its length, and its half length and half width. Two meet by the separating axis test.
namespace McpPuzzle
{
struct FStrip
{
    FVector2D Centre = FVector2D::ZeroVector, Dir = FVector2D(1.0, 0.0);
    double HalfLen = 0.0, HalfWide = 0.0;
};

bool StripsMeet(const FStrip& P, const FStrip& Q);
FStrip Footprint(const FPlatform& P);
/** A square of Side centred at Where (a crate, a plate's pad). */
FStrip SquareAt(const FVector& Where, double Side);
/** The strip along G's line, S0 to S1 cm past A's edge, HalfWide either side of it. */
FStrip AlongGap(const FGap& G, double S0, double S1, double HalfWide);
/** How far along G (from A's edge) P's footprint begins and ends. */
void ExtentAlong(const FPlatform& P, const FGap& G, double& Lo, double& Hi);
/** The wall of a gate between GA and GB (GateWall). */
FStrip WallOf(const FSpec& Spec, const FMoves& M, int32 GA, int32 GB);
/** The lowest the feet of the proven jump J may be, above the ground it left, while the capsule's centre may be over
 *  S0 to S1 cm past A's edge: the earliest the fastest body reaches it to the latest the slowest leaves it, the takeoff
 *  anywhere in its window (the arc is concave, so the least is at an end of that while). */
double ArcLowestOver(const FSpec& Spec, const FJump& J, double S0, double S1);
/** Everything the proven jump (or crate step jump) from A to B sweeps in plan: its run-up, takeoff, flight and landing. */
FStrip SweptBy(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep);
} // namespace McpPuzzle
