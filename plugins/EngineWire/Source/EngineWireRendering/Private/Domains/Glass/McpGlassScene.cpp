// Copyright (c) 2025 EngineWire Contributors
// The glass in the level: its triangles, what stops the sun on its way, and what shades the glass (McpGlass.h).
#include "Domains/Glass/McpGlass.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

namespace McpGlass {
const UPrimitiveComponent *SunBlocker(UWorld &World, const FVector3d &At, const FVector3d &ToSun, FCollisionQueryParams Query, bool bCausticChannel) {
  // Collision that casts no shadow (a hidden volume, a trigger drawn without shadow) does not stop the sun: it is passed
  // and the way traced on; for the caustic lights, so is whatever is off their channel.
  for (int32 Passed = 0; Passed < 32; ++Passed) {
    FHitResult Hit;
    if (!World.LineTraceSingleByChannel(Hit, At + ToSun * 0.5, At + ToSun * 1e6, ECC_Visibility, Query)) {
      return nullptr;
    }
    const UPrimitiveComponent *P = Hit.GetComponent();
    if (!P) {
      return nullptr;
    }
    if (P->CastShadow && P->IsVisible() && (!bCausticChannel || P->LightingChannels.bChannel1)) {
      return P;
    }
    Query.AddIgnoredComponent(P);
  }
  return nullptr;
}

bool GlassTriangles(AActor &Actor, McpGlassOptics::FTriangles &Out, double &OutVolume, double &OutArea, FString &OutWhy) {
  Out = McpGlassOptics::FTriangles();
  TArray<UStaticMeshComponent *> Meshes;
  Actor.GetComponents(Meshes);
  for (UStaticMeshComponent *M : Meshes) {
    const FMeshDescription *Md = M->GetStaticMesh() ? M->GetStaticMesh()->GetMeshDescription(0) : nullptr;
    if (!Md) {
      continue;
    }
    const FTransform X = M->GetComponentTransform();
    FStaticMeshConstAttributes Attributes(*Md);
    const auto Positions = Attributes.GetVertexPositions();
    for (const FTriangleID T : Md->Triangles().GetElementIDs()) {
      const TArrayView<const FVertexID> V = Md->GetTriangleVertices(T);
      Out.A.Add(X.TransformPosition(FVector(Positions[V[0]])));
      Out.B.Add(X.TransformPosition(FVector(Positions[V[1]])));
      Out.C.Add(X.TransformPosition(FVector(Positions[V[2]])));
    }
  }
  if (Out.A.Num() == 0) {
    OutWhy = FString::Printf(TEXT("%s has no static mesh with source geometry"), *Actor.GetActorNameOrLabel());
    return false;
  }
  // The divergence theorem: V = sum over triangles of A . (B x C) / 6, positive when the triangles wind outward.
  double Volume = 0, Area = 0;
  for (int32 I = 0; I < Out.A.Num(); ++I) {
    Volume += FVector3d::DotProduct(Out.A[I], FVector3d::CrossProduct(Out.B[I], Out.C[I])) / 6;
    Area += 0.5 * FVector3d::CrossProduct(Out.B[I] - Out.A[I], Out.C[I] - Out.A[I]).Size();
  }
  if (Volume < 0) {
    Swap(Out.B, Out.C);
    Volume = -Volume;
  }
  if (Volume < 1e-6) {
    OutWhy = FString::Printf(TEXT("%s encloses no volume: glass needs a closed mesh (a slab, not a plane)"), *Actor.GetActorNameOrLabel());
    return false;
  }
  OutVolume = Volume;
  OutArea = Area;
  return true;
}

TArray<TPair<AActor *, double>> ShadeOf(UWorld &World, AActor &Glass, const McpGlassOptics::FBvh &Bvh, const FSun &Sun, int32 Grid) {
  const FVector3d L = Sun.Dir;
  const FVector3d U = FVector3d::CrossProduct(L, FMath::Abs(L.Z) < 0.9 ? FVector3d(0, 0, 1) : FVector3d(1, 0, 0)).GetSafeNormal(), V = FVector3d::CrossProduct(L, U);
  const FBox3d Box = Bvh.Bounds();
  const FVector3d Origin = Box.GetCenter();
  const double Radius = Box.GetExtent().Size();
  double U0 = 1e30, U1 = -1e30, V0 = 1e30, V1 = -1e30;
  for (int32 I = 0; I < 8; ++I) {
    const FVector3d P = FVector3d(I & 1 ? Box.Max.X : Box.Min.X, I & 2 ? Box.Max.Y : Box.Min.Y, I & 4 ? Box.Max.Z : Box.Min.Z) - Origin;
    U0 = FMath::Min(U0, P | U), U1 = FMath::Max(U1, P | U), V0 = FMath::Min(V0, P | V), V1 = FMath::Max(V1, P | V);
  }
  const FCollisionQueryParams Query(TEXT("McpGlassShade"), true, &Glass);
  TMap<AActor *, int32> By;
  int32 On = 0;
  for (int32 J = 0; J < Grid; ++J) {
    for (int32 I = 0; I < Grid; ++I) {
      const FVector3d From = Origin + U * (U0 + (I + 0.5) * (U1 - U0) / Grid) + V * (V0 + (J + 0.5) * (V1 - V0) / Grid) - L * (2 * Radius + 10);
      double T;
      int32 Tri;
      if (!Bvh.Trace(From, L, 0, T, Tri)) {
        continue;
      }
      ++On;
      const UPrimitiveComponent *B = SunBlocker(World, From + L * T, -L, Query);
      if (B && B->GetOwner()) {
        ++By.FindOrAdd(B->GetOwner());
      }
    }
  }
  TArray<TPair<AActor *, double>> Out;
  for (const TPair<AActor *, int32> &B : By) {
    Out.Emplace(B.Key, double(B.Value) / FMath::Max(On, 1));
  }
  Out.Sort([](const TPair<AActor *, double> &A, const TPair<AActor *, double> &B) { return A.Value > B.Value; });
  return Out;
}
} // namespace McpGlass
