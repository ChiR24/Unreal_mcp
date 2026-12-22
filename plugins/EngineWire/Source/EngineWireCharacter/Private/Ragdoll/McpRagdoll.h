// Copyright (c) 2025 EngineWire Contributors
//
// Ragdoll and physical animation, compiled from a skeletal mesh's own skin and skeleton:
// 1. Anatomical classification of the bone tree (McpAutoRig::ClassifyChains: spine, neck, shoulders, arms, legs,
//    fingers, tails) into body classes (pelvis, abdomen, thorax, neck, head, clavicle, upper arm, forearm, hand,
//    finger, thigh, shank, foot, toe, tail).
// 2. A capsule per body from the vertices its bone moves: weight-weighted principal axes (Jacobi eigen-decomposition
//    of the weighted covariance), the extent and radius from weighted quantiles along and around the axis, a taper
//    from a weighted least-squares line of radius along it; siblings shrunk to a clearance, other bodies that touch at
//    rest kept from colliding.
// 3. Masses from Dempster's segment fractions (as tabulated by Winter) of the total, parent/child ratios clamped to at
//    most 5:1, inertia conditioning on.
// 4. Joint limits from anatomical ranges (flexion/extension, abduction/adduction, twist), each joint's frame turned so
//    its range is centred, hinges (knee, elbow, fingers) bending the way the body bends.
// 5. Physical animation profiles (CombatStiff, HitReactMedium, LimpRagdoll) as critically damped drives whose
//    natural frequency stays inside the discrete stability bound of a 60 Hz step.
// 6. A hit-reaction table: per direction the bodies an impulse lands on and the impulse that gives them a set speed.
#pragma once

#include "CoreMinimal.h"
#include "Rig/McpAutoRig.h"

class FJsonObject;
class FJsonValue;

