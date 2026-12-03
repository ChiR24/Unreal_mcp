// Copyright (c) 2025 EngineWire Contributors
//
// Decimation that cannot fold a surface through itself: quadric-error edge collapse (Garland and Heckbert 1997) where
// each collapse must keep the link condition (the surface stays a closed 2-manifold), turn no face over, and make no
// new triangle cross another, by the exact triangle test.

#pragma once

#include "SpatialMath.h"

namespace ewspatial
{
struct SimplifyStats
{
    size_t collapses = 0;
    size_t rejectedCrossing = 0;
    size_t rejectedShape = 0;
};

/**
 * Collapses edges of a closed manifold mesh while every original face plane a vertex stands for stays within tolerance
 * of it (the quadric sum bounds the largest of those distances). Unused vertices are dropped.
 */
SimplifyStats SimplifyWithoutCrossing(Mesh& mesh, double tolerance);
} // namespace ewspatial
