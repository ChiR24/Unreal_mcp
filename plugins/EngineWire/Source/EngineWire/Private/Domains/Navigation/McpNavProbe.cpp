// Copyright (c) 2025 EngineWire Contributors
// The probe world (McpNavProbe.h): an editor world kept for probes (McpNavProbeWorld.cpp), with a navigation system
// run as the editor runs it; the nav mesh's agent and cell set before its first full build, which
// UNavigationSystemV1::Build waits for.
#include "Domains/Navigation/McpNavProbe.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Navigation/McpNavPath.h"
#include "Domains/Navigation/McpNavPrivate.h"
#include "Domains/Navigation/McpNavProbeWorld.h"
#include "Domains/Volume/McpVolumeGeometry.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"
#include "PhysicsEngine/BodySetup.h"

namespace McpNavProbe {
namespace {
UStaticMesh *Cube() { return LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")); }

AStaticMeshActor *Spawn(UWorld &World, UStaticMesh &Mesh, const FTransform &Transform) {
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Params.ObjectFlags = RF_Transient;
  AStaticMeshActor *Actor = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Transform, Params);
  if (Actor) {
    Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    Actor->GetStaticMeshComponent()->SetStaticMesh(&Mesh);
    Actor->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
    Actor->SetActorTransform(Transform);
    FNavigationSystem::UpdateActorAndComponentData(*Actor);
  }
  return Actor;
}
// The plan area of Outline (a nav mesh polygon, convex) inside Box's plan rectangle: the polygon clipped by each of the
// rectangle's sides in turn (Sutherland-Hodgman), then the shoelace sum.
double AreaIn(const TArray<FVector> &Outline, const FBox &Box) {
  TArray<FVector2D> Poly;
  for (const FVector &V : Outline) Poly.Add(FVector2D(V.X, V.Y));
  for (int32 Side = 0; Side < 4 && Poly.Num() > 2; ++Side) {
    const int32 Axis = Side % 2;
    const bool bMin = Side < 2;
    const double Edge = bMin ? Box.Min[Axis] : Box.Max[Axis];
    const auto Inside = [Axis, bMin, Edge](const FVector2D &P) { return bMin ? P[Axis] >= Edge : P[Axis] <= Edge; };
    TArray<FVector2D> Kept;
    for (int32 I = 0; I < Poly.Num(); ++I) {
      const FVector2D A = Poly[I], B = Poly[(I + 1) % Poly.Num()];
      if (Inside(A)) Kept.Add(A);
      if (Inside(A) != Inside(B)) Kept.Add(A + (B - A) * ((Edge - A[Axis]) / (B[Axis] - A[Axis])));
    }
    Poly = MoveTemp(Kept);
  }
  double Twice = 0.0;
  for (int32 I = 0; Poly.Num() > 2 && I < Poly.Num(); ++I) Twice += FVector2D::CrossProduct(Poly[I], Poly[(I + 1) % Poly.Num()]);
  return 0.5 * FMath::Abs(Twice);
}
} // namespace

FAgent LevelAgent(UWorld *World) {
  FAgent Out;
  const ARecastNavMesh *Mesh = GetDefault<ARecastNavMesh>();
  if (World) {
    if (TActorIterator<ARecastNavMesh> It(World); It) {
      Mesh = *It;
    }
  }
  Out.Radius = Mesh->AgentRadius;
  Out.Height = Mesh->AgentHeight;
  Out.TileSize = Mesh->TileSizeUU;
  const McpNavigationHandlers::FNavMeshResolution Resolution = McpNavigationHandlers::McpNavMeshResolution(const_cast<ARecastNavMesh *>(Mesh));
  Out.CellSize = Resolution.CellSize;
  Out.CellHeight = Resolution.CellHeight;
  Out.StepHeight = Resolution.AgentMaxStepHeight;
  Out.MaxSlopeDeg = Mesh->AgentMaxSlope;
  // A level with no nav mesh of its own is built for the project's first supported agent.
  const UNavigationSystemV1 *Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
  if (Mesh->HasAnyFlags(RF_ClassDefaultObject) && Nav && Nav->GetSupportedAgents().Num() > 0 && Nav->GetSupportedAgents()[0].AgentRadius > 0) {
    Out.Radius = Nav->GetSupportedAgents()[0].AgentRadius;
    Out.Height = Nav->GetSupportedAgents()[0].AgentHeight;
  }
  return Out;
}

double PassableGap(const FAgent &Agent) {
  const double Cell = FMath::Max(1.0, Agent.CellSize);
  return Cell * (2.0 * FMath::CeilToDouble(Agent.Radius / Cell - 1e-6) + 2.0);
}

bool FProbe::Begin(const FBox &Bounds, const FAgent &InAgent, FString &OutWhy) {
  UStaticMesh *Box = Cube();
  if (!GEngine || !Box || !Bounds.IsValid) {
    OutWhy = TEXT("the probe world needs the engine's cube mesh and a bounds box");
    return false;
  }
  Agent = InAgent;
  Area = Bounds;
  World = OpenWorld();
  if (!World) {
    OutWhy = TEXT("the probe world was not created");
    return false;
  }
  FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::EditorMode, nullptr, true);
  UNavigationSystemV1 *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
  if (!Nav) {
    OutWhy = TEXT("the probe world has no navigation system (is the NavigationSystem module's config set?)");
    return false;
  }
  // Navigation run as the editor runs it starts locked until the level's assets have loaded (a ticker lifts it later);
  // this world loads none, so every lock is lifted now (Build ignores the editor's own no-auto-update lock).
  for (int32 Bit = 0; Bit < 8; ++Bit) {
    if (Nav->IsNavigationBuildingLocked(static_cast<uint8>(1 << Bit))) {
      Nav->RemoveNavigationBuildLock(static_cast<uint8>(1 << Bit), UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
    }
  }
  // The floor, 20 cm thick under Bounds, and the bounds volume a little larger.
  const FVector Size = Bounds.GetSize();
  Spawn(*World, *Box, FTransform(FQuat::Identity, FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z - 10), FVector(Size.X / 100, Size.Y / 100, 0.2)));
  FActorSpawnParameters Params;
  Params.ObjectFlags = RF_Transient;
  ANavMeshBoundsVolume *Volume = World->SpawnActor<ANavMeshBoundsVolume>(ANavMeshBoundsVolume::StaticClass(), FTransform(Bounds.GetCenter()), Params);
  // A tile wider on every side than the floor: the engine sizes the nav mesh's tile pool from these bounds, and a small
  // world straddling tile edges needs the tiles around it too. (A fixed pool of our own, set after the mesh was made,
  // had the build replace the mesh with a "Recreating dtNavMesh instance due mismatch" warning.)
  const double Margin = FMath::Max(50.0, Agent.TileSize);
  if (!Volume || !VolumeHelpers::CreateBoxBrushForVolume(Volume, Bounds.GetExtent() + FVector(Margin, Margin, 100))) {
    OutWhy = TEXT("the probe world's nav bounds were not made");
    return false;
  }
  Nav->OnNavigationBoundsUpdated(Volume);
  // The bounds update is only queued; one tick applies it, so the nav mesh Build makes is sized by these bounds from its
  // start (made before, its generator found no bounds and logged "Failed to create navmesh of size 0").
  Nav->Tick(0.f);
  return true;
}

