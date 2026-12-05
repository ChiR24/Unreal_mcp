// Copyright (c) 2025 EngineWire Contributors
//
// manage_pcg decompile_placement: hand-placed static mesh actors decompiled into PCG rules (plan E4 for T012).
//
// The placed set is decompiled by equality saturation into the smallest program over closed forms (McpEGraphCad.h:
// Szalinski's Rep, Tab, Tab2 and Polar). Each part of that program becomes a rule a PCG graph runs, its parameters the
// closed form's own: a row is a straight spline sampled n times, a grid is one row copied along another, a ring is a
// closed circular spline sampled n times, each then turned and scaled by a Transform Points node and spawned by a Static
// Mesh Spawner. What fits no closed form stays as its own points. The graph is generated and what it spawned is
// compared, instance by instance, with what was placed by hand.

#pragma once

#include "CoreMinimal.h"
#include "McpEGraphCad.h"

namespace McpPlacement
{
enum class ERule : uint8 { Row, Grid, Ring, Points };
const TCHAR* RuleName(ERule Rule);

/** One part of the decompiled program as a PCG rule. */
struct FPart
{
    FName Mesh;
    ERule Rule = ERule::Points;
    int32 N = 0, M = 0;                       // Row: N; Grid: N rows of M; Ring: N
    FVector A = FVector::ZeroVector;          // Row and Grid: the first position
    FVector B = FVector::ZeroVector;          // Row: the step; Grid: the step between rows
    FVector C = FVector::ZeroVector;          // Grid: the step along a row
    FVector Centre = FVector::ZeroVector;     // Ring
    double Radius = 0.0, Start = 0.0, Step = 0.0; // Ring: degrees round Z from +X
    bool bAbsolute = true;                    // every instance turned the same; else turned relative to the spline
    FQuat Turn = FQuat::Identity;             // absolute rotation, or the rotation after the spline's own
    FVector Scale = FVector::OneVector;
    TArray<FMcpCadInstance> Instances;        // what the part places, as the program gives it
    FString Why;                              // Points: why no rule fits
};

/** The program's parts as rules, each checked: a rule is kept only when the positions, turns and scales it gives are
    each within the options' tolerances of the part's own instances. */
TArray<FPart> Parts(const FMcpTerm& Program, const FMcpCadOptions& Options);

/** Where a rule puts its instances, in the order the PCG graph does (rows before columns, a ring from its start). */
TArray<FTransform> RuleTransforms(const FPart& Part);

/** The yaw, in degrees, of a spline's tangent at a ring's angle Theta (anticlockwise when Step > 0). */
double RingTangentYaw(double Theta, double Step);
} // namespace McpPlacement
