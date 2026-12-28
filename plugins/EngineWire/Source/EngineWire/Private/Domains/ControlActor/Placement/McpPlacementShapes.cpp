// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPlacementShapes.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/ShapeComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "PhysicsEngine/BodySetup.h"

namespace McpPlacement {

double McpPenetrationDepth(const FBox &A, const FBox &B) {
  const FBox Shared = A.Overlap(B);
  if (!Shared.IsValid) {
    return 0.0;
  }
  const FVector Size = Shared.GetSize();
  return FMath::Min3(Size.X, Size.Y, Size.Z);
}

// A trigger or pickup volume overlaps what enters it and blocks nothing, so it
// cannot interpenetrate anything: a pawn standing in a trigger box read as
// intersecting the trigger's actor.
bool McpBlocksSolids(const UPrimitiveComponent *Comp) {
  for (const ECollisionChannel Channel : {ECC_WorldStatic, ECC_WorldDynamic, ECC_Pawn}) {
    if (Comp->GetCollisionResponseToChannel(Channel) == ECR_Block) {
      return true;
    }
  }
  return false;
}

// Collision switched on is not a body. A water mesh, a text render or a mesh
// converted with no collision has nothing in the physics scene to strike or
// stand on, so it cannot interpenetrate anything: a pawn standing in a water
// zone read "intersects WaterZone by 68 units" on every move. An instanced mesh
// keeps a body per instance instead, so it still counts.
bool McpHasBody(const UPrimitiveComponent *Comp) {
  if (Comp->IsA<UInstancedStaticMeshComponent>()) {
    return static_cast<const UInstancedStaticMeshComponent *>(Comp)->GetInstanceCount() > 0;
  }
  const FBodyInstance *Body = Comp->GetBodyInstance();
  return Body && Body->IsValidBodyInstance();
}

bool McpIsSolidBody(const UPrimitiveComponent *Comp) {
  return Comp->IsCollisionEnabled() && McpBlocksSolids(Comp) && McpHasBody(Comp);
}

namespace {

// A body with one body setup is checked shape to shape: a static mesh, a dynamic or procedural mesh, a box, sphere or
// capsule component (a character's capsule against a mesh read "intersects by" the boxes' overlap: every pawn standing
// inside a kerb ring round a square was "in" the kerb). Instanced and skeletal bodies need other paths.
const UBodySetup *McpMeshBodySetup(const UPrimitiveComponent *Comp) {
  if (Comp->IsA<UInstancedStaticMeshComponent>() || Comp->IsA<USkinnedMeshComponent>() || !Comp->GetBodyInstance() ||
      !Comp->GetBodyInstance()->IsValidBodyInstance()) {
    return nullptr;
  }
  const UStaticMeshComponent *Mesh = Cast<UStaticMeshComponent>(Comp);
  return Mesh ? (Mesh->GetStaticMesh() ? Mesh->GetStaticMesh()->GetBodySetup() : nullptr)
              : const_cast<UPrimitiveComponent *>(Comp)->GetBodySetup();
}

// The engine queries with a body's convex shapes only, and a complex-as-simple
// mesh has none: its triangles stand in for them.
bool McpCanQuery(const UPrimitiveComponent *Comp) {
  const UBodySetup *Setup = McpMeshBodySetup(Comp);
  return Setup && Setup->GetCollisionTraceFlag() != CTF_UseComplexAsSimple && Setup->AggGeom.GetElementCount() > 0;
}

// What a query can strike: convex shapes, or a complex-as-simple mesh's
// triangles, which the engine marks simple too. Store packs and baked meshes are
// mostly the latter, and asking for convex shapes on BOTH sides left every pair
// with one of them to the boxes: a lamp post between parked cars read as
// intersecting four of them, a queue barrier under an entrance canopy as
// intersecting the building.
bool McpCanBeStruck(const UPrimitiveComponent *Comp) {
  const UBodySetup *Setup = McpMeshBodySetup(Comp);
  return Setup && (Setup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple || Setup->AggGeom.GetElementCount() > 0);
}

// The mesh's own box, turned and scaled with it: centred on the mesh bounds' origin, which a corner-pivoted kit piece
// keeps off its pivot. It holds every triangle, so what it misses the mesh misses too.
void McpMeshBox(const UStaticMesh &Mesh, const FTransform &Xf, FCollisionShape &OutShape, FVector &OutCenter, FQuat &OutRotation) {
  const FBoxSphereBounds Local = Mesh.GetBounds();
  OutShape = FCollisionShape::MakeBox(Local.BoxExtent * Xf.GetScale3D().GetAbs());
  OutCenter = Xf.TransformPosition(Local.Origin);
  OutRotation = Xf.GetRotation();
}

// When that box strikes nothing of Struck, the mesh does not either. Two triangle meshes cannot be tested against each
// other any other way. A spline mesh has no such box: its mesh is bent along a curve, away from its transform.
bool McpBoxApartFrom(const UPrimitiveComponent *BoxOf, const UPrimitiveComponent *Struck) {
  const UStaticMeshComponent *Mesh = Cast<UStaticMeshComponent>(BoxOf);
  if (!Mesh || !Mesh->GetStaticMesh() || Mesh->IsA<USplineMeshComponent>() || !McpCanBeStruck(Struck)) {
    return false;
  }
  FCollisionShape Box;
  FVector Center;
  FQuat Rotation;
  McpMeshBox(*Mesh->GetStaticMesh(), Mesh->GetComponentTransform(), Box, Center, Rotation);
  return !Struck->GetBodyInstance()->OverlapTest(Center, Rotation, Box);
}

// What a component is measured with: a box, sphere or capsule component's own shape, else a plain static mesh's box.
// Instanced, spline (bent), skeletal and other bodies have no single shape here.
bool McpQueryShape(const UPrimitiveComponent *Comp, FCollisionShape &OutShape, FVector &OutCenter, FQuat &OutRotation) {
  if (Comp->IsA<UShapeComponent>()) {
    OutShape = Comp->GetCollisionShape();
    OutCenter = Comp->GetComponentLocation();
    OutRotation = Comp->GetComponentQuat();
    return true;
  }
  const UStaticMeshComponent *Mesh = Cast<UStaticMeshComponent>(Comp);
  if (!Mesh || Mesh->IsA<UInstancedStaticMeshComponent>() || Mesh->IsA<USplineMeshComponent>() || !Mesh->GetStaticMesh()) {
    return false;
  }
  McpMeshBox(*Mesh->GetStaticMesh(), Mesh->GetComponentTransform(), OutShape, OutCenter, OutRotation);
  return true;
}

// How far ShapeOf, moved by Offset, must move to leave Struck's body (zero when apart). False when it cannot be asked.
bool McpShapePush(const UPrimitiveComponent *ShapeOf, UPrimitiveComponent *Struck, const FVector &Offset, FVector &OutPush,
                  int32 &InOutCalls) {
  FCollisionShape Shape;
  FVector Center;
  FQuat Rotation;
  const bool bStruckQueryable = Struck->IsA<UShapeComponent>() ? McpHasBody(Struck) : McpCanBeStruck(Struck);
  if (!bStruckQueryable || !McpQueryShape(ShapeOf, Shape, Center, Rotation)) {
    return false;
  }
  ++InOutCalls;
  FMTDResult Mtd;
  OutPush = Struck->ComputePenetration(Mtd, Shape, Center + Offset, Rotation) ? FVector(Mtd.Direction) * Mtd.Distance
                                                                              : FVector::ZeroVector;
  return true;
}

// Whether One touches no instance of Many, which has a body for each: by its convex shapes, or by its mesh's box where it has none.
// Judged by the box round them all, a tent beside far tiles of land and a car among scattered stones "intersected" them.
bool McpApartFromInstances(UPrimitiveComponent *One, UInstancedStaticMeshComponent *Many, const FCollisionQueryParams &Params) {
#if MCP_HAS_INSTANCED_MESH_OVERLAP
  FCollisionShape Shape;
  FVector Center;
  FQuat Rotation;
  // Two instanced parts the engine does not compare: the box of each instance of one then. More than so many pairs take seconds.
  if (const UInstancedStaticMeshComponent *Others = Cast<UInstancedStaticMeshComponent>(One)) {
    const int32 Count = Others->GetInstanceCount();
    if (!Others->GetStaticMesh() || int64(Count) * Many->GetInstanceCount() > 200000) return false;
    FTransform Xf;
    for (int32 At = 0; At < Count; ++At) {
      if (!Others->GetInstanceTransform(At, Xf, true)) continue;
      McpMeshBox(*Others->GetStaticMesh(), Xf, Shape, Center, Rotation);
      if (Many->OverlapComponent(Center, Rotation, Shape)) return false;
    }
    return true;
  }
  if (McpCanQuery(One)) return !Many->ComponentOverlapComponent(One, One->GetComponentLocation(), One->GetComponentQuat(), Params);
  return McpQueryShape(One, Shape, Center, Rotation) && !Many->OverlapComponent(Center, Rotation, Shape);
#else
  return false;
#endif
}

// ponytail: a triangle mesh is a surface, so a part wholly inside its solid,
// touching no triangle, reads apart; add an inside test if buried parts matter.
bool McpPairApart(UPrimitiveComponent *A, UPrimitiveComponent *B, const FCollisionQueryParams &Params) {
  if (UInstancedStaticMeshComponent *Many = Cast<UInstancedStaticMeshComponent>(B)) return McpApartFromInstances(A, Many, Params);
  if (UInstancedStaticMeshComponent *Many = Cast<UInstancedStaticMeshComponent>(A)) return McpApartFromInstances(B, Many, Params);
  if (McpCanQuery(A) && McpCanBeStruck(B)) {
    return !B->ComponentOverlapComponent(A, A->GetComponentLocation(), A->GetComponentQuat(), Params);
  }
  if (McpCanQuery(B) && McpCanBeStruck(A)) {
    return !A->ComponentOverlapComponent(B, B->GetComponentLocation(), B->GetComponentQuat(), Params);
  }
  return McpBoxApartFrom(A, B) || McpBoxApartFrom(B, A);
}

// The solid bodies an actor is judged by: those it stands by (IsStandingPart), else its hidden ones, which collide for a
// mesh drawn without collision. A hidden wall beside a drawn body is no part of what a viewer sees run into another.
TArray<UPrimitiveComponent *> McpJudgedBodies(AActor *Actor) {
  TArray<UPrimitiveComponent *> Standing, Hidden;
  TInlineComponentArray<UPrimitiveComponent *> Parts(Actor);
  for (UPrimitiveComponent *Part : Parts) {
    if (McpIsSolidBody(Part)) {
      (IsStandingPart(Part) ? Standing : Hidden).Add(Part);
    }
  }
  return Standing.Num() > 0 ? Standing : Hidden;
}

// The box of each instance of an actor that is nothing but instanced parts; false for any other, and for one of very many.
bool McpInstanceBoxes(AActor *Actor, TArray<FBox> &Out) {
  for (UPrimitiveComponent *Part : McpJudgedBodies(Actor)) {
    const UInstancedStaticMeshComponent *Many = Cast<UInstancedStaticMeshComponent>(Part);
    if (!Many || !Many->GetStaticMesh() || Out.Num() + Many->GetInstanceCount() > 20000) return false;
    const FBox Local = Many->GetStaticMesh()->GetBoundingBox();
    FTransform Xf;
    for (int32 At = 0; At < Many->GetInstanceCount(); ++At) {
      if (Many->GetInstanceTransform(At, Xf, true)) Out.Add(Local.TransformBy(Xf));
    }
  }
  return Out.Num() > 0;
}

} // namespace

// Boxes only say where an actor could be. A cone's box is mostly air, so a blimp
// flying past a mountain peak read "intersects by 340 units". Apart only when
// every colliding component pair was checked on its real shapes and none touch;
// a pair that cannot be checked keeps the box verdict.
bool McpShapesApart(AActor *Actor, AActor *Other) {
  const TArray<UPrimitiveComponent *> Mine = McpJudgedBodies(Actor), Theirs = McpJudgedBodies(Other);
  const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpPlacementShapes), false);
  for (UPrimitiveComponent *A : Mine) {
    for (UPrimitiveComponent *B : Theirs) {
      if (!A->Bounds.GetBox().Intersect(B->Bounds.GetBox())) {
        continue;
      }
      if (!McpPairApart(A, B, Params)) {
        return false;
      }
    }
  }
  return true;
}

