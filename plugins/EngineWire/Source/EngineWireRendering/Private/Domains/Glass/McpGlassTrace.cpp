// Copyright (c) 2025 EngineWire Contributors
// The caustic photon trace: photons from the sun through the glass's triangles and onto the level (McpGlass.h).
#include "Domains/Glass/McpGlass.h"

#include "Components/PrimitiveComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

namespace McpGlass {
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
  // Stratified over the silhouette (one jittered photon a cell), each carrying the cell's share of the sun's flux. Each
  // cell's photon comes from its own stream, so both passes below draw it alike: where, which way, then its walk.
  const int32 Grid = FMath::CeilToInt(FMath::Sqrt(double(Spec.Photons))); // Photons: 1000 to MaxPhotons (ReadSpec)
  const double Cell = (U1 - U0) * (V1 - V0) / (double(Grid) * Grid);
  const double CosMax = FMath::Cos(Sun.HalfAngle);
  const auto Photon = [&](int32 I, int32 J, FRandomStream &Rand, FVector3d &From, FVector3d &D) {
    const double Pu = U0 + (I + Rand.FRand()) * (U1 - U0) / Grid, Pv = V0 + (J + Rand.FRand()) * (V1 - V0) / Grid;
    // A direction uniform over the sun's disc (uniform in solid angle within the cone).
    const double CosT = 1 - Rand.FRand() * (1 - CosMax), SinT = FMath::Sqrt(FMath::Max(0.0, 1 - CosT * CosT)), Phi = 2 * PI * Rand.FRand();
    D = (L * CosT + (Out.U * FMath::Cos(Phi) + Out.V * FMath::Sin(Phi)) * SinT).GetSafeNormal();
    From = Out.Origin + Out.U * Pu + Out.V * Pv - L * (2 * Radius + 10);
  };
  FCollisionQueryParams Query(TEXT("McpGlassCaustics"), true, &Glass);
  Out.Emitted = Grid * Grid;
  // First pass: which photons reach the glass, and the parts of the level that stop the others before it (the glass's
  // shade). Only once the whole shade is known can a landing be judged against it.
  TBitArray<> Reaches(false, Grid * Grid);
  TMap<UPrimitiveComponent *, int32> Shade;
  for (int32 K = 0; K < Grid * Grid; ++K) {
    FRandomStream Rand(K + 1);
    FVector3d From, D;
    Photon(K % Grid, K / Grid, Rand, From, D);
    double T;
    int32 Tri;
    if (!Bvh.Trace(From, D, 0, T, Tri)) {
      continue; // straight past the glass: the sun's own light
    }
    // The sun reaches the glass along this direction only where nothing in the level stands in its way: a glass in a
    // person's or a wall's shade throws no caustic there (the engine's sun is stopped there too).
    const FSunRay Ray = SunBlocker(World, From + D * T, -D, Query);
    if (Ray.By) {
      ++Out.Shaded;
      ++Shade.FindOrAdd(const_cast<UPrimitiveComponent *>(Ray.By));
    } else if (Ray.bResolved) {
      ++Out.OnGlass;
      Reaches[K] = true;
    } else {
      ++Out.Unresolved;
    }
  }
  TMap<AActor *, int32> ByActor;
  FCollisionQueryParams PastShade = Query;
  for (const TPair<UPrimitiveComponent *, int32> &S : Shade) {
    Out.ShadeParts.Add(S.Key);
    PastShade.AddIgnoredComponent(S.Key);
    ByActor.FindOrAdd(S.Key->GetOwner()) += S.Value;
  }
  for (const TPair<AActor *, int32> &A : ByActor) {
    Out.ShadedBy.Emplace(A.Key ? A.Key->GetActorNameOrLabel() : FString(TEXT("(no actor)")), A.Value);
  }
  Out.ShadedBy.Sort([](const TPair<FString, int32> &A, const TPair<FString, int32> &B) { return A.Value > B.Value; });
  if (Out.OnGlass == 0) {
    FString By;
    for (int32 I = 0; I < FMath::Min(3, Out.ShadedBy.Num()); ++I) {
      By += FString::Printf(TEXT("%s%s"), I ? TEXT(", ") : TEXT(""), *Out.ShadedBy[I].Key);
    }
    OutWhy = Out.Shaded > 0 ? FString::Printf(TEXT("the sun never reaches %s: all %d photons onto its silhouette are stopped before it by %s; move the glass into the sun or turn the sun"),
                                              *Glass.GetActorNameOrLabel(), Out.Shaded, *By)
             : Out.Unresolved > 0 ? FString::Printf(TEXT("no photon could be followed back to the sun: each way passed %d surfaces that cast no shadow"), MaxPassed)
                                  : FString(TEXT("no photon reached the glass"));
    return false;
  }
  // Second pass: each photon that reaches the glass, walked per channel through it and on to where it lands. A landing
  // goes into the texture only where the lights along the sun draw it where it landed: facing the sun, and seeing it past
  // the glass and its shade (the lights' shadow there is cast by the surfaces on channel 1, which are these landings').
  // The rest (light reflected back onto the faces turned from the sun or onto what shades the glass, light under a
  // table) would be drawn on another surface along the sun: it is left out of the texture, and reported.
  const FVector3d ToSun = -L;
  const double OnGlass = Cell * Out.OnGlass;
  TArray<FLanding> Landings;
  TSet<UPrimitiveComponent *> Receivers;
  for (TConstSetBitIterator<> It(Reaches); It; ++It) {
    FRandomStream Rand(It.GetIndex() + 1);
    FVector3d From, D;
    Photon(It.GetIndex() % Grid, It.GetIndex() / Grid, Rand, From, D);
    bool bLanded = false;
    for (int32 C = 0; C < 3; ++C) {
      const McpGlassOptics::FWalk W = McpGlassOptics::Walk(Bvh, From, D, Out.Index[C], Sigma[C], [&Rand] { return double(Rand.FRand()); });
      FHitResult Hit;
      if (!W.bLeft || !World.LineTraceSingleByChannel(Hit, W.Exit, W.Exit + W.Dir * 1e6, ECC_Visibility, Query)) {
        ++Out.Lost;
        continue;
      }
      ++Out.Landed;
      bLanded = true;
      const double Flux = Cell * W.Power;
      (W.bEntered ? Out.Transmitted : Out.Reflected)[C] += Flux / OnGlass;
      UPrimitiveComponent *On = Hit.GetComponent();
      const FVector3d At(Hit.ImpactPoint), Normal(Hit.ImpactNormal);
      if ((On && Shade.Contains(On)) || (Normal | ToSun) <= 0 || !SunBlocker(World, At + Normal, ToSun, PastShade).Seen()) {
        Out.Undrawn[C] += Flux / OnGlass;
        continue;
      }
      if (On) {
        Receivers.Add(On);
      }
      const FVector3d H = At - Out.Origin;
      Landings.Add({float(H | Out.U), float(H | Out.V), float(Flux), uint8(C)});
    }
    Out.LandedPhotons += bLanded ? 1 : 0;
  }
  if (Out.Landed == 0) {
    OutWhy = TEXT("no light through the glass lands on anything with collision");
    return false;
  }
  if (Landings.Num() == 0) {
    OutWhy = FString::Printf(TEXT("none of the light through the glass lands where lights along the sun can draw it: it all lands on faces turned from the sun, on what shades the glass, or under something else (%.0f%% of the light on the glass)"),
                             100 * Out.Undrawn.Y);
    return false;
  }
  if (!DrawGrid(Landings, Spec.Texels, Spec.Neighbours, OnGlass, Out, OutWhy)) {
    return false;
  }
  for (UPrimitiveComponent *P : Receivers) {
    Out.Receivers.Add(P);
  }
  Out.Seconds = FPlatformTime::Seconds() - Start;
  return true;
}

