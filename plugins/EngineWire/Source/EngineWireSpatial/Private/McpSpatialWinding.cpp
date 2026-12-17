// Copyright (c) 2025 EngineWire Contributors
//
// FWindingNumber (McpSpatialCore.h) over the core's fast winding numbers.

#include "McpSpatialCore.h"

#include "McpSpatialGuard.h"

#include "FastWindingNumber.h"

namespace McpSpatial
{
namespace
{
ewspatial::Mesh ToCoreSoup(TArrayView<const FVector3d> Positions, TArrayView<const int32> Indices)
{
    ewspatial::Mesh M;
    M.positions.reserve(Positions.Num());
    for (const FVector3d& P : Positions) M.positions.push_back({P.X, P.Y, P.Z});
    M.indices.assign(Indices.GetData(), Indices.GetData() + Indices.Num());
    return M;
}
} // namespace

FWindingNumber::FWindingNumber() = default;
FWindingNumber::~FWindingNumber() = default;
FWindingNumber::FWindingNumber(FWindingNumber&&) = default;
FWindingNumber& FWindingNumber::operator=(FWindingNumber&&) = default;

bool FWindingNumber::Build(TArrayView<const FVector3d> Positions, TArrayView<const int32> Indices, double Beta, int32 Order,
    const std::atomic<bool>* Stop)
{
    Impl.Reset();
    if (Indices.Num() % 3 != 0) return false;
    for (const int32 Index : Indices)
    {
        if (Index < 0 || Index >= Positions.Num()) return false;
    }
    ewspatial::FastWindingNumber::Options O;
    O.beta = FMath::Max(0.5, Beta);
    O.order = FMath::Clamp(Order, 0, 2);
    O.stop = Stop;
    try
    {
        Impl = MakeUnique<ewspatial::FastWindingNumber>(ToCoreSoup(Positions, Indices), O);
    }
    catch (...)
    {
        Impl.Reset();
        return false;
    }
    return true;
}

bool FWindingNumber::IsEmpty() const
{
    return !Impl || Impl->Empty();
}

int32 FWindingNumber::NumTriangles() const
{
    return Impl ? static_cast<int32>(Impl->NumTriangles()) : 0;
}

FBox3d FWindingNumber::Bounds() const
{
    if (IsEmpty()) return FBox3d(ForceInit);
    const ewspatial::Box& B = Impl->Bounds();
    return FBox3d(FVector3d(B.min.x, B.min.y, B.min.z), FVector3d(B.max.x, B.max.y, B.max.z));
}

double FWindingNumber::Query(const FVector3d& P) const
{
    return Impl ? Impl->Query({P.X, P.Y, P.Z}) : 0.0;
}

void FWindingNumber::QueryMany(TArrayView<const FVector3d> Points, TArrayView<double> Out) const
{
    // One value per point, as far as both go: a size mismatch is the caller's bug, never the editor's end.
    ensure(Points.Num() == Out.Num());
    const int32 Count = FMath::Min(Points.Num(), Out.Num());
    if (!Impl)
    {
        for (double& V : Out) V = 0.0;
        return;
    }
    // Query only reads the tree (it allocates nothing), so nothing is thrown here.
    Guard::ParallelFor(static_cast<size_t>(Count), [&](size_t I) {
        const FVector3d& P = Points[static_cast<int32>(I)];
        Out[static_cast<int32>(I)] = Impl->Query({P.X, P.Y, P.Z});
    });
}

double FWindingNumber::QueryExact(const FVector3d& P) const
{
    return Impl ? Impl->QueryExact({P.X, P.Y, P.Z}) : 0.0;
}

double FWindingNumber::NearestDistance(const FVector3d& P, int32& OutTriangle, FVector3d& OutBarycentric, double MaxDistance) const
{
    OutTriangle = INDEX_NONE;
    OutBarycentric = FVector3d::ZeroVector;
    if (!Impl) return MaxDistance;
    int Tri;
    double U, V, W;
    const double D = Impl->NearestDistance({P.X, P.Y, P.Z}, Tri, U, V, W, MaxDistance);
    OutTriangle = Tri;
    OutBarycentric = FVector3d(U, V, W);
    return D;
}
} // namespace McpSpatial