bool McpMeasurePush(AActor *Actor, AActor *Other, const FVector &Offset, FVector &OutPush, int32 &InOutCalls) {
  OutPush = FVector::ZeroVector;
  bool bMeasured = false;
  const TArray<UPrimitiveComponent *> Mine = McpJudgedBodies(Actor), Theirs = McpJudgedBodies(Other);
  for (UPrimitiveComponent *A : Mine) {
    for (UPrimitiveComponent *B : Theirs) {
      if (!A->Bounds.GetBox().ShiftBy(Offset).Intersect(B->Bounds.GetBox())) {
        continue;
      }
      // Each side's shape overstates it (a box holds a round rock with air to spare), so the shorter push is nearer the
      // truth, and a measured zero means apart. Back moves Other out of Actor, so Actor goes the other way.
      FVector Forward, Back;
      const bool bForward = McpShapePush(A, B, Offset, Forward, InOutCalls);
      const bool bBack = McpShapePush(B, A, -Offset, Back, InOutCalls);
      if (!bForward && !bBack) {
        continue;
      }
      bMeasured = true;
      const FVector Push = (!bBack || (bForward && Forward.SizeSquared() <= Back.SizeSquared())) ? Forward : -Back;
      OutPush = Push.SizeSquared() > OutPush.SizeSquared() ? Push : OutPush;
    }
  }
  return bMeasured;
}

// A room built as one mesh holds every prop inside its box, so the boxes overlap by the prop's own size, and its
// triangles strike a prop that only stands on its floor: a desk, a tool chest and a gas bottle each read "intersects
// the room by 21-66", and the room "intersects the chair by 76". Where one box holds the other, only what the shapes
// push each other by is a depth. The box round scattered instances is mostly air as well: the one deepest in says how deep.
double McpShellDepth(AActor *Actor, AActor *Other, const FBox &SelfBox, const FBox &OtherBox) {
  TArray<FBox> Each;
  const bool bOther = McpInstanceBoxes(Other, Each);
  if (bOther || (Each.Reset(), McpInstanceBoxes(Actor, Each))) {
    double Depth = 0.0;
    for (const FBox &Box : Each) Depth = FMath::Max(Depth, McpPenetrationDepth(Box, bOther ? SelfBox : OtherBox));
    return Depth;
  }
  FVector Push;
  int32 Calls = 0;
  if ((!OtherBox.IsInside(SelfBox) && !SelfBox.IsInside(OtherBox)) ||
      !McpMeasurePush(Actor, Other, FVector::ZeroVector, Push, Calls)) {
    return -1.0;
  }
  return Push.Size();
}

} // namespace McpPlacement