FProbe::~FProbe() { CloseWorld(World); }

int32 FProbe::AddBox(const FVector &Center, const FVector &Half, double Yaw) {
  UStaticMesh *Box = Cube();
  AStaticMeshActor *Actor = World && Box ? Spawn(*World, *Box, FTransform(FRotator(0, Yaw, 0), Center, Half / 50.0)) : nullptr;
  if (!Actor) {
    return INDEX_NONE;
  }
  Offsets.Add(FVector::ZeroVector);
  return Solids.Add(Actor);
}

int32 FProbe::AddMesh(UStaticMesh &Mesh, const FTransform &Transform) {
  // A mesh with no collision of its own adds nothing to a nav mesh, so it stands as the box it draws.
  const UBodySetup *Body = Mesh.GetBodySetup();
  if (!Body || (Body->AggGeom.GetElementCount() == 0 && Body->CollisionTraceFlag != CTF_UseComplexAsSimple)) {
    const FBox Local = Mesh.GetBoundingBox();
    const int32 Index = AddBox(Transform.TransformPosition(Local.GetCenter()), Local.GetExtent() * Transform.GetScale3D().GetAbs(), Transform.Rotator().Yaw);
    if (Index != INDEX_NONE) {
      Offsets[Index] = Local.GetCenter() * Transform.GetScale3D();
    }
    return Index;
  }
  AStaticMeshActor *Actor = World ? Spawn(*World, Mesh, Transform) : nullptr;
  if (!Actor) {
    return INDEX_NONE;
  }
  Offsets.Add(FVector::ZeroVector);
  return Solids.Add(Actor);
}

