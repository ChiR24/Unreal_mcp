// Copyright (c) 2025 EngineWire Contributors
// clean_import's fixes on a static mesh or texture, in place: the source geometry is edited through its mesh
// description (faces reoriented, scaled, moved to its pivot, box-mapped UVs), the build settings and collision set, and
// the mesh rebuilt once.
#include "Domains/AssetWorkflow/ImportCleanup/McpImportCleanup.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "CompGeom/ConvexHull3.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "UVMapSettings.h"

namespace McpImportCleanup {
namespace {
FBox BoundsOf(const FMeshDescription &Description) {
  FBox Box(ForceInit);
  for (const FVertexID Vertex : Description.Vertices().GetElementIDs()) {
    Box += FVector(Description.GetVertexPositions()[Vertex]);
  }
  return Box;
}

// One convex hull around the source points, of at most MaxHullVertices of them.
bool AddHull(UStaticMesh &Mesh, const FMeshDescription &Description) {
  TArray<FVector> Points;
  for (const FVertexID Vertex : Description.Vertices().GetElementIDs()) {
    Points.Add(FVector(Description.GetVertexPositions()[Vertex]));
  }
  const TArray<FVector> Hull = HullPoints(Points, MaxHullVertices);
  if (Hull.Num() == 0) {
    return false;
  }
  if (!Mesh.GetBodySetup()) {
    Mesh.CreateBodySetup();
  }
  UBodySetup *Body = Mesh.GetBodySetup();
  Body->Modify();
  FKConvexElem Convex;
  Convex.VertexData = Hull;
  Convex.UpdateElemBox();
  Body->AggGeom.ConvexElems.Add(Convex);
  Body->CollisionTraceFlag = CTF_UseDefault;
  Body->InvalidatePhysicsData();
  Body->CreatePhysicsMeshes();
  return true;
}
} // namespace

TArray<FVector> HullPoints(const TArray<FVector> &Points, int32 MaxVertices) {
  UE::Geometry::TConvexHull3<double> Hull;
  if (!Hull.Solve(TArrayView<const FVector>(Points))) {
    return {};
  }
  TArray<int32> Used;
  for (const UE::Geometry::FIndex3i &Triangle : Hull.GetTriangles()) {
    Used.AddUnique(Triangle.A);
    Used.AddUnique(Triangle.B);
    Used.AddUnique(Triangle.C);
  }
  TArray<FVector> Out;
  if (Used.Num() <= MaxVertices) {
    for (const int32 Index : Used) {
      Out.Add(Points[Index]);
    }
    return Out;
  }
  // The farthest hull point along each of MaxVertices directions spread evenly over the sphere (a Fibonacci lattice):
  // the hull of those keeps the mesh's extent in every direction to within the spacing of the directions.
  TArray<int32> Kept;
  for (int32 Each = 0; Each < MaxVertices; ++Each) {
    const double Z = 1.0 - (2.0 * Each + 1.0) / MaxVertices;
    const double Around = Each * PI * (3.0 - FMath::Sqrt(5.0));
    const double Ring = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
    const FVector Direction(Ring * FMath::Cos(Around), Ring * FMath::Sin(Around), Z);
    int32 Best = Used[0];
    for (const int32 Index : Used) {
      Best = FVector::DotProduct(Points[Index], Direction) > FVector::DotProduct(Points[Best], Direction) ? Index : Best;
    }
    Kept.AddUnique(Best);
  }
  for (const int32 Index : Kept) {
    Out.Add(Points[Index]);
  }
  return Out;
}

// Reverses the faces Orient picks. A corner only reversed faces use has its normal and tangent turned round with them;
// one that reversed and kept faces share has them cleared, so the build computes them again (it fills in any that are
// missing) from the faces as they now face, and every other corner keeps what was authored.
int32 Reorient(FMeshDescription &Description) {
  TArray<FVector3f> Positions;
  Positions.SetNumZeroed(Description.Vertices().GetArraySize());
  for (const FVertexID Vertex : Description.Vertices().GetElementIDs()) {
    Positions[Vertex.GetValue()] = Description.GetVertexPositions()[Vertex];
  }
  TArray<FTriangleID> Triangles;
  TArray<int32> Corners;
  for (const FTriangleID Triangle : Description.Triangles().GetElementIDs()) {
    Triangles.Add(Triangle);
    for (const FVertexID Corner : Description.GetTriangleVertices(Triangle)) {
      Corners.Add(Corner.GetValue());
    }
  }
  const TArray<bool> Flip = Orient(Positions, Corners);
  TMap<FVertexInstanceID, TPair<int32, int32>> Uses; // flipped faces, all faces
  for (int32 Each = 0; Each < Triangles.Num(); ++Each) {
    for (const FVertexInstanceID Instance : Description.GetTriangleVertexInstances(Triangles[Each])) {
      TPair<int32, int32> &Use = Uses.FindOrAdd(Instance, {0, 0});
      Use.Key += Flip[Each] ? 1 : 0;
      ++Use.Value;
    }
  }
  int32 Reversed = 0;
  for (int32 Each = 0; Each < Triangles.Num(); ++Each) {
    if (Flip[Each]) {
      Description.ReverseTriangleFacing(Triangles[Each]);
      ++Reversed;
    }
  }
  FStaticMeshAttributes Attributes(Description);
  TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
  TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
  for (const TPair<FVertexInstanceID, TPair<int32, int32>> &Use : Uses) {
    if (Use.Value.Key > 0 && Use.Value.Key == Use.Value.Value) {
      Normals[Use.Key] *= -1.0f;
      Tangents[Use.Key] *= -1.0f;
    } else if (Use.Value.Key > 0) {
      Normals[Use.Key] = FVector3f::ZeroVector;
      Tangents[Use.Key] = FVector3f::ZeroVector;
    }
  }
  return Reversed;
}

TArray<FString> FixMesh(UStaticMesh *Mesh, const TSet<FString> &Rules, const FSpec &Spec, TArray<FString> &Changes) {
  TArray<FString> Fixed;
  McpHandlerUtils::NoteMeshSource(Mesh);
  FMeshDescription *Description = Mesh->GetMeshDescription(0);
  if (!Description) {
    return Fixed;
  }
  Mesh->Modify();
  bool bGeometry = false;
  if (Rules.Contains(TEXT("orientation"))) {
    const int32 Reversed = Reorient(*Description);
    Changes.Add(FString::Printf(TEXT("reversed %d faces"), Reversed));
    Fixed.Add(TEXT("orientation"));
    bGeometry = true;
  }
  // Scale, then move the pivot to the bottom centre; simple collision already there moves with the mesh.
  FBox Box = BoundsOf(*Description);
  const double Scale = Rules.Contains(TEXT("units")) ? UnitScale(Box.GetSize().GetMax(), Spec) : 1.0;
  FVector Offset = FVector::ZeroVector;
  if (Scale > 0.0 && Scale != 1.0) {
    Box = FBox(Box.Min * Scale, Box.Max * Scale);
    Changes.Add(FString::Printf(TEXT("scaled x%g"), Scale));
    Fixed.Add(TEXT("units"));
  }
  if (Rules.Contains(TEXT("pivot"))) {
    Offset = -FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z);
    Changes.Add(FString::Printf(TEXT("pivot moved to the bottom centre (%s)"), *(-Offset).ToCompactString()));
    Fixed.Add(TEXT("pivot"));
  }
  const double Applied = Scale > 0.0 ? Scale : 1.0;
  if (Applied != 1.0 || !Offset.IsZero()) {
    // The scale is uniform, so normals and tangents only turn with the mesh: the plain transform (every engine has
    // it) gives what the normal-correcting one (the inverse transpose, which UE 5.0 lacks) would.
    FStaticMeshOperations::ApplyTransform(*Description, FTransform(FQuat::Identity, Offset, FVector(Applied)));
    if (UBodySetup *Body = Mesh->GetBodySetup()) {
      Body->Modify();
      for (FKConvexElem &Convex : Body->AggGeom.ConvexElems) {
        for (FVector &Point : Convex.VertexData) {
          Point = Point * Applied + Offset;
        }
        Convex.UpdateElemBox();
      }
      for (FKBoxElem &Each : Body->AggGeom.BoxElems) {
        Each.Center = Each.Center * Applied + Offset;
        Each.X *= Applied, Each.Y *= Applied, Each.Z *= Applied;
      }
      for (FKSphereElem &Each : Body->AggGeom.SphereElems) {
        Each.Center = Each.Center * Applied + Offset;
        Each.Radius *= Applied;
      }
      for (FKSphylElem &Each : Body->AggGeom.SphylElems) {
        Each.Center = Each.Center * Applied + Offset;
        Each.Radius *= Applied, Each.Length *= Applied;
      }
      Body->InvalidatePhysicsData();
    }
    bGeometry = true;
  }
  FStaticMeshAttributes Attributes(*Description);
  if (Rules.Contains(TEXT("uvs")) && Attributes.GetVertexInstanceUVs().GetNumChannels() == 0) {
    FStaticMeshOperations::AddUVChannel(*Description);
    const FBox Now = BoundsOf(*Description);
    const FUVMapParameters Params(Now.GetCenter(), FQuat::Identity, Now.GetSize().ComponentMax(FVector(1.0)), FVector::OneVector, FVector2D(1.0));
    TMap<FVertexInstanceID, FVector2D> Coords;
    FStaticMeshOperations::GenerateBoxUV(*Description, Params, Coords);
    TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
    for (const TPair<FVertexInstanceID, FVector2D> &Coord : Coords) {
      UVs.Set(Coord.Key, 0, FVector2f(Coord.Value));
    }
    Changes.Add(TEXT("box-mapped UVs in channel 0"));
    Fixed.Add(TEXT("uvs"));
    bGeometry = true;
  }
  if (bGeometry) {
    Mesh->CommitMeshDescription(0);
  }
  FMeshBuildSettings &Build = Mesh->GetSourceModel(0).BuildSettings;
  if (Rules.Contains(TEXT("degenerate"))) {
    Build.bRemoveDegenerates = true;
    Changes.Add(TEXT("degenerate faces removed by the build"));
    Fixed.Add(TEXT("degenerate"));
  }
  if (Rules.Contains(TEXT("lightmap"))) {
    const int32 Channels = FMath::Max(1, FStaticMeshAttributes(*Description).GetVertexInstanceUVs().GetNumChannels());
    Build.bGenerateLightmapUVs = true;
    Build.SrcLightmapIndex = 0;
    Build.DstLightmapIndex = Channels;
    Mesh->SetLightMapCoordinateIndex(Channels);
    Changes.Add(FString::Printf(TEXT("lightmap UVs generated into channel %d"), Channels));
    Fixed.Add(TEXT("lightmap"));
  }
  if (Rules.Contains(TEXT("nanite"))) {
    MCP_STATIC_MESH_NANITE_SETTINGS(Mesh).bEnabled = true;
    Changes.Add(TEXT("Nanite on"));
    Fixed.Add(TEXT("nanite"));
  }
  if (Rules.Contains(TEXT("collision")) && AddHull(*Mesh, *Description)) {
    Changes.Add(TEXT("a convex hull for simple collision"));
    Fixed.Add(TEXT("collision"));
  }
  Mesh->PostEditChange(); // rebuilds the render data from the committed source
  if (UBodySetup *Body = Mesh->GetBodySetup()) {
    Body->CreatePhysicsMeshes();
  }
  Mesh->CreateNavCollision(true);
  Mesh->MarkPackageDirty();
  return Fixed;
}