namespace McpRagdoll
{
struct FBody
{
	int32 Bone = INDEX_NONE;
	FString Class;              // pelvis, abdomen, thorax, neck, head, clavicle, upperarm, forearm, hand, finger, thigh, shank, foot, toe, tail
	int32 ParentBody = INDEX_NONE;
	int32 Side = 0;
	FVector3d Center = FVector3d::ZeroVector; // component space
	FVector3d Axis = FVector3d::ZAxisVector;  // the capsule's long axis, component space
	double Radius = 1.0;
	double Radius0 = 1.0;       // taper: radius at the start of the axis
	double Radius1 = 1.0;       // and at its end
	double Length = 0.0;        // the cylinder between the caps
	double FittedRadius = 1.0;  // before the clearance pass
	int32 Samples = 0;
	double Mass = 1.0;          // kg
	double Volume() const { return PI * Radius * Radius * Length + 4.0 / 3.0 * PI * Radius * Radius * Radius; }
};

struct FFitOptions
{
	double MinWeight = 0.3;          // vertices a bone moves at least this much
	double RadiusQuantile = 0.6;     // of the distance around the axis
	double ExtentQuantile = 0.02;    // trimmed off each end of the extent along it
	double Clearance = 0.25;         // cm between sibling capsules
	double MinRadiusShare = 0.4;     // the clearance pass never takes a radius below this share of its fit
	bool bFingers = false;           // fingers get bodies of their own
	int32 Toes = -1;                 // toes get bodies (1) or ride the foot (0); -1 by build: a four-legged body stands on its toes
};

struct FCompiled
{
	TArray<FBody> Bodies;
	TArray<TPair<int32, int32>> NoCollide;   // body pairs kept from colliding (touching at rest, or joined)
	TArray<double> DriveLoad;                // per body: its subtree's composite inertia over its own (PlanDriveLoads)
	TArray<FString> Notes;
	FVector3d Forward = FVector3d::YAxisVector;
	FVector3d Lateral = FVector3d::XAxisVector;
	FVector3d Up = FVector3d::ZAxisVector;
	bool bQuadruped = false;
};

/** Classifies, fits and sizes the bodies (stages 1 and 2). */
bool FitBodies(const McpAutoRig::FSurface& Surface, const McpAutoRig::FSkeleton& Skeleton, const TArray<TArray<McpAutoRig::FInfluence>>& Weights,
	const FFitOptions& Options, FCompiled& Out, FString& OutError);

/** The longest path, in edges, of the forest the edges make over N nodes: how many Gauss-Seidel passes a correction takes to
 *  cross a body tree joint by joint. */
int32 TreeDiameter(int32 N, const TArray<TPair<int32, int32>>& Edges);
/** Gauss-Seidel passes to take a joint error across a chain of Diameter joints down to Residual of itself: on the path
 *  graph the sweep's spectral radius is cos^2(pi/(D+1)), so k = ln(Residual) / ln(cos^2(pi/(D+1))); at least 8 (the
 *  engine's default), at most 255. */
int32 PositionIterationsFor(int32 Diameter, double Residual = 0.25);
/** Dempster/Winter masses over TotalMass kg, parent/child ratios clamped to MaxRatio (stage 3). */
void AllocateMass(FCompiled& Compiled, double TotalMass, double MaxRatio);

using McpAutoRig::FRange;
using McpAutoRig::RangeFor;

/** A joint between a body and its parent: frames at the joint (bone spaces) and the centred half ranges. */
struct FJoint
{
	int32 Body = INDEX_NONE;
	int32 Parent = INDEX_NONE;
	FTransform ChildFrame;    // in the child bone's space
	FTransform ParentFrame;   // in the parent bone's space
	double Swing1 = 0.0;      // half range about the frame's Z (flexion), degrees
	double Swing2 = 0.0;      // about its Y (abduction)
	double Twist = 0.0;       // about its X (the bone)
	FRange Range;
};

/** Frames and limits for every body's joint to its parent (stage 4). */
TArray<FJoint> PlanJoints(const McpAutoRig::FSkeleton& Skeleton, const FCompiled& Compiled);

/** The hard half range written for an axis the joint plan gives none, when another axis of the joint has one. */
constexpr double LockedRangeDeg = 1.0;
/** The half ranges a joint is written with (twist, swing 1, swing 2), degrees, as McpRagdollWrite writes them: an axis
 *  with no range is held to LockedRangeDeg while another axis has one, and all three are locked (zero) when none has. */
FVector3d WrittenHalves(const FJoint& J);
/** How far a swing lies past the elliptical cone Chaos limits it to, (s1/Half1)^2 + (s2/Half2)^2 <= 1 (Swing1 and Swing2
 *  its angles about Z and Y in Chaos's swing coordinates, all in degrees), measured along the swing's own direction:
 *  its angle less the cone's reach that way. A zero half range admits no swing about its axis. Where the halves are
 *  within 1e-3 rad of each other Chaos limits a circular cone, the swing's own angle against the half range. */
double PastSwingCone(double Swing1, double Swing2, double Half1, double Half2);

/** Stage 4b: the joints widened and re-centred until every key of Clips (per clip, per key, per bone of Skeleton,
 *  component space) lies inside their limits with Margin degrees to spare; a row per joint that had to change. */
void FitLimitsToClips(const McpAutoRig::FSkeleton& Skeleton, const FCompiled& Compiled, const TArray<TArray<TArray<FTransform>>>& Clips, double Margin,
	TArray<FJoint>& Joints, TArray<TSharedPtr<FJsonValue>>& Rows);

/** The body pairs that come within Clearance of each other at a key of Clips added to the pairs kept from colliding;
 *  how many were added. */
int32 KeepClipContactsApart(const McpAutoRig::FSkeleton& Skeleton, const TArray<TArray<TArray<FTransform>>>& Clips, double Clearance, FCompiled& Compiled);

/** One physical animation profile: acceleration drives, critically damped (stage 5). */
struct FProfile
{
	FName Name;
	double Frequency = 2.0;       // Hz asked
	double Damping = 1.0;         // ratio
	double Used = 2.0;            // Hz after the stability bound
	double OrientationStrength = 0.0;
	double AngularVelocityStrength = 0.0;
	double PositionStrength = 0.0;
	double VelocityStrength = 0.0;
	bool bLocal = true;
};
/** The factors the physical animation component multiplies a profile's drive strengths by before they reach Chaos
 *  (its constraint settings' drive scales; all 1 where the engine applies none). A designed spring is written divided
 *  by them, and a written one is read multiplied by them. */
struct FDriveScale
{
	double AngularStiffness = 1.0, AngularDamping = 1.0, LinearStiffness = 1.0, LinearDamping = 1.0;
};
FDriveScale EngineDriveScale();
TArray<FProfile> PlanProfiles(double Dt);

/** A body for the load of its drive: its parent, mass (kg), centre of mass and the joint it turns about (cm), and its
 *  mean inertia about its centre of mass (a third of the trace, kg cm2). */
struct FMassPoint
{
	int32 Parent = INDEX_NONE;
	double Mass = 0.0;
	FVector3d Com = FVector3d::ZeroVector, Joint = FVector3d::ZeroVector;
	double MeanInertia = 0.0;
};
/** Per body, the mean composite inertia of it and every body below it about its joint, over its own about its centre of
 *  mass (at least 1; 1 for a root): what an acceleration drive's strengths must be multiplied by for the subtree to
 *  swing at the drive's frequency. */
TArray<double> SubtreeLoad(const TArray<FMassPoint>& Bodies);
/** A solid capsule's mean inertia about its centre (kg cm2). */
double CapsuleMeanInertia(const FBody& B);
/** Compiled.DriveLoad from the bodies' masses and capsules and the joints at the reference pose (stage 5). */
void PlanDriveLoads(const McpAutoRig::FSkeleton& Skeleton, FCompiled& Compiled);

/** The hit-reaction table (stage 6) as JSON rows. */
TArray<TSharedPtr<FJsonValue>> HitTable(const FCompiled& Compiled, double Speed);

/** Pairs of collision-enabled bodies whose capsules interpenetrate at rest deeper than Depth (cm). */
TArray<TPair<int32, int32>> Interpenetrating(const FCompiled& Compiled, double Depth);

/** Distance between two capsules' axis segments, less their radii (negative: overlap). */
double CapsuleGap(const FBody& A, const FBody& B);
/** The distance between segments P1Q1 and P2Q2 (Ericson, Real-Time Collision Detection 5.1.9). */
double SegmentDistance(const FVector3d& P1, const FVector3d& Q1, const FVector3d& P2, const FVector3d& Q2);
} // namespace McpRagdoll
