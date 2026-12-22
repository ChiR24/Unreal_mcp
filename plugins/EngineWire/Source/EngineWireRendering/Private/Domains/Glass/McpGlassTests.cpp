// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Glass/McpGlassOptics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassOpticsTest, "EngineWire.Glass.Optics", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {
// A unit cube [0, 1]^3, two triangles a face, wound so (B - A) x (C - A) points out.
McpGlassOptics::FTriangles Cube() {
  McpGlassOptics::FTriangles T;
  const auto Quad = [&T](const FVector3d &P, const FVector3d &U, const FVector3d &V) { // U x V is the outward normal
    T.A.Add(P), T.B.Add(P + U), T.C.Add(P + U + V);
    T.A.Add(P), T.B.Add(P + U + V), T.C.Add(P + V);
  };
  const FVector3d X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1), O(0, 0, 0), I(1, 1, 1);
  Quad(O, Y, X), Quad(O, X, Z), Quad(O, Z, Y); // -z, -y, -x
  Quad(I, -X, -Y), Quad(I, -Z, -X), Quad(I, -Y, -Z); // +z, +y, +x
  return T;
}
} // namespace

// Published indices (Schott N-BK7 n_d 1.51680, Abbe 64.17; fused silica n_d 1.4585; water at 20 C n_d 1.3334),
// Fresnel at normal incidence and at Brewster's angle, total internal reflection, Snell's law, Beer-Lambert, a BVH hit,
// a photon's walk through a slab, and the k-NN density of a uniform field.
bool FMcpGlassOpticsTest::RunTest(const FString &) {
  using namespace McpGlassOptics;
  FGlass Bk7, Silica, Water;
  TestTrue(TEXT("catalogue"), FindGlass(TEXT("BK7"), Bk7) && FindGlass(TEXT("fused_silica"), Silica) && FindGlass(TEXT("water"), Water));
  TestTrue(TEXT("BK7 n_d 1.5168"), FMath::Abs(Index(Bk7, 0.58756) - 1.5168) < 2e-4);
  TestTrue(TEXT("BK7 Abbe 64.17"), FMath::Abs(Abbe(Bk7) - 64.17) < 0.1);
  TestTrue(TEXT("fused silica n_d 1.4585"), FMath::Abs(Index(Silica, 0.58756) - 1.4585) < 2e-4);
  TestTrue(TEXT("water n_d 1.3334"), FMath::Abs(Index(Water, 0.58756) - 1.3334) < 3e-4);
  const FVector3d Rgb = IndexRgb(Bk7);
  TestTrue(TEXT("normal dispersion: blue bends most"), Rgb.Z > Rgb.Y && Rgb.Y > Rgb.X);
  FGlass None;
  TestFalse(TEXT("unknown glass"), FindGlass(TEXT("unobtainium"), None));

  TestTrue(TEXT("normal incidence is F0, 0.04 at 1.5"), FMath::Abs(Fresnel(1, 1.5, 1) - 0.04) < 1e-9 && FMath::Abs(F0(1.5) - 0.04) < 1e-9);
  const double Brewster = FMath::Atan(1.5);
  TestTrue(TEXT("Brewster: only s reflects, 0.0740"), FMath::Abs(Fresnel(1, 1.5, FMath::Cos(Brewster)) - 0.07396) < 2e-4);
  TestEqual(TEXT("past the critical angle all reflects"), Fresnel(1.5, 1, FMath::Cos(FMath::DegreesToRadians(50.0))), 1.0);
  FVector3d Out;
  const double In = FMath::DegreesToRadians(30.0);
  const FVector3d D(FMath::Sin(In), 0, -FMath::Cos(In));
  TestTrue(TEXT("refracts"), Refract(D, FVector3d(0, 0, 1), 1, 1.5, Out));
  TestTrue(TEXT("Snell: sin 30 / 1.5"), FMath::Abs(Out.X - 0.5 / 1.5) < 1e-9 && Out.Z < 0);
  TestFalse(TEXT("no refraction past the critical angle"), Refract(FVector3d(FMath::Sin(0.9), 0, -FMath::Cos(0.9)), FVector3d(0, 0, 1), 1.5, 1, Out));
  TestTrue(TEXT("Beer-Lambert: half through 1 cm is ln 2"), FMath::Abs(Absorption(0.5, 1) - FMath::Loge(2.0)) < 1e-12);

  const FTriangles Tris = Cube();
  FBvh Bvh;
  Bvh.Build(Tris);
  double T = 0;
  int32 Tri = -1;
  TestTrue(TEXT("BVH hit"), Bvh.Trace(FVector3d(-5, 0.3, 0.6), FVector3d(1, 0, 0), 1e-6, T, Tri) && FMath::Abs(T - 5) < 1e-9);
  TestTrue(TEXT("outward normal"), Tri >= 0 && Bvh.Normal(Tri).Equals(FVector3d(-1, 0, 0), 1e-9));
  TestFalse(TEXT("BVH miss"), Bvh.Trace(FVector3d(-5, 2, 0.5), FVector3d(1, 0, 0), 1e-6, T, Tri));

  // Index 1: no reflection, no bending; 1 cm inside at sigma ln 2 leaves half the power.
  const FWalk W = Walk(Bvh, FVector3d(0.5, 0.5, 5), FVector3d(0, 0, -1), 1.0, FMath::Loge(2.0), [] { return 0.5; });
  TestTrue(TEXT("walk leaves straight"), W.bLeft && W.Dir.Equals(FVector3d(0, 0, -1), 1e-9) && FMath::Abs(W.Inside - 1) < 1e-6);
  TestTrue(TEXT("walk keeps half"), FMath::Abs(W.Power - 0.5) < 1e-6);

  TArray<double> Weights;
  TArray<int32> Counts;
  Weights.Init(2.0, 16 * 16);
  Counts.Init(1, 16 * 16);
  const TArray<double> Density = KnnDensity(Weights, Counts, 16, 16, 0.5, 9);
  TestEqual(TEXT("k-NN density gives a value per texel"), Density.Num(), 16 * 16); // an empty or short field passed the loop below
  bool bUniform = Density.Num() == 16 * 16;
  for (const double V : Density) {
    bUniform &= FMath::Abs(V - 8.0) < 1e-9; // 2 per 0.25 cm^2
  }
  TestTrue(TEXT("k-NN density of a uniform field"), bUniform);
  return true;
}
#endif
