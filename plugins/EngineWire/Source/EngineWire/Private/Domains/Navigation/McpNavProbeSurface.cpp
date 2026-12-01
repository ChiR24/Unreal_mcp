// Copyright (c) 2025 EngineWire Contributors
// A walkable surface for the probe world (McpNavProbe.h): ground read from a landscape or any terrain, as a transient
// static mesh (never saved, owned by no package on disk) whose render triangles are its collision, so Recast walks it
// as the level's nav mesh walks the ground it was read from.
#include "Domains/Navigation/McpNavProbe.h"

#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

namespace McpNavProbe {
int32 FProbe::AddSurface(const TArray<FVector> &Vertices, const TArray<int32> &Triangles) {
  if (Vertices.Num() < 3 || Triangles.Num() < 3 || Triangles.Num() % 3 != 0) {
    return INDEX_NONE;
  }
  FMeshDescription Desc;
  FStaticMeshAttributes Attributes(Desc);
  Attributes.Register();
  TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
  TArray<FVertexID> Ids;
  Ids.Reserve(Vertices.Num());
  for (const FVector &V : Vertices) {
    Ids.Add(Desc.CreateVertex());
    Positions[Ids.Last()] = FVector3f(V);
  }
  const FPolygonGroupID Group = Desc.CreatePolygonGroup();
  for (int32 T = 0; T + 2 < Triangles.Num(); T += 3) {
    if (!Ids.IsValidIndex(Triangles[T]) || !Ids.IsValidIndex(Triangles[T + 1]) || !Ids.IsValidIndex(Triangles[T + 2])) {
      return INDEX_NONE;
    }
    // Unreal's front faces wind the other way from the right-hand rule the caller gives them by.
    TArray<FVertexInstanceID> Corners;
    for (const int32 K : {0, 2, 1}) {
      Corners.Add(Desc.CreateVertexInstance(Ids[Triangles[T + K]]));
    }
    Desc.CreateTriangle(Group, Corners);
  }
  UStaticMesh *Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
  Mesh->GetStaticMaterials().Add(FStaticMaterial());
  Mesh->bAllowCPUAccess = true;
  UStaticMesh::FBuildMeshDescriptionsParams Params;
  Params.bMarkPackageDirty = false;
  Params.bBuildSimpleCollision = false;
  // Render data built straight from the description, with no source kept: the mesh is never saved or edited.
  Params.bCommitMeshDescription = false;
  Params.bFastBuild = true;
  if (!Mesh->BuildFromMeshDescriptions({&Desc}, Params)) {
    return INDEX_NONE;
  }
  Mesh->CreateBodySetup();
  UBodySetup *Body = Mesh->GetBodySetup();
  if (!Body) {
    return INDEX_NONE;
  }
  Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
  Body->InvalidatePhysicsData();
  Body->CreatePhysicsMeshes();
  return AddMesh(*Mesh, FTransform::Identity);
}
} // namespace McpNavProbe