TArray<FString> FixTexture(UTexture2D *Texture, const TSet<FString> &Rules, const FSpec &Spec, TArray<FString> &Changes) {
  TArray<FString> Fixed;
  Texture->Modify();
  if (Rules.Contains(TEXT("texture_settings"))) {
    const ERole Role = RoleOf(Texture->GetName());
    Texture->SRGB = false;
    Texture->CompressionSettings = Role == ERole::Normal ? TC_Normalmap : TC_Masks;
    if (Role == ERole::Normal) {
      Texture->LODGroup = TEXTUREGROUP_WorldNormalMap;
    }
    Changes.Add(Role == ERole::Normal ? TEXT("compressed as a normal map, sRGB off") : TEXT("compressed as masks, sRGB off"));
    Fixed.Add(TEXT("texture_settings"));
  }
  const int32 Largest = FMath::Max(Texture->Source.GetSizeX(), Texture->Source.GetSizeY());
  if (Rules.Contains(TEXT("texture_size")) && Largest > Spec.MaxTextureSize) {
    Texture->MaxTextureSize = Spec.MaxTextureSize;
    Changes.Add(FString::Printf(TEXT("capped at %d"), Spec.MaxTextureSize));
    Fixed.Add(TEXT("texture_size"));
  }
  Texture->PostEditChange();
  Texture->MarkPackageDirty();
  return Fixed;
}
} // namespace McpImportCleanup
