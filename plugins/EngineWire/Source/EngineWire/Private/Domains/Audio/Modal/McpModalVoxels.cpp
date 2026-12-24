// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalVoxels.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "Spatial/FastWinding.h"

namespace McpModalVoxels
{
using UE::Geometry::FDynamicMesh3;
using UE::Geometry::FDynamicMeshAABBTree3;
using FWindingTree = UE::Geometry::TFastWindingTree<FDynamicMesh3>;

struct FSource
{
    FDynamicMesh3 Mesh;
    TUniquePtr<FDynamicMeshAABBTree3> Tree;
    TUniquePtr<FWindingTree> Winding;
    FBox Bounds = FBox(ForceInit);
};

namespace
{
bool Load(UStaticMesh* Mesh, const FVector& Scale, FSource& Out, FString& OutError)
{
    const FMeshDescription* Description = McpHandlerUtils::MeshSource(Mesh);
    if (!Description)
    {
        OutError = TEXT("The static mesh has no source mesh to voxelize.");
        return false;
    }
    FMeshDescriptionToDynamicMesh Converter;
    Converter.Convert(Description, Out.Mesh);
    if (Out.Mesh.TriangleCount() == 0)
    {
        OutError = TEXT("The static mesh has no triangles.");
        return false;
    }
    for (const int32 Vid : Out.Mesh.VertexIndicesItr())
    {
        const FVector3d At = Out.Mesh.GetVertex(Vid) * FVector3d(Scale);
        Out.Mesh.SetVertex(Vid, At);
        Out.Bounds += FVector(At);
    }
    if (Scale.X * Scale.Y * Scale.Z < 0.0)
    {
        Out.Mesh.ReverseOrientation();
    }
    Out.Tree = MakeUnique<FDynamicMeshAABBTree3>(&Out.Mesh, true);
    Out.Winding = MakeUnique<FWindingTree>(Out.Tree.Get(), true);
    return true;
}

// An edge near Edge that fits the bounds' thinnest side a whole number of times: a bar, plate or slab is then exactly
// so many voxels thick, the one size the shares cannot place within a voxel. Of the two whole counts either side,
// the one whose voxel count (as the cube of the edge) is nearer the asked one.
double Snap(const FSource& Source, double Edge)
{
    const FVector Size = Source.Bounds.GetSize();
    const double Thinnest = FMath::Max(FMath::Min3(Size.X, Size.Y, Size.Z), 1e-3);
    const int32 Fewer = FMath::Max(1, FMath::FloorToInt(Thinnest / Edge)), More = Fewer + 1;
    const double MissFewer = FMath::Abs(3.0 * FMath::Loge(Edge * Fewer / Thinnest)), MissMore = FMath::Abs(3.0 * FMath::Loge(Edge * More / Thinnest));
    return Thinnest / (MissMore < MissFewer ? More : Fewer);
}

// The most voxels the bounds may hold at one edge (27 inside tests each): a mesh thin for its size, whose thinnest
// side snaps the edge far below what the budget asks, stops here rather than filling billions.
constexpr double MaxCells = 2000000.0;

// The voxels the mesh's bounds hold at that edge and the share of each inside, then the largest face-connected body;
// false (Out unchanged) when the bounds hold more than MaxCells.
bool Fill(const FSource& Source, double Edge, FShape& Out, FString& OutError)
{
    const FVector Size = Source.Bounds.GetSize();
    const FVector Cells(FMath::Max(1.0, FMath::CeilToDouble(Size.X / Edge)), FMath::Max(1.0, FMath::CeilToDouble(Size.Y / Edge)),
                        FMath::Max(1.0, FMath::CeilToDouble(Size.Z / Edge)));
    if (!(Cells.X * Cells.Y * Cells.Z <= MaxCells))
    {
        OutError = FString::Printf(TEXT("At a %.3g cm voxel edge the mesh's %.0f x %.0f x %.0f cm bounds hold %.0f voxels, past the %.0f one solve may fill: ")
                                   TEXT("its thinnest side is too thin for its size."), Edge, Size.X, Size.Y, Size.Z, Cells.X * Cells.Y * Cells.Z, MaxCells);
        return false;
    }
    McpModalFem::FVoxels& Voxels = Out.Voxels;
    Voxels.X = int32(Cells.X);
    Voxels.Y = int32(Cells.Y);
    Voxels.Z = int32(Cells.Z);
    Voxels.SizeM = Edge / 100.0;
    // Centred on the bounds, so a box of whole voxels lands on its own faces.
    Voxels.Origin = Source.Bounds.GetCenter() - 0.5 * Edge * FVector(Voxels.X, Voxels.Y, Voxels.Z);
    Voxels.Solid.Init(false, Voxels.X * Voxels.Y * Voxels.Z);
    Voxels.Fill.Init(0.f, Voxels.X * Voxels.Y * Voxels.Z);
    // The share inside from 27 points a voxel, so a voxel the surface cuts counts for what of it is solid.
    for (int32 K = 0; K < Voxels.Z; ++K)
    {
        for (int32 J = 0; J < Voxels.Y; ++J)
        {
            for (int32 I = 0; I < Voxels.X; ++I)
            {
                const FVector3d Corner = FVector3d(Voxels.Origin) + Edge * FVector3d(I, J, K);
                int32 Inside = 0;
                for (int32 S = 0; S < 27; ++S)
                {
                    const FVector3d At = Corner + Edge / 3.0 * FVector3d(S % 3 + 0.5, (S / 3) % 3 + 0.5, S / 9 + 0.5);
                    Inside += Source.Winding->FastWindingNumber(At) >= 0.5 ? 1 : 0;
                }
                const int32 Index = (K * Voxels.Y + J) * Voxels.X + I;
                Voxels.Fill[Index] = Inside / 27.f;
                Voxels.Solid[Index] = Inside > 0;
            }
        }
    }
    TArray<int32> Body;
    Body.Init(-1, Voxels.Solid.Num());
    int32 Best = -1, BestCount = 0, Bodies = 0;
    TArray<int32> Queue; // breadth first, read from Head: TArray::Pop's shrink flag changed type across 5.x
    for (int32 Start = 0; Start < Voxels.Solid.Num(); ++Start)
    {
        if (!Voxels.Solid[Start] || Body[Start] >= 0)
        {
            continue;
        }
        int32 Count = 0;
        Queue.Reset();
        Queue.Add(Start);
        Body[Start] = Bodies;
        for (int32 Head = 0; Head < Queue.Num(); ++Head)
        {
            const int32 At = Queue[Head];
            ++Count;
            const int32 I = At % Voxels.X, J = (At / Voxels.X) % Voxels.Y, K = At / (Voxels.X * Voxels.Y);
            const FIntVector Steps[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
            for (const FIntVector& Step : Steps)
            {
                if (Voxels.IsSolid(I + Step.X, J + Step.Y, K + Step.Z))
                {
                    const int32 Next = ((K + Step.Z) * Voxels.Y + J + Step.Y) * Voxels.X + I + Step.X;
                    if (Body[Next] < 0)
                    {
                        Body[Next] = Bodies;
                        Queue.Add(Next);
                    }
                }
            }
        }
        if (Count > BestCount)
        {
            BestCount = Count;
            Best = Bodies;
        }
        ++Bodies;
    }
    Out.Dropped = 0;
    for (int32 Index = 0; Index < Voxels.Solid.Num(); ++Index)
    {
        if (Voxels.Solid[Index] && Body[Index] != Best)
        {
            Voxels.Solid[Index] = false;
            Voxels.Fill[Index] = 0.f;
            ++Out.Dropped;
        }
    }
    Out.Bounds = Source.Bounds;
    Out.Triangles = Source.Mesh.TriangleCount();
    return true;
}
} // namespace

TSharedPtr<const FSource, ESPMode::ThreadSafe> Read(UStaticMesh* Mesh, const FVector& Scale, FString& OutError)
{
    const TSharedRef<FSource, ESPMode::ThreadSafe> Source = MakeShared<FSource, ESPMode::ThreadSafe>(); // never moved: its trees point into it
    return Load(Mesh, Scale, *Source, OutError) ? TSharedPtr<const FSource, ESPMode::ThreadSafe>(Source) : nullptr;
}

bool Voxelize(const FSource& Source, int32 Budget, FShape& Out, FString& OutError)
{
    Budget = FMath::Max(Budget, 8);
    const FVector Size = Source.Bounds.GetSize();
    double Edge = FMath::Pow(FMath::Max(Size.X * Size.Y * Size.Z, 1e-6) / Budget, 1.0 / 3.0);
    // The solid share of the bounds is unknown until counted: rescale the edge by the cube root of the miss.
    for (int32 Round = 0; Round < 6; ++Round)
    {
        if (!Fill(Source, Snap(Source, Edge), Out, OutError))
        {
            // Out still holds the pass before (Fill leaves it as it was): one that found nothing inside is told, not
            // taken for proof that the mesh is open (its samples can miss the thin walls of a closed hollow mesh).
            OutError += Round > 0 && Out.Voxels.Count() + Out.Dropped == 0
                            ? TEXT(" At the coarser voxel edge tried before it no voxel was inside the mesh: it is open, or its walls are thinner than that edge.")
                            : TEXT("");
            return false;
        }
        // The next edge is corrected from the snapped edge that counted these voxels, not from the one asked for.
        const double Counted = Out.Voxels.SizeM * 100.0;
        const int32 Count = Out.Voxels.Count() + Out.Dropped;
        if (Count == 0)
        {
            Edge = 0.5 * Counted;
            continue;
        }
        const double Miss = double(Count) / Budget;
        if (Miss > 0.8 && Miss <= 1.05)
        {
            break;
        }
        Edge = Counted * FMath::Pow(Miss, 1.0 / 3.0) * (Miss > 1.05 ? 1.01 : 0.99);
    }
    // Six rounds that did not land leave too many voxels: corrected once more from the edge that counted them (Edge has
    // already moved on from it).
    if (Out.Voxels.Count() + Out.Dropped > Budget * 1.3 &&
        !Fill(Source, Snap(Source, Out.Voxels.SizeM * 100.0 * FMath::Pow(double(Out.Voxels.Count() + Out.Dropped) / Budget, 1.0 / 3.0) * 1.02), Out, OutError))
    {
        return false;
    }
    if (Out.Voxels.Count() == 0)
    {
        OutError = TEXT("No voxel is inside the mesh: it is open (no inside to fill).");
        return false;
    }
    return true;
}

bool VoxelizeAt(const FSource& Source, double EdgeCm, FShape& Out, FString& OutError)
{
    if (!Fill(Source, Snap(Source, EdgeCm), Out, OutError))
    {
        return false;
    }
    if (Out.Voxels.Count() == 0)
    {
        OutError = TEXT("No voxel is inside the mesh at that voxel size.");
        return false;
    }
    return true;
}
} // namespace McpModalVoxels

#endif
