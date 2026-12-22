// Copyright (c) 2025 EngineWire Contributors

#include "McpSpatialGuard.h"

#include "Async/ParallelFor.h"
#include "Misc/ScopeLock.h"

#include "ManifoldOps.h"

#include <atomic>
#include <exception>
#include <string>

namespace McpSpatial::Guard
{
FString MeshProblem(const FMesh& Mesh, bool bAttributes)
{
    if (Mesh.Indices.Num() % 3 != 0)
        return FString::Printf(TEXT("%d indices are not whole triangles (3 per triangle)"), Mesh.Indices.Num());
    for (int32 I = 0; I < Mesh.Indices.Num(); ++I)
    {
        if (!Mesh.Positions.IsValidIndex(Mesh.Indices[I]))
            return FString::Printf(TEXT("index %d is %d, but there are %d positions"), I, Mesh.Indices[I], Mesh.Positions.Num());
    }
    if (!bAttributes) return FString();
    const int64 Corners = 3 * static_cast<int64>(Mesh.NumTriangles());
    if (Mesh.NumCornerProps < 0) return FString::Printf(TEXT("NumCornerProps is %d"), Mesh.NumCornerProps);
    if (Mesh.CornerProps.Num() != Corners * Mesh.NumCornerProps)
        return FString::Printf(TEXT("%d corner attributes, but %lld corners of %d each need %lld"), Mesh.CornerProps.Num(), Corners,
                               Mesh.NumCornerProps, Corners * Mesh.NumCornerProps);
    if (Mesh.TriGroups.Num() != 0 && Mesh.TriGroups.Num() != Mesh.NumTriangles())
        return FString::Printf(TEXT("%d triangle groups for %d triangles"), Mesh.TriGroups.Num(), Mesh.NumTriangles());
    if (Mesh.NormalProp != -1 && (Mesh.NormalProp < 0 || Mesh.NormalProp + 3 > Mesh.NumCornerProps))
        return FString::Printf(TEXT("NormalProp %d does not leave 3 of the %d corner attributes for the normal"), Mesh.NormalProp,
                               Mesh.NumCornerProps);
    return FString();
}

void DescribeCurrentException(FString& OutErrorCode, FString& OutError)
{
    std::string Code, Text;
    ewspatial::DescribeCurrentException(Code, Text);
    OutErrorCode = UTF8_TO_TCHAR(Code.c_str());
    OutError = UTF8_TO_TCHAR(Text.c_str());
}

void ParallelFor(size_t N, const std::function<void(size_t)>& Body)
{
    if (N == 0) return;
    std::exception_ptr Failure;
    std::atomic<bool> bFailed{false};
    FCriticalSection Lock;
    // Batches of 64 keep the scheduling cost well under one field evaluation's. Off the game thread (a compiler's worker)
    // the batches run at background priority, so the frame's own tasks, which the editor's tick waits on, never queue
    // behind them.
    const int32 Batches = static_cast<int32>((N + 63) / 64);
    const EParallelForFlags Flags = IsInGameThread() ? EParallelForFlags::None : EParallelForFlags::BackgroundPriority;
    ::ParallelFor(Batches, [&](int32 Batch) {
        if (bFailed.load(std::memory_order_relaxed)) return;
        const size_t Begin = static_cast<size_t>(Batch) * 64;
        const size_t End = FMath::Min(N, Begin + 64);
        try
        {
            for (size_t I = Begin; I < End; ++I) Body(I);
        }
        catch (...)
        {
            FScopeLock Held(&Lock);
            if (!Failure) Failure = std::current_exception();
            bFailed.store(true, std::memory_order_relaxed);
        }
    }, Flags);
    if (Failure) std::rethrow_exception(Failure);
}
} // namespace McpSpatial::Guard
