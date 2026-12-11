// Copyright (c) 2025 EngineWire Contributors
// The photon map held to a reference: the caustic a glass ball throws onto a plane under collimated light, from an exact
// deterministic trace of the smooth sphere (McpGlassOptics.h).

#include "Domains/Glass/McpGlassOptics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassReferenceTest, "EngineWire.Glass.Reference", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Named, not anonymous: a unity build puts these beside other files' helpers.
namespace McpGlassReference {
constexpr double Radius = 50, Plane = 110, Half = 100; // cm: the ball, its centre's height over the plane, the grid's half side
constexpr int32 Rings = 20;

// An icosphere: the icosahedron's faces split in four Levels times, pushed out to the sphere, wound outward.
McpGlassOptics::FTriangles Icosphere(int32 Levels) {
  const double G = (1 + FMath::Sqrt(5.0)) / 2;
  TArray<FVector3d> V = {{-1, G, 0}, {1, G, 0}, {-1, -G, 0}, {1, -G, 0}, {0, -1, G}, {0, 1, G}, {0, -1, -G}, {0, 1, -G}, {G, 0, -1}, {G, 0, 1}, {-G, 0, -1}, {-G, 0, 1}};
  TArray<FIntVector> F = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                          {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
  for (FVector3d &P : V) {
    P.Normalize();
  }
  for (int32 L = 0; L < Levels; ++L) {
    TMap<TPair<int32, int32>, int32> Mid;
    const auto Middle = [&](int32 A, int32 B) {
      const TPair<int32, int32> Key(FMath::Min(A, B), FMath::Max(A, B));
      if (const int32 *Found = Mid.Find(Key)) {
        return *Found;
      }
      return Mid.Add(Key, V.Add((V[A] + V[B]).GetSafeNormal()));
    };
    TArray<FIntVector> Next;
    for (const FIntVector &T : F) {
      const int32 A = Middle(T.X, T.Y), B = Middle(T.Y, T.Z), C = Middle(T.Z, T.X);
      Next.Append({{T.X, A, C}, {T.Y, B, A}, {T.Z, C, B}, {A, B, C}});
    }
    F = MoveTemp(Next);
  }
  McpGlassOptics::FTriangles Out;
  for (const FIntVector &T : F) {
    FVector3d A = V[T.X] * Radius, B = V[T.Y] * Radius, C = V[T.Z] * Radius;
    if ((((B - A) ^ (C - A)) | (A + B + C)) < 0) {
      Swap(B, C);
    }
    Out.A.Add(A), Out.B.Add(B), Out.C.Add(C);
  }
  return Out;
}

// The far (Inside) or near intersection of the ray with the smooth sphere at the origin.
bool HitSphere(const FVector3d &P, const FVector3d &D, bool bInside, FVector3d &Out) {
  const double B = P | D, C = P.SizeSquared() - Radius * Radius, Disc = B * B - C;
  if (Disc < 0) {
    return false;
  }
  const double T = bInside ? -B + FMath::Sqrt(Disc) : -B - FMath::Sqrt(Disc);
  Out = P + D * T;
  return T > 1e-9;
}

// Where a ray that has left the glass lands on the plane: its ring, or Rings beyond the grid, or -1 when it goes up.
int32 Ring(const FVector3d &P, const FVector3d &D) {
  if (D.Z >= -1e-12) {
    return -1;
  }
  const FVector3d L = P + D * ((-Plane - P.Z) / D.Z);
  const double R = FVector2d(L.X, L.Y).Size();
  return FMath::Abs(L.X) < Half && FMath::Abs(L.Y) < Half && R < Half ? FMath::Min(Rings - 1, int32(R / Half * Rings)) : Rings;
}

// The exact trace: every Fresnel split followed (no roulette) to MaxDepth internal reflections, power into rings.
void Split(const FVector3d &P, const FVector3d &D, double Power, bool bInside, int32 Depth, double N, TArray<double> &Flux) {
  using namespace McpGlassOptics;
  FVector3d Hit;
  if (Power < 1e-9 || Depth > 8 || !HitSphere(P, D, bInside, Hit)) {
    if (!bInside && Power >= 1e-9) {
      const int32 R = Ring(P, D);
      Flux[R < 0 ? Rings + 1 : R] += Power;
    }
    return;
  }
  const FVector3d Nrm = bInside ? -Hit / Radius : Hit / Radius; // facing the side the ray comes from
  const double N1 = bInside ? N : 1, N2 = bInside ? 1 : N, F = Fresnel(N1, N2, -(D | Nrm));
  FVector3d Through;
  const bool bThrough = Refract(D, Nrm, N1, N2, Through);
  Split(Hit, Reflect(D, Nrm), bThrough ? Power * F : Power, bInside, Depth + bInside, N, Flux);
  if (bThrough) {
    Split(Hit, Through, Power * (1 - F), !bInside, Depth, N, Flux);
  }
}
} // namespace McpGlassReference

// An N-BK7 ball of 50 cm under collimated light from straight above, its centre 110 cm over a plane (the live suite's
// ball and floor). The reference: impact parameters on a 1-D quadrature of 200000 steps, each ray traced exactly through
// the smooth sphere, every Fresnel split followed, its power 2 pi h dh landed in 5 cm rings. The photon map: the
// compile's own machinery, 400000 photons stratified over the ball's disc through an icosphere of 81920 triangles
// (BVH, Russian roulette walk), landed on a 256-texel grid and read by the k-NN density (k 24). The caustic irradiance
// in each ring must match the reference within 8% of the flux (flux-weighted relative L1), the flux through and the share
// of it on the grid within 1%.
bool FMcpGlassReferenceTest::RunTest(const FString &) {
  using namespace McpGlassOptics;
  using namespace McpGlassReference;
  FGlass Bk7;
  TestTrue(TEXT("catalogue"), FindGlass(TEXT("bk7"), Bk7));
  const double N = Index(Bk7, Wavelengths[1]);

  TArray<double> Ref;
  Ref.SetNumZeroed(Rings + 2); // rings, beyond the grid, upward
  constexpr int32 Steps = 200000;
  for (int32 I = 0; I < Steps; ++I) {
    const double H = (I + 0.5) / Steps * Radius;
    Split(FVector3d(H, 0, 2 * Radius), FVector3d(0, 0, -1), 2 * PI * H * (Radius / Steps), false, 0, N, Ref);
  }

  const FTriangles Tris = Icosphere(6);
  FBvh Bvh;
  Bvh.Build(Tris);
  constexpr int32 Texels = 256, Side = 632; // Side^2 strata over the disc's bounding square, about 400000 inside the disc
  const double Texel = 2 * Half / Texels, Each = 4 * Radius * Radius / (double(Side) * Side);
  TArray<double> Weights;
  TArray<int32> Counts;
  Weights.SetNumZeroed(Texels * Texels);
  Counts.SetNumZeroed(Texels * Texels);
  FRandomStream Rng(0x6c61);
  double Through = 0, Landed = 0;
  for (int32 Y = 0; Y < Side; ++Y) {
    for (int32 X = 0; X < Side; ++X) {
      const double U = ((X + Rng.FRand()) / Side * 2 - 1) * Radius, V = ((Y + Rng.FRand()) / Side * 2 - 1) * Radius;
      if (U * U + V * V >= Radius * Radius) {
        continue;
      }
      const FWalk W = Walk(Bvh, FVector3d(U, V, 2 * Radius), FVector3d(0, 0, -1), N, 0, [&Rng] { return double(Rng.FRand()); });
      if (!W.bLeft || W.Dir.Z >= 0) {
        continue;
      }
      const FVector3d L = W.Exit + W.Dir * ((-Plane - W.Exit.Z) / W.Dir.Z);
      Through += W.Power * Each;
      const int32 Tx = FMath::FloorToInt((L.X + Half) / Texel), Ty = FMath::FloorToInt((L.Y + Half) / Texel);
      if (Tx >= 0 && Ty >= 0 && Tx < Texels && Ty < Texels) {
        Weights[Ty * Texels + Tx] += W.Power * Each;
        ++Counts[Ty * Texels + Tx];
        Landed += FVector2d(L.X, L.Y).Size() < Half ? W.Power * Each : 0; // the reference's rings end at the grid's inscribed circle
      }
    }
  }
  const TArray<double> Density = KnnDensity(Weights, Counts, Texels, Texels, Texel, 24);
  TArray<double> Map, Area;
  Map.SetNumZeroed(Rings);
  Area.SetNumZeroed(Rings);
  for (int32 Y = 0; Y < Texels; ++Y) {
    for (int32 X = 0; X < Texels; ++X) {
      const double R = FVector2d((X + 0.5) * Texel - Half, (Y + 0.5) * Texel - Half).Size();
      if (R < Half) {
        const int32 K = int32(R / Half * Rings);
        Map[K] += Density[Y * Texels + X] * Texel * Texel;
        Area[K] += Texel * Texel;
      }
    }
  }
  double Error = 0, Total = 0, RefDown = 0;
  FString Profile;
  for (int32 K = 0; K < Rings; ++K) {
    const double RingArea = PI * (FMath::Square((K + 1) * Half / Rings) - FMath::Square(K * Half / Rings));
    const double ERef = Ref[K] / RingArea, EMap = Area[K] > 0 ? Map[K] / Area[K] : 0;
    Error += FMath::Abs(EMap - ERef) * RingArea;
    Total += ERef * RingArea;
    RefDown += Ref[K];
    Profile += FString::Printf(TEXT(" %.3f/%.3f"), EMap, ERef);
  }
  RefDown += Ref[Rings];
  const double L1 = Total > 0 ? Error / Total : 1;
  const double RefOnGrid = RefDown - Ref[Rings];
  const FString Numbers = FString::Printf(TEXT("flux-weighted L1 %.4f; flux down %.4f / %.4f; on the grid %.4f / %.4f; irradiance per ring, photon map / reference:%s"), L1,
                                          Through / (PI * Radius * Radius), RefDown / (PI * Radius * Radius), Through > 0 ? Landed / Through : 0.0, RefOnGrid / RefDown, *Profile);
  AddInfo(Numbers);
  TestTrue(FString::Printf(TEXT("the reference sends most of the light down (%s)"), *Numbers), RefDown > 0.85 * PI * Radius * Radius);
  TestTrue(FString::Printf(TEXT("flux through the ball within 1%% of the reference (%s)"), *Numbers), FMath::Abs(Through - RefDown) < 0.01 * RefDown);
  TestTrue(FString::Printf(TEXT("the photon map's caustic irradiance within 8%% of the reference (%s)"), *Numbers), L1 < 0.08);
  TestTrue(FString::Printf(TEXT("as much of it on the grid as the reference lands there (%s)"), *Numbers), Through > 0 && FMath::Abs(Landed / Through - RefOnGrid / RefDown) < 0.01);
  return true;
}
#endif
