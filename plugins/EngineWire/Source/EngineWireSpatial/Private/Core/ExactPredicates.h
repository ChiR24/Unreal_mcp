// Copyright (c) 2025 EngineWire Contributors
//
// Exact orientation signs on double coordinates (Shewchuk 1997): a floating-point filter answers when its error bound
// allows, and exact expansion arithmetic answers the rest, so a sign is never wrong however close to zero.

#pragma once

#include "SpatialMath.h"

namespace ewspatial
{
/** Sign of dot(d - a, (b - a) x (c - a)): +1 when d lies on the side the right-hand normal of a, b, c points to. */
int Orient3D(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d);

/** Sign of (b - a) x (c - a) in the plane: +1 counter-clockwise. */
int Orient2D(double ax, double ay, double bx, double by, double cx, double cy);
} // namespace ewspatial