FVector3d ShareAt(const FCaustic &C, const FVector3d &P) {
  if (C.Texels <= 0 || !(C.Size > 0) || C.Share.Num() != C.Texels * C.Texels) {
    return FVector3d::ZeroVector;
  }
  // Bilinear between texel centres, as the light function's sampler reads it.
  const FVector3d D = P - C.Origin;
  const double X = ((D | C.U) - C.U0) / C.Size * C.Texels - 0.5, Y = ((D | C.V) - C.V0) / C.Size * C.Texels - 0.5;
  // Written to fail for a NaN as well: only a point inside the grid's texel centres reads the texture.
  if (!(X >= 0 && Y >= 0 && X < C.Texels - 1 && Y < C.Texels - 1)) {
    return FVector3d::ZeroVector;
  }
  const int32 X0 = int32(X), Y0 = int32(Y);
  const double Fx = X - X0, Fy = Y - Y0;
  const auto At = [&C](int32 Xi, int32 Yi) { const FLinearColor &S = C.Share[Yi * C.Texels + Xi]; return FVector3d(S.R, S.G, S.B); };
  const FVector3d S = (At(X0, Y0) * (1 - Fx) + At(X0 + 1, Y0) * Fx) * (1 - Fy) + (At(X0, Y0 + 1) * (1 - Fx) + At(X0 + 1, Y0 + 1) * Fx) * Fy;
  return S * C.Max;
}
} // namespace McpGlass