int32 FProbe::AddActor(const AActor &Actor) {
  int32 First = INDEX_NONE;
  TArray<UStaticMeshComponent *> Meshes;
  Actor.GetComponents(Meshes);
  for (const UStaticMeshComponent *Component : Meshes) {
    if (Component->GetStaticMesh() && Component->IsCollisionEnabled() && Component->CanEverAffectNavigation()) {
      const int32 Index = AddMesh(*Component->GetStaticMesh(), Component->GetComponentTransform());
      First = First == INDEX_NONE ? Index : First;
    }
  }
  if (First == INDEX_NONE) {
    const double Yaw = Actor.GetActorRotation().Yaw;
    const FTransform Frame(FRotator(0, Yaw, 0), Actor.GetActorLocation());
    const FBox Local = McpPlacement::DrawnBoundsIn(Actor, Frame);
    if (Local.IsValid) {
      First = AddBox(Frame.TransformPosition(Local.GetCenter()), Local.GetExtent(), Yaw);
    }
  }
  return First;
}

void FProbe::Move(int32 Solid, const FTransform &Transform) {
  if (Solids.IsValidIndex(Solid) && Solids[Solid]) {
    const FVector Scale = Solids[Solid]->GetActorScale3D();
    Solids[Solid]->SetActorTransform(FTransform(Transform.GetRotation(), Transform.TransformPosition(Offsets[Solid]), Scale));
    FNavigationSystem::UpdateActorAndComponentData(*Solids[Solid]);
  }
}

bool FProbe::Build(FString &OutWhy) {
  UNavigationSystemV1 *Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
  if (!Nav || !Nav->IsThereAnywhereToBuildNavigation()) {
    OutWhy = TEXT("the probe world has nowhere to build navigation");
    return false;
  }
  const double Began = FPlatformTime::Seconds();
  // The nav mesh is made once (a world of no saved level gets none of its own), set for the agent on its cells, then built
  // in full; each full build makes its generator anew from these.
  if (!bTuned) {
    ARecastNavMesh *Mesh = Cast<ARecastNavMesh>(Nav->GetDefaultNavDataInstance(FNavigationSystem::Create));
    NavMesh = Mesh;
    if (!Mesh) {
      OutWhy = TEXT("the probe world made no Recast nav mesh");
      return false;
    }
    Mesh->AgentRadius = static_cast<float>(Agent.Radius);
    Mesh->AgentHeight = static_cast<float>(Agent.Height);
    Mesh->AgentMaxSlope = static_cast<float>(Agent.MaxSlopeDeg);
    McpNavigationHandlers::FNavMeshResolution Resolution = McpNavigationHandlers::McpNavMeshResolution(Mesh);
    Resolution.CellSize = static_cast<float>(Agent.CellSize);
    Resolution.CellHeight = static_cast<float>(Agent.CellHeight);
    Resolution.AgentMaxStepHeight = static_cast<float>(Agent.StepHeight);
    Mesh->TileSizeUU = static_cast<float>(Agent.TileSize);
    bTuned = true;
  }
  Nav->Build();
  BuildSeconds = FPlatformTime::Seconds() - Began;
  return true;
}

