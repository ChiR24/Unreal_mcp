// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Locomotion: the foot-skate and polar coverage oracle (audit_locomotion), the procedural foot lock
// solved through the engine's Full Body IK (compile_foot_lock) and physics-driven animation held under the drive's
// stability bound (compile_physics_animation). This header is the engine-free part: the contact trigger, the motion of a
// clip in the world, the skate measure, the coverage of a set of clips over direction and speed, the bank of a turn and
// the ground of a flight of stairs.

#include "CoreMinimal.h"

namespace McpLocomotion
{
/** The Schmitt trigger a foot's contact follows: on below the low thresholds, off above the high ones, held between, so a
 *  foot hovering at the edge does not flicker. Height is over the ground under the point (cm); lift is its vertical
 *  speed (cm/s): a heel rising off the ground or coming down onto it is not planted, however low it still is, while a
 *  foot sliding along the ground keeps a lift near zero, so gating on it never hides a skate. Speed (horizontal, cm/s)
 *  gates only the foot lock: the oracle reads a skating foot as a planted one. */
struct FTrigger
{
	double HeightOn = 3.0;
	double HeightOff = 6.0;
	double LiftOn = 10.0;
	double LiftOff = 20.0;
	bool bLift = true;
	double SpeedOn = 50.0;    // only with bSpeed
	double SpeedOff = 100.0;
	bool bSpeed = false;
	double MinPlant = 0.08;   // s: a shorter plant (a swinging foot skimming past the ground) is none
};

/** Contact per sample (Dt apart) through the trigger (Lift and Speed may be empty: that gate is open), plants shorter
 *  than MinPlant dropped. A looping clip (bLoop) starts from the state its last sample leaves, so its first frames read
 *  as they play after a wrap. */
TArray<bool> Contacts(const TArray<double>& Height, const TArray<double>& Lift, const TArray<double>& Speed, const FTrigger& Trigger, double Dt, bool bLoop);

/** |vertical speed| per sample by central differences (one-sided at the ends). */
TArray<double> VerticalSpeed(const TArray<FVector3d>& Path, double Dt);

/** Horizontal speed per sample by central differences (one-sided at the ends; across the wrap when bLoop). */
TArray<double> HorizontalSpeed(const TArray<FVector3d>& Path, double Dt, bool bLoop);

/** The skate of one contact point: its world speed over the samples it is planted. */
struct FSkate
{
	int32 ContactSamples = 0;
	int32 SkateSamples = 0;     // planted and faster than the threshold
	double MaxSpeed = 0.0;      // cm/s, planted
	double MeanSpeed = 0.0;
	double P95Speed = 0.0;
	double Distance = 0.0;      // cm slid while planted
	int32 WorstSample = INDEX_NONE;
};
FSkate MeasureSkate(const TArray<double>& Speed, const TArray<bool>& Contact, double Dt, double Threshold);

/** How the character moves while a clip plays: its own root motion, or (in place) a velocity in the character's frame
 *  turning at TurnRate (rad/s) about up. */
struct FCarry
{
	FVector2D Velocity = FVector2D::ZeroVector; // cm/s, component frame, at t = 0
	double TurnRate = 0.0;                      // rad/s
};
/** Where the carried character's origin is and how far it has turned at time T (closed form of the turning path). */
FVector3d CarryOffset(const FCarry& Carry, double T);
FQuat CarryTurn(const FCarry& Carry, double T);
/** A component-space point at time T, put in the world the carried character moves through. */
FVector3d ToWorld(const FCarry& Carry, double T, const FVector3d& Component);

/** The in-place velocity that best explains the planted samples: with the turn known, the world speed of a planted point
 *  is |p' + w (up x p) + V| in the character frame (a rotation keeps lengths), so the V that makes the planted feet stand
 *  stillest is minus the geometric median of p' + w (up x p) over every planted sample of every point (least absolute
 *  deviations, by Weiszfeld's iteration from the mean): a heel landing or lifting moves fast for a few samples and
 *  would drag a mean. Zero with no planted sample. */
FVector2D FitCarry(const TArray<TArray<FVector3d>>& Paths, const TArray<TArray<bool>>& Contact, double Dt, double TurnRate);

/** Coverage of a locomotion set over direction (degrees, 0 forward, positive to the right as the engine's yaw turns)
 *  and speed (cm/s): each speed ring split into Sectors sectors; a sector is covered when a clip of the ring
 *  points within half a sector of its centre. */
struct FClipMotion
{
	FString Name;
	double DirectionDeg = 0.0;
	double Speed = 0.0;
};
struct FRingCoverage
{
	double Low = 0.0, High = 0.0;
	TArray<int32> Clips;          // indices into the clips
	TArray<double> HolesDeg;      // centres of the sectors no clip covers
	double MaxGapDeg = 360.0;     // the widest angle between neighbouring clip directions
};
struct FCoverage
{
	bool bIdle = false;           // a clip slower than the idle speed
	TArray<FRingCoverage> Rings;
	int32 Sectors = 8;
	int32 Holes() const;
};
/** Rings from Edges (ascending speeds); with none, one ring per gait the clips show (walk below 250 cm/s, run below 500,
 *  sprint above), only those holding a clip. Clips under IdleSpeed count as idle. */
FCoverage Cover(const TArray<FClipMotion>& Clips, int32 Sectors, const TArray<double>& Edges, double IdleSpeed);

/** The bank of a turn: the lean whose tilted gravity balances the centripetal acceleration, atan(v^2 / (g r)) with
 *  v^2 / r = v w (w the path's turn rate), signed into the turn and clamped to MaxDeg. */
double BankAngleDeg(double Speed, double TurnRate, double Gravity, double MaxDeg);

/** A critically damped follower stepped by symplectic Euler (the step a physics drive takes) at Dt: the bank and the
 *  pelvis height chase their targets through it. Its frequency is kept inside the Jury bound of the step,
 *  w Dt <= 2(sqrt(z^2+1) - z) at z = 1. */
struct FFollower
{
	double Value = 0.0;
	double Velocity = 0.0;
	double Hz = 4.0;
	void Reset(double V) { Value = V; Velocity = 0.0; }
	double Step(double Target, double Dt);
};
/** X smoothed by the follower at Hz, run forward then back (zero phase: a known clip needs no lag); a loop is filtered
 *  over three copies of itself and the middle kept, so it joins at its wrap. */
TArray<double> ZeroPhase(const TArray<double>& X, double Hz, double Dt, bool bLoop);
/** The smooth signal at or below X everywhere: X zero-phase smoothed and clamped down to X, three times over. */
TArray<double> LowerEnvelope(const TArray<double>& X, double Hz, double Dt, bool bLoop);
/** The largest natural frequency (Hz) damping ratio Zeta keeps stable at step Dt (the Jury condition of symplectic
 *  Euler on a damped drive x'' = -w^2 x - 2 z w x'). */
double JuryBoundHz(double Zeta, double Dt);

/** The ground a foot lands on: flat, a slope, or a flight of stairs going up along a direction. Heights are relative to the
 *  ground at the clip's origin. */
struct FGround
{
	FVector2D Along = FVector2D(1.0, 0.0); // the stairs or slope climb along this (unit, world)
	bool bAlongGiven = false;              // else they climb the way the clip travels (Toward)
	double Start = 0.0;                    // cm along it where the first step (or the slope) begins
	double Rise = 0.0;                     // per step, cm (stairs)
	double Run = 0.0;                      // per step, cm (stairs); 0: no stairs
	double SlopeDeg = 0.0;                 // (slope) when no stairs
	int32 Steps = 0;                       // 0: the stairs go on
	double HeightAt(const FVector2D& XY) const;
	bool IsFlat() const { return Run <= 0.0 && FMath::IsNearlyZero(SlopeDeg); }
	/** This ground climbing along Travel (else Forward when the clip does not travel) unless Along was given. */
	FGround Toward(const FVector2D& Travel, const FVector2D& Forward) const;
};

/** One planted interval of a contact point: the samples [First, Last] (Last may be below First across a loop's wrap). */
struct FPlant
{
	int32 First = 0;
	int32 Last = 0;
};
TArray<FPlant> Plants(const TArray<bool>& Contact, bool bLoop);

/** Smoothstep blend weight of a lock released Since seconds ago over Blend seconds (1 while planted). */
double ReleaseWeight(double Since, double Blend);
} // namespace McpLocomotion
