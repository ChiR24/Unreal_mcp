// Copyright (c) 2025 EngineWire Contributors
//
// CrossingTriangles (McpSpatialCore.h): the pairs of triangles that cross, by the mesh's own triangle indices.

#include "McpSpatialCore.h"

#include "McpSpatialGuard.h"

#include "MeshTopology.h"

namespace McpSpatial
{
TArray<TPair<int32, int32>> CrossingTriangles(const FMesh& Mesh, double WeldTolerance, int32 MaxPairs, const std::atomic<bool>* Stop)
{
    TArray<TPair<int32, int32>> Out;
    if (!Guard::MeshProblem(Mesh, false).IsEmpty()) return Out;
    try
    {
        std::vector<ewspatial::Vec3> Raw;
        Raw.reserve(Mesh.Positions.Num());
        for (const FVector3d& P : Mesh.Positions) Raw.push_back({P.X, P.Y, P.Z});
        ewspatial::Mesh Welded;
        const std::vector<int32_t> Map = WeldTolerance >= 0.0 ? ewspatial::WeldPositions(Raw, WeldTolerance, Welded.positions, Stop) : std::vector<int32_t>();
        if (WeldTolerance < 0.0) Welded.positions = Raw;
        // Triangles a weld collapses drop out; the rest keep a map back to their own index.
        TArray<int32> Original;
        for (int32 T = 0; T + 2 < Mesh.Indices.Num(); T += 3)
        {
            int32 C[3];
            for (int32 K = 0; K < 3; ++K) C[K] = Map.empty() ? Mesh.Indices[T + K] : Map[static_cast<size_t>(Mesh.Indices[T + K])];
            if (C[0] == C[1] || C[1] == C[2] || C[0] == C[2]) continue;
            Welded.indices.insert(Welded.indices.end(), {C[0], C[1], C[2]});
            Original.Add(T / 3);
        }
        for (const std::pair<int32_t, int32_t>& P : ewspatial::FindSelfIntersections(Welded, static_cast<size_t>(FMath::Max(1, MaxPairs)), Guard::ParallelFor, Stop, WeldTolerance))
        {
            Out.Add({Original[P.first], Original[P.second]});
        }
    }
    catch (...)
    {
        Out.Reset(); // a stopped sweep (ewspatial::Stopped) included
    }
    return Out;
}
} // namespace McpSpatial
