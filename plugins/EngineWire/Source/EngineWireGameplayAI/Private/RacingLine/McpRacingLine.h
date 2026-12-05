// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The racing line of a closed track and the speed a car can hold along it, the part of plan_racing_line and
// verify_racing_line that never touches the engine. The track is its centre line sampled at even spacing with the free
// width on each side (already less the car's half width). The line is the centre line moved along each sample's normal
// by an offset inside those widths, chosen to minimise the line's bending energy, the sum of curvature squared times
// length (the minimum curvature line of Braghin et al. 2008 and Heilmeier et al. 2019). Their quadratic program fixes
// the spacing of the reference line, which on a long corner pulls the line inward; the energy here uses each sample's
// own spacing, so a circle's line is its outer edge as it should be. It is solved as damped least squares on the
// weighted curvatures (Levenberg-Marquardt): each step linearises the curvatures in the offsets they depend on, solves
// the banded normal equations by conjugate gradients over the offsets not held at a bound, and is kept only if the
// energy falls. The speed profile then holds the friction circle: each
// sample's corner speed sqrt(lateral grip / curvature), raised no faster than the grip left over from cornering lets the
// car accelerate, and lowered before each corner by the braking that grip allows, round the loop twice so the start
// and finish agree (the two-pass method of Velenis and Tsiotras 2005, Kapania et al. 2016).
namespace McpRacingLine
{
struct FTrack
{
	TArray<FVector2D> Centre;  // cm, closed loop, evenly spaced, in driving order
	TArray<double> Left;       // the line's offset may reach Left cm left of each sample (toward +normal)...
	TArray<double> Right;      // ...and Right cm right; Left + Right >= 0, and one may be negative where a wall closes that side past the centre
};

struct FCar
{
	double LateralGrip = 980.0 * 1.0;   // cm/s2 the tyres hold sideways (friction x g)
	double Accel = 500.0;               // cm/s2 the engine gives at most
	double Brake = 980.0;               // cm/s2 the brakes give at most
	double TopSpeed = 6000.0;           // cm/s
	// The car's measured g-g-v envelope (measure_racing_car): the acceleration and braking it reached at each speed, as
	// (speed cm/s, cm/s2) rising in speed. Where given they replace Accel and Brake: an engine's pull falls with speed
	// (gears, power, drag), so one figure over- or under-states it nearly everywhere.
	TArray<FVector2D> AccelBySpeed;
	TArray<FVector2D> BrakeBySpeed;
	// The deceleration with no throttle and no brake (road load: drag, rolling resistance, engine braking) at each speed.
	// The pedal that holds a speed must first cover it, so with none a driver runs short of every steady speed.
	TArray<FVector2D> CoastBySpeed;

	double AccelAt(double Speed) const;
	double BrakeAt(double Speed) const;
	double CoastAt(double Speed) const;
	/** The throttle share (+) or brake share (-) that gives Asked cm/s2 at Speed: throttle and brake scale the engine's
	 *  and the brakes' force, and the road load acts whatever the pedals. */
	double PedalFor(double Asked, double Speed) const;
};

/** The road-load fit of a coast-down (SAE J2263's model without its linear term): deceleration c0 + c2 v^2 by least
 *  squares over (speed, deceleration) rows; (c0, c2), zeros when there are fewer than two rows. */
FVector2D FitRoadLoad(const TArray<FVector2D>& Decel);

/** Value of a (x, y) table rising in x at X, linear between rows and held at the ends; Fallback when it is empty. */
double Lookup(const TArray<FVector2D>& Table, double X, double Fallback);

/** The rate a run's speed changed at each speed: Run is (time s, speed cm/s), rising (bFalling false) or falling; each
 *  BinCm of speed gives the row (bin middle, BinCm / the time the run took to cross it), from the first crossing of each
 *  edge, so a gear shift's pause is spread over the bin it falls in. */
TArray<FVector2D> RateBySpeed(const TArray<FVector2D>& Run, double BinCm, bool bFalling);

/** The highest mean of Value over any WindowSeconds of Series (time s, value): a sustained peak, not one noisy sample. */
double SustainedPeak(const TArray<FVector2D>& Series, double WindowSeconds);

/** Median of each BinCm bin of (speed, value) samples, as (bin middle, median), rising in speed; bins with fewer than
 *  MinSamples dropped. */
TArray<FVector2D> MedianBySpeed(const TArray<FVector2D>& Samples, double BinCm, int32 MinSamples = 3);

struct FLine
{
	TArray<double> Offset;     // cm along each sample's normal (+left)
	TArray<FVector2D> Points;  // the line
	TArray<double> Curvature;  // 1/cm, signed (+left)
	TArray<double> Speed;      // cm/s the car can hold there
	TArray<double> Pedal;      // the pedal that holds the profile there for Car: throttle share (+) or brake share (-)
	double LengthCm = 0.0;
	double LapSeconds = 0.0;
	double Energy = 0.0;         // sum of curvature squared x length, 1/cm
	int32 Iterations = 0;
};

/** Each sample's unit normal, pointing left of the driving direction. */
TArray<FVector2D> Normals(const TArray<FVector2D>& Centre);

/** Menger curvature through three points, signed +left. */
double Curvature(const FVector2D& A, const FVector2D& B, const FVector2D& C);

/** The z of the 2D cross product, A x B. */
inline double Cross(const FVector2D& A, const FVector2D& B) { return A.X * B.Y - A.Y * B.X; }

/** The minimum-curvature line inside the track (Offsets all 0 when the track is a single lane). */
FLine Solve(const FTrack& Track, int32 MaxIterations = 200);

/** The speed profile and lap time along Points for Car; fills Curvature, Speed, LengthCm and LapSeconds. */
void Profile(FLine& Line, const FCar& Car);

/** The line through given offsets (a line the caller already has), with its cost. */
FLine Through(const FTrack& Track, const TArray<double>& Offset);

/** Whether the closed polyline crosses itself; the first two crossing segment indices when it does. */
bool Crosses(const TArray<FVector2D>& Loop, int32& OutA, int32& OutB);
} // namespace McpRacingLine
