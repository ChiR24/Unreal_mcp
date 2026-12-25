// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPlacementBuried.h"

#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "StaticMeshResources.h"
#include "UObject/ObjectKey.h"

namespace McpPlacement {
namespace {
// Samples per prop: the share is good to about a sixtieth (one sample in 0.5 +/- 2 sigma at 256).
constexpr int32 SampleCount = 256;
// An actor that draws more (a whole forest of instances) is left to the collision checks.
constexpr int64 MaxTriangles = 500000;
// Triangles kept in trees from call to call, some 230 bytes each.
constexpr int64 MaxKept = 1000000;
// Enclosed at 0.75: a closed outward surface reads about 1 inside, an open panel at most a half beside it.
constexpr double EnclosedWinding = 0.75;

struct FMeasured {
  uint32 Signature = 0;
  bool bHasMesh = false;
  int64 Triangles = 0;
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
    Hash = HashCombine(Hash, uint32(IsDrawnPart(Part)));
    if (const UStaticMeshComponent *Static = Cast<UStaticMeshComponent>(Part)) {
      Hash = HashCombine(Hash, GetTypeHash(Static->GetStaticMesh()));
      const FStaticMeshRenderData *Drawn = Static->GetStaticMesh() ? Static->GetStaticMesh()->GetRenderData() : nullptr;
      Hash = HashCombine(Hash, Drawn ? GetTypeHash(Drawn->DerivedDataKey) : 0); // another after a build, whose address can be the same
    }
    if (const UInstancedStaticMeshComponent *Instanced = Cast<UInstancedStaticMeshComponent>(Part)) {
      Hash = HashCombine(Hash, GetTypeHash(Instanced->GetInstanceCount()));
    }
    Hash = HashCombine(Hash, GetTypeHash(Part->GetClass()->GetFName()));
  }
  return Hash;
}

// What Actor draws, in the world and counter-clockwise from outside, as the tree takes it. Drawn triangles are in memory
// as they are: read from the source, an actor of many dense parts took half a minute and gigabytes at every change of it.
// Counted first; false when there are none, or more than MaxTriangles.
bool ReadDrawn(AActor *Actor, McpSpatial::FMesh &Out) {
  struct FPiece {
    const FStaticMeshLODResources *Lod;
    FTransform ToWorld;
  };
  TArray<FPiece> Pieces;
  TArray<UDynamicMeshComponent *> Dynamics;
  int64 Triangles = 0;
  TInlineComponentArray<UPrimitiveComponent *> Parts(Actor);
  for (UPrimitiveComponent *Part : Parts) {
    // A spline mesh is drawn bent, away from its transform.
    if (!Part || !IsDrawnPart(Part) || Part->IsA<USplineMeshComponent>()) continue;
    if (UDynamicMeshComponent *Dynamic = Cast<UDynamicMeshComponent>(Part); Dynamic && Dynamic->GetDynamicMesh()) {
      Triangles += Dynamics.Add_GetRef(Dynamic)->GetDynamicMesh()->GetTriangleCount();
      continue;
    }
    const UStaticMeshComponent *Static = Cast<UStaticMeshComponent>(Part);
    const FStaticMeshRenderData *Drawn = Static && Static->GetStaticMesh() ? Static->GetStaticMesh()->GetRenderData() : nullptr;
    const FStaticMeshLODResources *Lod = Drawn && Drawn->LODResources.Num() > 0 ? &Drawn->LODResources[0] : nullptr;
    if (!Lod || !Lod->VertexBuffers.PositionVertexBuffer.GetVertexData()) continue;
    if (const UInstancedStaticMeshComponent *Instanced = Cast<UInstancedStaticMeshComponent>(Static)) {
      Triangles += int64(Lod->GetNumTriangles()) * Instanced->GetInstanceCount();
      FTransform ToWorld;
      for (int32 Index = 0; Triangles <= MaxTriangles && Index < Instanced->GetInstanceCount(); ++Index) {
        if (Instanced->GetInstanceTransform(Index, ToWorld, true)) Pieces.Add({Lod, ToWorld});
      }
    } else {
      Triangles += Lod->GetNumTriangles();
      Pieces.Add({Lod, Static->GetComponentTransform()});
    }
  }
  if (Triangles == 0 || Triangles > MaxTriangles) return false;
  for (const FPiece &Piece : Pieces) {
    const FPositionVertexBuffer &Points = Piece.Lod->VertexBuffers.PositionVertexBuffer;
    const FIndexArrayView Corners = Piece.Lod->IndexBuffer.GetArrayView();
    const int32 First = Out.Positions.Num();
    for (uint32 Index = 0; Index < Points.GetNumVertices(); ++Index) {
      Out.Positions.Add(Piece.ToWorld.TransformPosition(FVector(Points.VertexPosition(Index))));
    }
    const int32 Second = McpSpatialMeshes::Mirrors(Piece.ToWorld) ? 1 : 2; // Unreal draws them clockwise, a mirror turns that
    for (int32 Corner = 0; Corner + 2 < Corners.Num(); Corner += 3) {
      Out.Indices.Append({First + int32(Corners[Corner]), First + int32(Corners[Corner + Second]), First + int32(Corners[Corner + 3 - Second])});
    }
  }
  for (UDynamicMeshComponent *Dynamic : Dynamics) {
    Dynamic->GetDynamicMesh()->ProcessMesh([&](const UE::Geometry::FDynamicMesh3 &Mesh) {
      const McpSpatial::FMesh Piece = McpSpatialMeshes::FromDynamicMesh(Mesh, Dynamic->GetComponentTransform());
      const int32 First = Out.Positions.Num();
      Out.Positions.Append(Piece.Positions);
      for (const int32 Index : Piece.Indices) Out.Indices.Add(First + Index);
    });
  }
  return Out.NumTriangles() > 0;
}

/** The actor's tree and samples, kept until its parts change, Capacity triangles in all, or it is gone (game thread only). */
using FMeasureCache = TMap<TObjectKey<AActor>, TSharedPtr<FMeasured>>;
TSharedPtr<const FMeasured> Measure(AActor *Actor, FMeasureCache &Cache, int64 Capacity) {
  const uint32 Signature = PartsSignature(Actor);
  if (const TSharedPtr<FMeasured> *Found = Cache.Find(Actor)) {
    if ((*Found)->Signature == Signature) return *Found;
  }
  TSharedPtr<FMeasured> Entry = MakeShared<FMeasured>();
  Entry->Signature = Signature;
  if (McpSpatial::FMesh Mesh; ReadDrawn(Actor, Mesh)) {
    Entry->bHasMesh = Entry->Tree.Build(Mesh);
    Entry->Triangles = Mesh.NumTriangles();
    Entry->Samples = McpSampleSurface(Mesh, SampleCount);
    for (const FVector3d &P : Mesh.Positions) Entry->Box += FVector(P);
  }
  int64 Kept = 1 + Entry->Triangles; // one with no mesh counts too
  for (auto It = Cache.CreateIterator(); It; ++It) {
    if (It->Key == TObjectKey<AActor>(Actor) || !It->Key.ResolveObjectPtr()) It.RemoveCurrent();
    else Kept += 1 + It->Value->Triangles;
  }
  if (Kept > Capacity) Cache.Reset();
  Cache.Add(Actor, Entry);
  return Entry;
}
} // namespace

