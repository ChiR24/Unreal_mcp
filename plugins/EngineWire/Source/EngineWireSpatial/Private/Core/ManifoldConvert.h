// Copyright (c) 2025 EngineWire Contributors
//
// Between the core's attributed meshes and Manifold's MeshGL64: groups as runs with reserved original IDs, corner
// attributes as vertex properties, coincident positions joined by the merge vectors. Used only inside the module.

#pragma once

#include "ManifoldOps.h"
#include "manifold/manifold.h"

#include <cstdint>
#include <map>

namespace ewspatial
{
namespace detail
{
/** Seconds on a steady clock. */
double Now();
const char* ErrorCode(manifold::Manifold::Error e);
const char* ErrorText(manifold::Manifold::Error e);

/** Where each run of a converted mesh came from. */
struct RunSource
{
    int32_t operand = 0;
    int32_t group = 0;
    bool closure = false; // the run's triangles close an opening (a cap a repair added)
};

/** Mesh to MeshGL64: one property vertex per distinct (position, corner attributes); runs per group. */
manifold::MeshGL64 ToMeshGL(const AttributedMesh& mesh, int32_t operand, std::map<uint32_t, RunSource>& sources);

/** MeshGL64 back to a mesh: property vertices joined by the merge vectors into positions, runs into groups. */
void FromMeshGL(const manifold::MeshGL64& gl, int numCornerProps, int normalProp, const std::map<uint32_t, RunSource>& sources,
                AttributedMesh& out, std::vector<int32_t>& triOperand);

size_t CountShells(const AttributedMesh& mesh);

/** The manifold's status, or its mesh and measures, into r. */
void FillResult(const manifold::Manifold& m, int numCornerProps, int normalProp, const std::map<uint32_t, RunSource>& sources,
                ManifoldResult& r);
} // namespace detail
} // namespace ewspatial
