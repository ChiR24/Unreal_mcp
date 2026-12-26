// McpMeshMasksAsset.cpp: the masks (McpMeshMasks.h) baked into a static mesh asset's own source geometry; and what is spared of them.
#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"
#include "Domains/AssetWorkflow/Finish/McpMeshMasksFolds.h"

#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshToMeshDescription.h"
#include "Engine/StaticMesh.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "StaticMeshAttributes.h"

namespace McpMeshMasks::MaskParts
{
void SpareThinParts(const UE::Geometry::FDynamicMesh3& Mesh, const FFaces& Faces, double Width, TArray<float>& InOutShares)
{
    struct FCube
    {
        double Area = 0.0, Covered = 0.0;
        FVector3d Moment = FVector3d::ZeroVector; // Area times place: its middle is where its surface is
    };
    const double Side = Width * 2.0;
    TMap<TPair<int32, FIntVector>, FCube> Cubes; // of each smooth face by itself
    const auto CubeOf = [Side](const FVector3d& Place)
    {
        return FIntVector(FMath::FloorToInt32(Place.X / Side), FMath::FloorToInt32(Place.Y / Side), FMath::FloorToInt32(Place.Z / Side));
    };
    for (const int32 TriangleId : Mesh.TriangleIndicesItr())
    {
        const UE::Geometry::FIndex3i Ids = Mesh.GetTriangle(TriangleId);
        const FVector3d A = Mesh.GetVertex(Ids.A), B = Mesh.GetVertex(Ids.B), C = Mesh.GetVertex(Ids.C);
        const double Longest = FMath::Sqrt(FMath::Max3((B - A).SquaredLength(), (C - B).SquaredLength(), (A - C).SquaredLength()));
        const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Longest * 2.0 / Side), 1, 8); // a large triangle counts where it is, piece by piece
        const double Each = Mesh.GetTriArea(TriangleId) / (Steps * Steps);
        const int32* const Spot = &Faces.OfCorner[TriangleId * 3];
        for (int32 Piece = 0; Piece < Steps * Steps * 2; ++Piece) // each small square is two of them, and half the squares lie outside
        {
            const double U = (Piece / 2 % Steps + (1 + Piece % 2) / 3.0) / Steps, V = (Piece / 2 / Steps + (1 + Piece % 2) / 3.0) / Steps;
            if (U + V < 1.0)
            {
                const FVector3d Place = A * (1.0 - U - V) + B * U + C * V;
                FCube& Cube = Cubes.FindOrAdd({Faces.OfTriangle[TriangleId], CubeOf(Place)});
                Cube.Area += Each;
                Cube.Covered += Each * (InOutShares[Spot[0]] * (1.0 - U - V) + InOutShares[Spot[1]] * U + InOutShares[Spot[2]] * V);
                Cube.Moment += Place * Each;
            }
        }
    }
    for (int32 Spot = 0; Spot < Faces.Spots.Num(); ++Spot)
    {
        const FVector3d Place = Mesh.GetVertex(Faces.Spots[Spot].Vertex);
        const FIntVector Middle = CubeOf(Place);
        double Area = 0.0, Covered = 0.0;
        for (int32 Beside = 0; InOutShares[Spot] > 0.0f && Beside < 27; ++Beside)
        {
            if (const FCube* Cube = Cubes.Find({Faces.Spots[Spot].Face, Middle + FIntVector(Beside % 3 - 1, Beside / 3 % 3 - 1, Beside / 9 - 1)}))
            {
                const double Near = FMath::Square(FMath::Max(0.0, 1.0 - (Cube->Moment / Cube->Area - Place).SquaredLength() / FMath::Square(Side * 1.5)));
                Area += Cube->Area * Near;
                Covered += Cube->Covered * Near;
            }
        }
        const double Bare = Area > 0.0 ? 1.0 - Covered / Area : 0.0;
        InOutShares[Spot] *= static_cast<float>(FMath::Square(FMath::Min(1.0, 2.3 * Bare))); // the corner of a wide face is half covered, and worn most
    }
}
} // namespace McpMeshMasks::MaskParts