double McpBuriedShare(AActor *Actor, AActor *Other, const FBox &SelfBox, const FBox &OtherBox) {
  if (!Actor || !Other) return -1.0;
  const FBox Common = SelfBox.Overlap(OtherBox);
  const double SelfVolume = SelfBox.GetVolume();
  if (!Common.IsValid || !(SelfVolume > 0.0) || Common.GetVolume() < 0.25 * SelfVolume) return 0.0;
  static FMeasureCache Cache;
  const auto Self = Measure(Actor, Cache, MaxKept);
  const auto Holder = Measure(Other, Cache, MaxKept);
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

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreservePlacementLifetime, "EngineWire.Preservation.PlacementLifetime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreservePlacementLifetime::RunTest(const FString&)
{
    using namespace McpPlacement;
    FPreviewScene Preview;
    UWorld* World = Preview.GetWorld();
    AActor* A = World->SpawnActor<AActor>();
    AActor* B = World->SpawnActor<AActor>();
    if (!TestTrue(TEXT("preview actors"), A && B)) return false;
    FMeasureCache Cache;
    const auto First = Measure(A, Cache, 1);
    const auto Second = Measure(B, Cache, 1);
    TestTrue(TEXT("both measurements survive a one-entry cache"), First.IsValid() && Second.IsValid() && First.Get() != Second.Get() && Cache.Num() == 1);
    TestEqual(TEXT("first measurement still readable"), First->Signature, PartsSignature(A));
    return true;
}
#endif
