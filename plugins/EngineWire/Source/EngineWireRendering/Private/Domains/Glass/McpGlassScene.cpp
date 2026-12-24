// Copyright (c) 2025 EngineWire Contributors
// The glass in the level: its triangles, what stops the sun on its way, and what shades the glass (McpGlass.h).
#include "Domains/Glass/McpGlass.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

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
FSunRay SunBlocker(UWorld &World, const FVector3d &At, const FVector3d &ToSun, FCollisionQueryParams Query, bool bCausticChannel) {
  // Collision that casts no shadow (a hidden volume, a trigger drawn without shadow) does not stop the sun: it is passed
  // and the way traced on; for the caustic lights, so is whatever is off their channel. Traced from At itself: a caster
  // standing a hair in front of it stops the sun there too (callers that need off a drawn surface step off it).
  FSunRay Ray;
  for (int32 Passed = 0; Passed < MaxPassed; ++Passed) {
    FHitResult Hit;
    if (!World.LineTraceSingleByChannel(Hit, At, At + ToSun * 1e6, ECC_Visibility, Query)) {
      return Ray;
    }
    const UPrimitiveComponent *P = Hit.GetComponent();
    if (!P) {
      break; // a blocking hit with no primitive to judge: neither seen nor stopped
    }
    if (P->CastShadow && P->IsVisible() && (!bCausticChannel || P->LightingChannels.bChannel1)) {
      Ray.By = P;
      return Ray;
    }
    Query.AddIgnoredComponent(P);
  }
  // mcp-cap: reported unresolved (the rays past MaxPassed surfaces are counted and reported by every caller)
  Ray.bResolved = false;
  return Ray;
}

bool GlassTriangles(AActor &Actor, McpGlassOptics::FTriangles &Out, double &OutVolume, double &OutArea, FString &OutWhy) {
  Out = McpGlassOptics::FTriangles();
  OutVolume = OutArea = 0;
  TArray<UStaticMeshComponent *> Meshes;
  Actor.GetComponents(Meshes);
  for (UStaticMeshComponent *M : Meshes) {
    const FMeshDescription *Md = McpHandlerUtils::MeshSource(M->GetStaticMesh());
    if (!Md) {
      continue;
    }
    const FTransform X = M->GetComponentTransform();
    FStaticMeshConstAttributes Attributes(*Md);
    const auto Positions = Attributes.GetVertexPositions();
    const int32 First = Out.A.Num();
    for (const FTriangleID T : Md->Triangles().GetElementIDs()) {
      const TArrayView<const FVertexID> V = Md->GetTriangleVertices(T);
      Out.A.Add(X.TransformPosition(FVector(Positions[V[0]])));
      Out.B.Add(X.TransformPosition(FVector(Positions[V[1]])));
      Out.C.Add(X.TransformPosition(FVector(Positions[V[2]])));
    }
    // Each mesh a closed solid of its own, its shells wound out of it whatever its transform's handedness: the divergence
    // theorem's volume (sum of A . (B x C) / 6) holds only then.
    double Volume = 0;
    FString Why;
    if (!McpGlassOptics::CloseShells(Out, First, Out.A.Num() - First, Volume, Why)) {
      OutWhy = FString::Printf(TEXT("%s's mesh %s %s: glass needs a closed mesh (a slab, not a plane)"), *Actor.GetActorNameOrLabel(), *M->GetName(), *Why);
      return false;
    }
    OutVolume += Volume;
  }
  if (Out.A.Num() == 0) {
    OutWhy = FString::Printf(TEXT("%s has no static mesh with source geometry"), *Actor.GetActorNameOrLabel());
    return false;
  }
  for (int32 I = 0; I < Out.A.Num(); ++I) {
    OutArea += 0.5 * FVector3d::CrossProduct(Out.B[I] - Out.A[I], Out.C[I] - Out.A[I]).Size();
  }
  if (OutVolume < 1e-6) {
    OutWhy = FString::Printf(TEXT("%s encloses no volume: glass needs a closed mesh (a slab, not a plane)"), *Actor.GetActorNameOrLabel());
    return false;
  }
  return true;
}

TArray<FShade> ShadeOf(UWorld &World, AActor &Glass, const McpGlassOptics::FBvh &Bvh, const FSun &Sun, int32 &OutUnresolved, int32 Grid) {
  OutUnresolved = 0;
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
  TMap<AActor *, FShade> By;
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
      // From the glass's own surface: the query leaves the glass out, so a caster touching it still counts.
      const FSunRay Ray = SunBlocker(World, From + L * T, -L, Query);
      OutUnresolved += Ray.bResolved ? 0 : 1;
      if (Ray.By && Ray.By->GetOwner()) {
        // The part that stops the sun is what the caustic lights would shadow with: its channel, not its actor's others.
        FShade &S = By.FindOrAdd(Ray.By->GetOwner());
        S.Actor = Ray.By->GetOwner();
        S.Share += 1;
        S.bOnCausticChannel |= Ray.By->LightingChannels.bChannel1;
      }
    }
  }
  TArray<FShade> Out;
  By.GenerateValueArray(Out);
  for (FShade &S : Out) {
    S.Share /= FMath::Max(On, 1);
  }
  Out.Sort([](const FShade &A, const FShade &B) { return A.Share > B.Share; });
  return Out;
}
} // namespace McpGlass
