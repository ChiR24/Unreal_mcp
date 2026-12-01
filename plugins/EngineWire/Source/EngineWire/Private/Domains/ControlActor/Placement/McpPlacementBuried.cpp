// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPlacementBuried.h"

#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ObjectKey.h"

namespace McpPlacement {
namespace {
// Samples per prop: the share is good to about a sixtieth (one sample in 0.5 +/- 2 sigma at 256).
constexpr int32 SampleCount = 256;
// A mesh this large (a whole forest of instances) is left to the collision checks.
constexpr int32 MaxTriangles = 2000000;
// Enclosed at 0.75: a closed outward surface reads about 1 inside, an open panel at most a half beside it.
constexpr double EnclosedWinding = 0.75;
constexpr int32 MaxCached = 512;

struct FMeasured {
  uint32 Signature = 0;
  bool bHasMesh = false;
  FMcpContainment Tree;
  TArray<FVector3d> Samples;
  FBox Box = FBox(ForceInit);
};

/** What the measure depends on: where each drawn part stands, what it draws, and its size. */
uint32 PartsSignature(AActor *Actor) {
  uint32 Hash = GetTypeHash(Actor->GetActorTransform().ToMatrixWithScale().ComputeHash());
  TInlineComponentArray<UPrimitiveComponent *> Parts(Actor);
  for (UPrimitiveComponent *Part : Parts) {
    if (!Part) continue;
    Hash = HashCombine(Hash, GetTypeHash(Part->GetComponentTransform().ToMatrixWithScale().ComputeHash()));
    Hash = HashCombine(Hash, GetTypeHash(Part->Bounds.Origin));
    Hash = HashCombine(Hash, GetTypeHash(Part->Bounds.BoxExtent));
    if (const UInstancedStaticMeshComponent *Instanced = Cast<UInstancedStaticMeshComponent>(Part)) {
      Hash = HashCombine(Hash, GetTypeHash(Instanced->GetInstanceCount()));
    }
    Hash = HashCombine(Hash, GetTypeHash(Part->GetClass()->GetFName()));
  }
  return Hash;
}

/** The actor's tree and samples, built once and kept until its parts change (game thread only). */
const FMeasured *Measure(AActor *Actor) {
  static TMap<TObjectKey<AActor>, TSharedPtr<FMeasured>> Cache;
  const uint32 Signature = PartsSignature(Actor);
  if (const TSharedPtr<FMeasured> *Found = Cache.Find(Actor)) {
    if ((*Found)->Signature == Signature) return Found->Get();
  }
  if (Cache.Num() >= MaxCached) {
    for (auto It = Cache.CreateIterator(); It; ++It) {
      if (!It->Key.ResolveObjectPtr()) It.RemoveCurrent();
    }
    if (Cache.Num() >= MaxCached) Cache.Reset();
  }
  TSharedPtr<FMeasured> Entry = MakeShared<FMeasured>();
  Entry->Signature = Signature;
  McpSpatial::FMesh Mesh;
  TArray<UMaterialInterface *> Materials;
  FString Error;
  if (McpSpatialMeshes::ReadActor(Actor, Mesh, Materials, Error) && Mesh.NumTriangles() <= MaxTriangles) {
    Entry->bHasMesh = Entry->Tree.Build(Mesh);
    Entry->Samples = McpSampleSurface(Mesh, SampleCount);
    for (const FVector3d &P : Mesh.Positions) Entry->Box += FVector(P);
  }
  Cache.Add(Actor, Entry);
  return Entry.Get();
}
} // namespace

double McpBuriedShare(AActor *Actor, AActor *Other, const FBox &SelfBox, const FBox &OtherBox) {
  if (!Actor || !Other) return -1.0;
  const FBox Common = SelfBox.Overlap(OtherBox);
  const double SelfVolume = SelfBox.GetVolume();
  if (!Common.IsValid || !(SelfVolume > 0.0) || Common.GetVolume() < 0.25 * SelfVolume) return 0.0;
  const FMeasured *Self = Measure(Actor);
  const FMeasured *Holder = Measure(Other);
  if (!Self->bHasMesh || !Holder->bHasMesh || Self->Samples.Num() == 0) return -1.0;
  if (!Self->Box.Intersect(Holder->Box)) return 0.0;
  TArray<double> W;
  W.SetNumZeroed(Self->Samples.Num());
  Holder->Tree.WindingTree().QueryMany(Self->Samples, W);
  int32 Enclosed = 0;
  for (double V : W) Enclosed += V >= EnclosedWinding ? 1 : 0;
  return static_cast<double>(Enclosed) / Self->Samples.Num();
}
} // namespace McpPlacement

#else

namespace McpPlacement {
double McpBuriedShare(AActor *, AActor *, const FBox &, const FBox &) { return -1.0; }
} // namespace McpPlacement

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
