// Copyright (c) 2025 EngineWire Contributors
//
// compile_physics_animation's per-step measures: a body's kinetic energy, and the spin between two of its rotations.

#include "PhysAnim/McpPhysAnim.h"

namespace McpPhysAnim
{
// Kinetic energy of a body moving with V and spinning with W (world), its diagonal inertia I in its bone's frame Q.
double Kinetic(double Mass, const FVector3d& I, const FQuat& Q, const FVector3d& V, const FVector3d& W)
{
	const FVector3d L = Q.UnrotateVector(W);
	return 0.5 * Mass * V.SizeSquared() + 0.5 * (I.X * L.X * L.X + I.Y * L.Y * L.Y + I.Z * L.Z * L.Z);
}

// The angular velocity that turns A into B over Dt (world).
FVector3d Spin(const FQuat& A, const FQuat& B, double Dt)
{
	FQuat D = B * A.Inverse();
	D.EnforceShortestArcWith(FQuat::Identity);
	FVector3d Axis;
	double Angle;
	D.ToAxisAndAngle(Axis, Angle);
	return Axis * (Angle / Dt);
}
} // namespace McpPhysAnim
