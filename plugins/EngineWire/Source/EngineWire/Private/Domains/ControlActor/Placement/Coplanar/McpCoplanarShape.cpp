// Copyright (c) 2025 EngineWire Contributors
//
// The faces a coplanar check compares: the flat regions of what a mesh draws. The check first read only the six sides
// of a mesh's bounding box, kept where the mesh's own triangles filled them, so a ramp's slope, a roof, the floor of a
// room shell (inside its box) and the top of a step were never compared, and two pieces z-fought there unreported.
// A region is any set of triangles in one plane facing one way (McpPlanar), and two regions are compared on their
// triangles, so a patch is reported only where both really draw.

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"

#include "Components/SplineMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

namespace McpCoplanar
{
namespace
{
constexpr double ShapeSamePlane = 0.01;   // within one mesh, corners this close to a plane are on it
constexpr double ShapeMinRegion = 1.0;    // cm2: a smaller flat region cannot show a patch over 1 x 1
constexpr int32 ShapeMaxRegions = 256;    // per mesh, the largest; a curved mesh is one region per triangle

// LOD 0's drawn triangles in mesh space, three corners each, in the order Unreal draws them. Render data kept without
// a CPU copy cannot be read, and that mesh has no faces.
TArray<FVector3f> ReadTriangles(const UStaticMesh* Mesh)
{
    TArray<FVector3f> Corners;
    const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
    if (!RenderData || RenderData->LODResources.Num() == 0)
    {
        return Corners;
    }
    const FStaticMeshLODResources& Lod = RenderData->LODResources[0];
    const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
    const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
    if (!Positions.GetVertexData() || Indices.Num() < 3)
    {
        return Corners;
    }
    Corners.Reserve(Indices.Num());
    for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
    {
        for (int32 K = 0; K < 3; ++K)
        {
            Corners.Add(Positions.VertexPosition(Indices[Index + K]));
        }
    }
    return Corners;
}

// One region in the world: World holds its corners there, Normal the way its front faces.
void AddFace(const FVector& Normal, const TArray<FVector>& World, FMcpCoplanarPiece& Piece)
{
    // Any axis in the plane serves; the one least along the normal is the steadiest.
    const FVector Abs = Normal.GetAbs();
    const FVector Ref = Abs.X <= Abs.Y && Abs.X <= Abs.Z ? FVector::XAxisVector : Abs.Y <= Abs.Z ? FVector::YAxisVector : FVector::ZAxisVector;
    const FVector U = (Ref - Normal * FVector::DotProduct(Normal, Ref)).GetSafeNormal();
    const FVector V = FVector::CrossProduct(Normal, U);
    FBox2D Box(ForceInit);
    double Offset = 0.0;
    for (const FVector& P : World)
    {
        Box += FVector2D(FVector::DotProduct(P, U), FVector::DotProduct(P, V));
        Offset += FVector::DotProduct(P, Normal);
    }
    const FVector2D Mid = Box.GetCenter();
    FMcpCoplanarFace& Face = Piece.Faces.AddDefaulted_GetRef();
    Face.Normal = Normal;
    Face.U = U;
    Face.V = V;
    Face.Center = U * Mid.X + V * Mid.Y + Normal * (Offset / World.Num());
    Face.HalfU = 0.5 * Box.GetSize().X;
    Face.HalfV = 0.5 * Box.GetSize().Y;
    Face.Corners.Reserve(World.Num());
    for (const FVector& P : World)
    {
        Face.Corners.Add(FVector2D(FVector::DotProduct(P, U), FVector::DotProduct(P, V)) - Mid);
    }
    for (int32 Index = 0; Index + 2 < Face.Corners.Num(); Index += 3)
    {
        Face.Area += 0.5 * FMath::Abs(FVector2D::CrossProduct(Face.Corners[Index + 1] - Face.Corners[Index],
                                                              Face.Corners[Index + 2] - Face.Corners[Index]));
    }
}
} // namespace

const TArray<McpPlanar::FRegion>& MeshRegions(const UStaticMesh* Mesh, FMcpRegionCache& Cache, int64 MaxKept)
{
    if (const TArray<McpPlanar::FRegion>* Known = Cache.Find(Mesh))
    {
        return *Known;
    }
    // Kept from call to call under the key of the built mesh, which changes with its triangles: grouping half a million of
    // them takes a good part of a second, and every move of an actor made of dense meshes asked again. A mesh built without a key is read at each call.
    // Past MaxKept all are dropped together, once a call (the null entry of its cache says that it did): from there the call keeps
    // what it reads itself. Dropped each time, two meshes a level draws in turn were read again for every component.
    static TMap<FString, TArray<McpPlanar::FRegion>> Kept;
    static int64 KeptCorners = 0;
    static const FString NoKey;
    const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
    const FString& Key = RenderData ? RenderData->DerivedDataKey : NoKey;
    if (const TArray<McpPlanar::FRegion>* Known = Key.IsEmpty() ? nullptr : Kept.Find(Key))
    {
        return *Known;
    }
    const double Size = Mesh ? Mesh->GetBoundingBox().GetSize().GetMax() : 0.0;
    const TArray<FVector3f> Drawn = ReadTriangles(Mesh);
    TArray<McpPlanar::FRegion> Regions = McpPlanar::GroupRegions(Drawn, FMath::Max(ShapeSamePlane, Size * 1e-5), ShapeMinRegion, ShapeMaxRegions);
    if (Key.IsEmpty() || Drawn.IsEmpty()) // nothing to read may only be not yet
    {
        return Cache.Add(Mesh, MoveTemp(Regions));
    }
    int64 Corners = 0;
    for (const McpPlanar::FRegion& Region : Regions)
    {
        Corners += Region.Corners.Num();
    }
    if (KeptCorners + Corners > MaxKept)
    {
        if (Cache.Contains(nullptr))
        {
            return Cache.Add(Mesh, MoveTemp(Regions));
        }
        Cache.Add(nullptr);
        Kept.Reset();
        KeptCorners = 0;
    }
    KeptCorners += Corners;
    return Kept.Add(Key, MoveTemp(Regions));
}

bool ReachesInto(const FBox& Face, const FBox& Box)
{
    const FVector Shared = Face.Max.ComponentMin(Box.Max) - Face.Min.ComponentMax(Box.Min);
    constexpr double Wide = 0.7 * McpCoplanarMinOverlap;
    return Shared.GetMin() >= 0.0 && int32(Shared.X > Wide) + int32(Shared.Y > Wide) + int32(Shared.Z > Wide) >= 2;
}

FBox RegionBox(const McpPlanar::FRegion& Region, const FTransform& Transform)
{
    const FVector Extent(Region.Box.GetExtent());
    const FVector Center = Transform.TransformPosition(FVector(Region.Box.GetCenter()));
    const FVector Half = Transform.TransformVector(FVector(Extent.X, 0.0, 0.0)).GetAbs() + Transform.TransformVector(FVector(0.0, Extent.Y, 0.0)).GetAbs() +
                         Transform.TransformVector(FVector(0.0, 0.0, Extent.Z)).GetAbs();
    return FBox(Center - Half, Center + Half);
}

void AddRegionFaces(const TArray<McpPlanar::FRegion>& Regions, const FTransform& Transform, FMcpCoplanarPiece& Piece, const TArray<FBox>* Near)
{
    const FVector Scale = Transform.GetScale3D();
    if (FMath::Abs(Scale.X * Scale.Y * Scale.Z) < 1e-12)
    {
        return; // flattened to nothing along an axis: no face it draws has an area
    }
    for (const McpPlanar::FRegion& Region : Regions)
    {
        if (Near)
        {
            const FBox Box = RegionBox(Region, Transform);
            if (!Near->ContainsByPredicate([&Box](const FBox& Other) { return ReachesInto(Box, Other); }))
            {
                continue;
            }
        }
        // A normal goes through the inverse transpose: the rotation of the normal divided by the scale. A mirroring scale
        // turns it too, and Unreal flips the culling of a mirrored mesh, so the face drawn stays the one it points out of.
        const FVector Normal = Transform.GetRotation().RotateVector(FVector(Region.Normal) / Scale).GetSafeNormal();
        TArray<FVector> World;
        World.Reserve(Region.Corners.Num());
        for (const FVector3f& Corner : Region.Corners)
        {
            World.Add(Transform.TransformPosition(FVector(Corner)));
        }
        AddFace(Normal, World, Piece);
    }
}

// A spline mesh is drawn bent: each corner moves to the slice of the spline at its distance along the forward axis,
// as the spline mesh vertex factory places it. Bent, one flat region can become several, so they are found again.
void AddSplineFaces(const USplineMeshComponent* Spline, FMcpRegionCache& Cache, FMcpCoplanarPiece& Piece)
{
    const int32 Axis = int32(Spline->GetForwardAxis());
    const FTransform& ToWorld = Spline->GetComponentTransform();
    TArray<FVector3f> Bent;
    for (const McpPlanar::FRegion& Region : MeshRegions(Spline->GetStaticMesh(), Cache))
    {
        for (const FVector3f& Corner : Region.Corners)
        {
            FVector Local(Corner);
            const double Along = Local[Axis];
            Local[Axis] = 0.0;
            Bent.Add(FVector3f(ToWorld.TransformPosition(Spline->CalcSliceTransform(float(Along)).TransformPosition(Local))));
        }
    }
    const double Mirror = ToWorld.GetDeterminant() < 0.0 ? -1.0 : 1.0;
    for (McpPlanar::FRegion& Region : McpPlanar::GroupRegions(Bent, ShapeSamePlane, ShapeMinRegion, ShapeMaxRegions))
    {
        TArray<FVector> World;
        for (const FVector3f& Corner : Region.Corners)
        {
            World.Add(FVector(Corner));
        }
        // Grouped after the transform, a mirrored spline's winding reads reversed; its culling is flipped to match.
        AddFace(FVector(Region.Normal) * Mirror, World, Piece);
    }
}
} // namespace McpCoplanar
