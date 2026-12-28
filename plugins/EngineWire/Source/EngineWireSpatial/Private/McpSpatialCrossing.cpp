// Copyright (c) 2025 EngineWire Contributors
//
// CrossingTriangles (McpSpatialCore.h): the pairs of triangles that cross, by the mesh's own triangle indices.

#include "McpSpatialCore.h"

#include "McpSpatialGuard.h"

#include "MeshTopology.h"

namespace McpSpatial
{
TArray<TPair<int32, int32>> CrossingTriangles(const FMesh& Mesh, double WeldTolerance, int32 MaxPairs, const std::atomic<bool>* Stop, TArrayView<const uint8> Sides)
{
    TArray<TPair<int32, int32>> Out;
    if (!Guard::MeshProblem(Mesh, false).IsEmpty() || !ensure(Sides.Num() == 0 || Sides.Num() == Mesh.NumTriangles())) return Out;
    const auto BoxOf = [&Mesh](int32 T)
    {
        FBox3d Box(ForceInit);
        for (int32 K = 0; K < 3; ++K) Box += Mesh.Positions[Mesh.Indices[3 * T + K]];
        return Box;
    };
    // A side meets the other one and what is of neither: its triangles clear of both are left out before anything is welded.
    FBox3d Of[3] = {FBox3d(ForceInit), FBox3d(ForceInit), FBox3d(ForceInit)};
    for (int32 T = 0; T < Sides.Num(); ++T) Of[Sides[T]] += BoxOf(T);
    const FBox3d Against[3] = {FBox3d(ForceInit), Of[0] + Of[2], Of[0] + Of[1]};
    try
    {
        TArray<int32> Searched;
        TArray<int32> At; // a position's place among the welded ones, for the corners in use
        At.Init(INDEX_NONE, Mesh.Positions.Num());
        for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
        {
            const uint8 Side = Sides.Num() ? Sides[T] : 0;
            if (Side != 0 && !(Against[Side].IsValid && Against[Side].Intersect(BoxOf(T)))) continue;
            Searched.Add(T);
            for (int32 K = 0; K < 3; ++K) At[Mesh.Indices[3 * T + K]] = 0;
        }
        std::vector<ewspatial::Vec3> Raw;
        for (int32 V = 0; V < At.Num(); ++V)
        {
            if (At[V] == INDEX_NONE) continue;
            At[V] = static_cast<int32>(Raw.size());
            Raw.push_back({Mesh.Positions[V].X, Mesh.Positions[V].Y, Mesh.Positions[V].Z});
        }
        ewspatial::Mesh Welded;
        const std::vector<int32_t> Map = WeldTolerance >= 0.0 ? ewspatial::WeldPositions(Raw, WeldTolerance, Welded.positions, Stop) : std::vector<int32_t>();
        if (WeldTolerance < 0.0) Welded.positions = Raw;
        // Triangles a weld collapses drop out; the rest keep a map back to their own index.
        TArray<int32> Original;
        std::vector<uint8_t> Side;
        for (const int32 T : Searched)
        {
            int32 C[3];
            for (int32 K = 0; K < 3; ++K) C[K] = Map.empty() ? At[Mesh.Indices[3 * T + K]] : Map[static_cast<size_t>(At[Mesh.Indices[3 * T + K]])];
            if (C[0] == C[1] || C[1] == C[2] || C[0] == C[2]) continue;
            Welded.indices.insert(Welded.indices.end(), {C[0], C[1], C[2]});
            Original.Add(T);
            if (Sides.Num()) Side.push_back(Sides[T]);
        }
        for (const std::pair<int32_t, int32_t>& P : ewspatial::FindSelfIntersections(Welded, static_cast<size_t>(FMath::Max(1, MaxPairs)), Guard::ParallelFor, Stop, WeldTolerance, Side))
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