void FProbe::Layers(int32 &OutMost, int32 &OutTotal) const {
  int32 X0 = 0, Y0 = 0, X1 = 0, Y1 = 0;
  OutMost = OutTotal = 0;
  if (!NavMesh || !NavMesh->GetNavMeshTileXY(Area.Min, X0, Y0) || !NavMesh->GetNavMeshTileXY(Area.Max, X1, Y1)) return;
  for (int32 X = FMath::Min(X0, X1); X <= FMath::Max(X0, X1); ++X) {
    for (int32 Y = FMath::Min(Y0, Y1); Y <= FMath::Max(Y0, Y1); ++Y) {
      TArray<MCP_NAV_TILE_ID> Layers;
      NavMesh->GetNavMeshTilesAt(X, Y, Layers);
      OutMost = FMath::Max(OutMost, Layers.Num());
      OutTotal += Layers.Num();
    }
  }
}

FReach FProbe::Path(const FVector &From, const FVector &To, const FVector &Extent) const {
  FReach Out;
  McpNavigationHandlers::FMcpNavPath Path;
  FString Code, Message;
  if (!McpNavigationHandlers::FindNavPath(World, From, To, Extent, Path, Code, Message)) {
    Out.Reason = Message;
    return Out;
  }
  Out.Reason = Path.Reason;
  Out.bReached = Path.Reason == TEXT("ok");
  Out.End = Path.ToOnMesh;
  Out.Length = Path.Length;
  return Out;
}
TSet<uint64> FProbe::Reachable(const TArray<FVector> &Starts, const FVector &Extent) const {
  TSet<uint64> Out;
  for (const FVector &Start : Starts) {
    FNavLocation At;
    TArray<NavNodeRef> Polys;
    // The query walks portal to portal, so the distance only needs to exceed any walk in the probe world.
    if (NavMesh && NavMesh->ProjectPoint(Start, At, Extent) && NavMesh->GetPolysWithinPathingDistance(At.Location, 1.0e7, Polys)) {
      Out.Append(Polys);
    }
  }
  return Out;
}

bool FProbe::OnMesh(const FVector &Point, const FVector &Extent) const {
  FNavLocation At;
  return NavMesh && NavMesh->ProjectPoint(Point, At, Extent);
}

TArray<TArray<FVector>> FProbe::PolysIn(const FBox &Box, const TSet<uint64> &Polys) const {
  TArray<TArray<FVector>> Out;
  TArray<FNavPoly> Found;
  if (!NavMesh || !NavMesh->GetPolysInBox(Box, Found)) return Out;
  // The engine finds polygons by their bounds; a polygon wrapping a corner has bounds over floor it never covers.
  const double Cell = FMath::Max(1.0, Agent.CellSize);
  for (const FNavPoly &Poly : Found) {
    TArray<FVector> Verts;
    if (Polys.Contains(Poly.Ref) && NavMesh->GetPolyVerts(Poly.Ref, Verts) && AreaIn(Verts, Box) >= Cell * Cell) Out.Add(MoveTemp(Verts));
  }
  return Out;
}
bool FProbe::Over(const FVector &Point, const FVector &Extent, const TSet<uint64> &Polys) const {
  FNavLocation At;
  return NavMesh && NavMesh->ProjectPoint(Point, At, Extent) && Polys.Contains(At.NodeRef);
}
} // namespace McpNavProbe
