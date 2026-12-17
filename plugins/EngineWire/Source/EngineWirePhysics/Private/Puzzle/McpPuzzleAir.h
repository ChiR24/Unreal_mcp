// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Puzzle/McpPuzzle.h"

// A jump's flight across the gap (McpPuzzleAir.cpp): how far past its takeoff point a body of the box is t seconds
// after leaving the ground at V cm/s, at the most and at the least, as CharacterMovement moves it in the air, and how
// low its feet may be then. Every bound is outward-rounded.
namespace McpPuzzle
{
struct FAir
{
    double V = 0.0;
    bool bHandsFree = false;                                  // the least holds with no input as well as with it held forward
    FInterval PushLo = FInterval(0.0), PushHi = FInterval(0.0); // air control's push with the input held forward (cm/s^2)
    double CapLo = 0.0, CapHi = 0.0;                          // the run speeds it pushes up to
    bool bMayStop = false;                                    // with no input one braking substep may stop it dead
    double Kp = 0.0, Dp = 0.0, VStop = 0.0;                   // with no input it slows no faster than v' = -Kp v - Dp, to VStop
    double SlackMost = 0.0, SlackLeast = 0.0;                 // how far a stepped flight may run off the curve, cm
};

FAir AirOf(const FBody& Body, double V, bool bHandsFree);
/** The farthest past the takeoff point any body of the box may be by time T (seconds). */
double AirMost(const FAir& Air, double T);
/** The least far past the takeoff point every body of the box is at time T. */
double AirLeast(const FAir& Air, double T);
/** No body is X cm past the takeoff point before this time (0 to Until). */
double AirFirstAt(const FAir& Air, double X, double Until);
/** Every body is X cm past the takeoff point by this time; Until when one may not be by then. */
double AirLastAt(const FAir& Air, double X, double Until);
/** The lowest the feet of any body of the box may be T seconds after takeoff, above the ground it left. */
double AirLowest(const FBody& Body, double T);
} // namespace McpPuzzle