namespace McpMeshMasks
{
namespace
{
// Whether the vertex colours say anything: many meshes, the engine's own shapes among them, have one colour all over.
bool IsPainted(const UE::Geometry::FDynamicMesh3& Mesh)
{
    const UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryColors() : nullptr;
    TOptional<FVector4f> First;
    for (int32 Id = 0; Colors && Id < Colors->MaxElementID(); ++Id)
    {
        if (Colors->IsElement(Id))
        {
            const FVector4f Color = Colors->GetElement(Id);
            if (First && !First->Equals(Color, 0.004f))
            {
                return true;
            }
            First = Color;
        }
    }
    return false;
}

// Corners stand close together where the masks turn, so a mean over them would tell of the rims alone.
FVector4f MeanOverSurface(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<FVector4f>& Colors)
{
    FVector4f Sum(0.0f, 0.0f, 0.0f, 0.0f);
    double Area = 0.0;
    for (const int32 TriangleId : Mesh.TriangleIndicesItr())
    {
        const UE::Geometry::FIndex3i Corners = Mesh.GetTriangle(TriangleId);
        const double Each = Mesh.GetTriArea(TriangleId);
        Sum += (Colors[Corners.A] + Colors[Corners.B] + Colors[Corners.C]) * static_cast<float>(Each / 3.0);
        Area += Each;
    }
    return Area > 0.0 ? Sum / static_cast<float>(Area) : Sum;
}
} // namespace

int32 SplitToMasks(UE::Geometry::FDynamicMesh3& Mesh, FSettings Settings, double Shortest, int32 MaxTriangles)
{
    struct FHalf
    {
        double Length2;
        int32 Edge, Middle;
        UE::Geometry::FIndex2i Ends;
    };
    Settings.Blur = 0; // or a rim is split for its blur
    Settings.Rays = FMath::Min(Settings.Rays, 16); // a sixteenth is finer than the difference that counts below
    int32 Splits = 0;
    for (int32 Round = 0; Round < 6 && Mesh.TriangleCount() < MaxTriangles; ++Round) // each halves what it splits
    {
        UE::Geometry::FDynamicMesh3 Tried; // with every edge halved, to be measured in the middle
        Tried.Copy(Mesh, false, false, false, false);
        if (Mesh.HasAttributes() && Mesh.Attributes()->HasMaterialID())
        {
            Tried.EnableAttributes();
            Tried.Attributes()->EnableMaterialID();
            Tried.Attributes()->GetMaterialID()->Copy(*Mesh.Attributes()->GetMaterialID());
        }
        TArray<FHalf> Halves;
        for (const int32 Edge : Mesh.EdgeIndicesItr()) // a split keeps the numbers and the ends of all other edges
        {
            const UE::Geometry::FIndex2i Ends = Mesh.GetEdgeV(Edge);
            const double Length2 = (Mesh.GetVertex(Ends.A) - Mesh.GetVertex(Ends.B)).SquaredLength();
            UE::Geometry::FDynamicMesh3::FEdgeSplitInfo Info;
            if (Length2 > Shortest * Shortest && Tried.SplitEdge(Edge, Info) == UE::Geometry::EMeshResult::Ok)
            {
                Halves.Add({Length2, Edge, Info.NewVertex, Ends});
            }
        }
        const TArray<FVector4f> Masks = Halves.Num() > 0 ? Bake(Tried, Settings).Colors : TArray<FVector4f>();
        Halves.RemoveAll([&Masks](const FHalf& Half)
        {
            const FVector4f Off = Masks[Half.Middle] - (Masks[Half.Ends.A] + Masks[Half.Ends.B]) * 0.5f;
            return FMath::Max3(FMath::Abs(Off.X), FMath::Abs(Off.Y), FMath::Abs(Off.Z)) < 0.12f;
        });
        if (Halves.Num() == 0)
        {
            break;
        }
        Halves.Sort([](const FHalf& A, const FHalf& B) { return A.Length2 != B.Length2 ? A.Length2 > B.Length2 : A.Edge < B.Edge; });
        for (const FHalf& Half : Halves)
        {
            UE::Geometry::FDynamicMesh3::FEdgeSplitInfo Info;
            Splits += Mesh.TriangleCount() < MaxTriangles && Mesh.SplitEdge(Half.Edge, Info) == UE::Geometry::EMeshResult::Ok ? 1 : 0;
        }
    }
    return Splits;
}

FString BakeInto(UStaticMesh& Mesh, const FSettings& Settings, double Finest, int32 MaxTriangles, bool bOverColors, FAssetBake& Out)
{
    McpHandlerUtils::NoteMeshSource(&Mesh); // loaded here, let go of again by TrimMeshSources
    FMeshDescription* Source = Mesh.GetMeshDescription(0);
    UE::Geometry::FDynamicMesh3 Work;
    if (Source)
    {
        Out.Stored = Source->Triangles().Num();
        FMeshDescriptionToDynamicMesh Reader;
        Reader.Convert(Source, Work);
    }
    if (Work.TriangleCount() == 0)
    {
        return FString::Printf(TEXT("%s has no source geometry to bake into."), *Mesh.GetPathName());
    }
    Out.TrianglesBefore = Work.TriangleCount();
    if (!bOverColors && IsPainted(Work))
    {
        return FString::Printf(TEXT("%s has vertex colours of its own, which the masks would replace: pass overwrite true if they may."), *Mesh.GetPathName());
    }
    // A file gives each side of a hard edge corners of its own: unwelded, that edge is two borders, and no rim.
    UE::Geometry::FMergeCoincidentMeshEdges Weld(&Work);
    Weld.Apply();
    const UE::Geometry::FAxisAlignedBox3d Bounds = Work.GetBounds();
    const double Fine = Finest > 0.0 ? Finest : (Bounds.Max - Bounds.Min).Length() / 40.0;
    FSettings Bends = Settings;
    Bends.Reach = Fine * 0.5;
    if (Finest >= 0.0)
    {
        SplitLong(Work, Fine * 4.0, MaxTriangles); // everywhere, to meet with what shades a face from outside it
        SplitToMasks(Work, Bends, Fine, MaxTriangles);
    }
    Out.Triangles = Work.TriangleCount();
    Out.Baked = Bake(Work, Bends);
    Out.Baked.Mean = MeanOverSurface(Work, Out.Baked.Colors);
    // The build encodes a colour as sRGB, which a material does not take back: decoded here, the stored byte is the mask times 255.
    TArray<FVector4f> Stored = Out.Baked.Colors;
    for (FVector4f& Color : Stored)
    {
        const FLinearColor Decoded(FLinearColor(Color.X, Color.Y, Color.Z, Color.W).ToFColor(false));
        Color = FVector4f(Decoded.R, Decoded.G, Decoded.B, Decoded.A);
    }
    Put(Work, Stored);

    // The converter numbers the material groups as they were and leaves them without the names that lead to the mesh's slots.
    TMap<int32, FName> Slots;
    {
        const FStaticMeshConstAttributes Was(*Source);
        const TPolygonGroupAttributesConstRef<FName> Names = Was.GetPolygonGroupMaterialSlotNames();
        for (const FPolygonGroupID Group : Source->PolygonGroups().GetElementIDs())
        {
            Slots.Add(Group.GetValue(), Names[Group]);
        }
    }
    FMeshDescription Fresh;
    FStaticMeshAttributes Attributes(Fresh);
    Attributes.Register();
    FDynamicMeshToMeshDescription Writer;
    Writer.Convert(&Work, Fresh);
    TPolygonGroupAttributesRef<FName> Names = Attributes.GetPolygonGroupMaterialSlotNames();
    for (const FPolygonGroupID Group : Fresh.PolygonGroups().GetElementIDs())
    {
        if (const FName* Slot = Slots.Find(Group.GetValue()))
        {
            Names[Group] = *Slot;
        }
    }
    Mesh.GetSourceModel(0).BuildSettings.bRecomputeTangents = true; // the new corners have none
    Out.Stored = Fresh.Triangles().Num();
    *Source = MoveTemp(Fresh);
    Mesh.CommitMeshDescription(0);
    return FString();
}
} // namespace McpMeshMasks
