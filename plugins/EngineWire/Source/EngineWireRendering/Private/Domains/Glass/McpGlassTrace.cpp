// Copyright (c) 2025 EngineWire Contributors
// The caustic photon trace: the sun, the glass's triangles, photons through them and onto the level (McpGlass.h).
#include "Domains/Glass/McpGlass.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

namespace McpGlass {
const UPrimitiveComponent *SunBlocker(UWorld &World, const FVector3d &At, const FVector3d &ToSun, FCollisionQueryParams Query) {
  // Collision that casts no shadow (a hidden volume, a trigger drawn without shadow) does not stop the sun: it is passed
  // and the way traced on.
  for (int32 Passed = 0; Passed < 32; ++Passed) {
    FHitResult Hit;
    if (!World.LineTraceSingleByChannel(Hit, At + ToSun * 0.5, At + ToSun * 1e6, ECC_Visibility, Query)) {
      return nullptr;
    }
    const UPrimitiveComponent *P = Hit.GetComponent();
    if (!P) {
      return nullptr;
    }
    if (P->CastShadow && P->IsVisible()) {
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

bool Trace(UWorld &World, AActor &Glass, const FSun &Sun, const FSpec &Spec, FCaustic &Out, FString &OutWhy) {
  const double Start = FPlatformTime::Seconds();
  McpGlassOptics::FGlass Kind;
  McpGlassOptics::FTriangles Tris;
  double Volume = 0, Area = 0;
  if (!McpGlassOptics::FindGlass(Spec.Glass, Kind) || !GlassTriangles(Glass, Tris, Volume, Area, OutWhy)) {
    OutWhy = OutWhy.IsEmpty() ? FString::Printf(TEXT("unknown glass '%s'"), *Spec.Glass) : OutWhy;
    return false;
  }
  McpGlassOptics::FBvh Bvh;
  Bvh.Build(Tris);
  Out.Index = McpGlassOptics::IndexRgb(Kind);
  Out.MeanChordCm = 4 * Volume / FMath::Max(Area, 1e-9);
  const FVector3d Sigma(McpGlassOptics::Absorption(Spec.Tint.R, Spec.ThicknessCm), McpGlassOptics::Absorption(Spec.Tint.G, Spec.ThicknessCm),
                        McpGlassOptics::Absorption(Spec.Tint.B, Spec.ThicknessCm));
  // The plane across the sun through the glass's centre, and the glass's silhouette on it, widened by the sun's disc.
  const FVector3d L = Sun.Dir;
  Out.U = FVector3d::CrossProduct(L, FMath::Abs(L.Z) < 0.9 ? FVector3d(0, 0, 1) : FVector3d(1, 0, 0)).GetSafeNormal();
  Out.V = FVector3d::CrossProduct(L, Out.U);
  const FBox3d Box = Bvh.Bounds();
  Out.Origin = Box.GetCenter();
  const double Radius = Box.GetExtent().Size();
  double U0 = 1e30, U1 = -1e30, V0 = 1e30, V1 = -1e30;
  for (int32 I = 0; I < 8; ++I) {
    const FVector3d P = FVector3d(I & 1 ? Box.Max.X : Box.Min.X, I & 2 ? Box.Max.Y : Box.Min.Y, I & 4 ? Box.Max.Z : Box.Min.Z) - Out.Origin;
    U0 = FMath::Min(U0, P | Out.U), U1 = FMath::Max(U1, P | Out.U), V0 = FMath::Min(V0, P | Out.V), V1 = FMath::Max(V1, P | Out.V);
  }
  const double Pad = 4 * Radius * FMath::Tan(Sun.HalfAngle) + 1e-3;
  U0 -= Pad, U1 += Pad, V0 -= Pad, V1 += Pad;
  // Stratified over the silhouette (one jittered photon a cell), each carrying the cell's share of the sun's flux.
  const int32 Grid = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(double(FMath::Max(Spec.Photons, 1)))));
  const double Cell = (U1 - U0) * (V1 - V0) / (double(Grid) * Grid);
  const double CosMax = FMath::Cos(Sun.HalfAngle);
  struct FLanding {
    double U, V, W;
    int32 C;
  };
  TArray<FLanding> Landings;
  FCollisionQueryParams Query(TEXT("McpGlassCaustics"), true, &Glass);
  TSet<UPrimitiveComponent *> Receivers;
  TMap<FString, int32> Shade;
  double OnGlass = 0;
  Out.Emitted = Grid * Grid;
  for (int32 J = 0; J < Grid; ++J) {
    for (int32 I = 0; I < Grid; ++I) {
      FRandomStream Rand(J * Grid + I + 1);
      const double Pu = U0 + (I + Rand.FRand()) * (U1 - U0) / Grid, Pv = V0 + (J + Rand.FRand()) * (V1 - V0) / Grid;
      // A direction uniform over the sun's disc (uniform in solid angle within the cone).
      const double CosT = 1 - Rand.FRand() * (1 - CosMax), SinT = FMath::Sqrt(FMath::Max(0.0, 1 - CosT * CosT)), Phi = 2 * PI * Rand.FRand();
      const FVector3d D = (L * CosT + (Out.U * FMath::Cos(Phi) + Out.V * FMath::Sin(Phi)) * SinT).GetSafeNormal();
      const FVector3d From = Out.Origin + Out.U * Pu + Out.V * Pv - L * (2 * Radius + 10);
      double T;
      int32 Tri;
      if (!Bvh.Trace(From, D, 0, T, Tri)) {
        continue; // straight past the glass: the sun's own light
      }
      // The sun reaches the glass along this direction only where nothing in the level stands in its way: a glass in a
      // person's or a wall's shade throws no caustic there (the engine's sun is stopped there too).
      if (const UPrimitiveComponent *By = SunBlocker(World, From + D * T, -D, Query)) {
        ++Out.Shaded;
        ++Shade.FindOrAdd(By->GetOwner() ? By->GetOwner()->GetActorNameOrLabel() : By->GetName());
        continue;
      }
      ++Out.OnGlass;
      OnGlass += Cell;
      for (int32 C = 0; C < 3; ++C) {
        const McpGlassOptics::FWalk W = McpGlassOptics::Walk(Bvh, From, D, Out.Index[C], Sigma[C], [&Rand] { return double(Rand.FRand()); });
        FHitResult Hit;
        if (!W.bLeft || !World.LineTraceSingleByChannel(Hit, W.Exit, W.Exit + W.Dir * 1e6, ECC_Visibility, Query)) {
          ++Out.Lost;
          continue;
        }
        const FVector3d H = FVector3d(Hit.ImpactPoint) - Out.Origin;
        Landings.Add({H | Out.U, H | Out.V, Cell * W.Power, C});
        ++Out.Landed;
        if (UPrimitiveComponent *P = Hit.GetComponent()) {
          Receivers.Add(P);
        }
      }
    }
  }
  for (const TPair<FString, int32> &S : Shade) {
    Out.ShadedBy.Add(S);
  }
  Out.ShadedBy.Sort([](const TPair<FString, int32> &A, const TPair<FString, int32> &B) { return A.Value > B.Value; });
  if (Out.OnGlass == 0 && Out.Shaded > 0) {
    FString By;
    for (int32 I = 0; I < FMath::Min(3, Out.ShadedBy.Num()); ++I) {
      By += FString::Printf(TEXT("%s%s"), I ? TEXT(", ") : TEXT(""), *Out.ShadedBy[I].Key);
    }
    OutWhy = FString::Printf(TEXT("the sun never reaches %s: all %d photons onto its silhouette are stopped before it by %s; move the glass into the sun or turn the sun"),
                             *Glass.GetActorNameOrLabel(), Out.Shaded, *By);
    return false;
  }
  if (Out.OnGlass == 0 || Landings.Num() == 0) {
    OutWhy = Out.OnGlass == 0 ? TEXT("no photon reached the glass") : TEXT("no light through the glass lands on anything with collision");
    return false;
  }
  // The grid: square, over the landings' flux from its 1st to its 99th percentile on each axis, two empty texels each
  // side so the light function's clamped edge is dark. What lands beyond (light reflected off the glass, sprayed thin
  // over everything around) is left out of the texture and reported (Outside): one grid cannot resolve a focus a
  // centimetre wide and a glow metres wide at once.
  const auto Quantiles = [&Landings](bool bU, double &Lo, double &Hi) {
    TArray<TPair<double, double>> Axis;
    double Total = 0;
    for (const FLanding &P : Landings) {
      Axis.Emplace(bU ? P.U : P.V, P.W);
      Total += P.W;
    }
    Axis.Sort([](const TPair<double, double> &A, const TPair<double, double> &B) { return A.Key < B.Key; });
    double Sum = 0;
    Lo = Axis[0].Key, Hi = Axis.Last().Key;
    bool bLo = false;
    for (const TPair<double, double> &E : Axis) {
      Sum += E.Value;
      if (!bLo && Sum >= 0.01 * Total) {
        Lo = E.Key, bLo = true;
      }
      if (Sum >= 0.99 * Total) {
        Hi = E.Key;
        break;
      }
    }
  };
  double A0, A1, B0, B1;
  Quantiles(true, A0, A1);
  Quantiles(false, B0, B1);
  const int32 N = Out.Texels = FMath::Clamp(Spec.Texels, 16, 2048);
  const double Span = FMath::Max3(A1 - A0, B1 - B0, 1.0);
  Out.Size = Span * N / (N - 4);
  const double Texel = Out.Size / N;
  Out.U0 = 0.5 * (A0 + A1) - 0.5 * Out.Size, Out.V0 = 0.5 * (B0 + B1) - 0.5 * Out.Size;
  TArray<double> Weights[3];
  TArray<int32> Counts[3];
  for (int32 C = 0; C < 3; ++C) {
    Weights[C].SetNumZeroed(N * N), Counts[C].SetNumZeroed(N * N);
  }
  for (const FLanding &P : Landings) {
    const double Fx = (P.U - Out.U0) / Texel, Fy = (P.V - Out.V0) / Texel;
    Out.Transmitted[P.C] += P.W / OnGlass;
    if (Fx < 2 || Fy < 2 || Fx >= N - 2 || Fy >= N - 2) {
      Out.Outside[P.C] += P.W / OnGlass;
      continue;
    }
    Weights[P.C][int32(Fy) * N + int32(Fx)] += P.W;
    ++Counts[P.C][int32(Fy) * N + int32(Fx)];
  }
  Out.Share.Init(FLinearColor(0, 0, 0, 0), N * N);
  for (int32 C = 0; C < 3; ++C) {
    TArray<double> E = McpGlassOptics::KnnDensity(Weights[C], Counts[C], N, N, Texel, Spec.Neighbours);
    for (int32 Y = 0; Y < N; ++Y) {
      for (int32 X = 0; X < N; ++X) {
        E[Y * N + X] = (X < 2 || Y < 2 || X >= N - 2 || Y >= N - 2) ? 0 : E[Y * N + X];
        Out.Max[C] = FMath::Max(Out.Max[C], E[Y * N + X]);
      }
    }
    for (int32 I = 0; I < N * N; ++I) {
      (&Out.Share[I].R)[C] = Out.Max[C] > 0 ? float(E[I] / Out.Max[C]) : 0.f;
    }
  }
  for (UPrimitiveComponent *P : Receivers) {
    Out.Receivers.Add(P);
  }
  Out.Seconds = FPlatformTime::Seconds() - Start;
  return true;
}

FVector3d ShareAt(const FCaustic &C, const FVector3d &P) {
  if (C.Texels <= 0 || C.Share.Num() != C.Texels * C.Texels) {
    return FVector3d::ZeroVector;
  }
  // Bilinear between texel centres, as the light function's sampler reads it.
  const FVector3d D = P - C.Origin;
  const double X = ((D | C.U) - C.U0) / C.Size * C.Texels - 0.5, Y = ((D | C.V) - C.V0) / C.Size * C.Texels - 0.5;
  if (X < 0 || Y < 0 || X >= C.Texels - 1 || Y >= C.Texels - 1) {
    return FVector3d::ZeroVector;
  }
  const int32 X0 = int32(X), Y0 = int32(Y);
  const double Fx = X - X0, Fy = Y - Y0;
  const auto At = [&C](int32 Xi, int32 Yi) { const FLinearColor &S = C.Share[Yi * C.Texels + Xi]; return FVector3d(S.R, S.G, S.B); };
  const FVector3d S = (At(X0, Y0) * (1 - Fx) + At(X0 + 1, Y0) * Fx) * (1 - Fy) + (At(X0, Y0 + 1) * (1 - Fx) + At(X0 + 1, Y0 + 1) * Fx) * Fy;
  return S * C.Max;
}
} // namespace McpGlass
