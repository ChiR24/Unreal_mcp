// Copyright (c) 2025 EngineWire Contributors
// The glass's geometry and request held to cases worked by hand: a photon's walk through a slab thinner than any old
// offset, a ray running along a box's face, closed and open shells, the density's last square, the grid's ends, and the
// request's refusals.
#include "Domains/Glass/McpGlass.h"
#include "Domains/Glass/McpGlassOptics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassWalkTest, "EngineWire.Glass.Walk", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassBvhTest, "EngineWire.Glass.Bvh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassShellsTest, "EngineWire.Glass.Shells", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassDensityTest, "EngineWire.Glass.Density", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassGridTest, "EngineWire.Glass.Grid", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGlassRequestTest, "EngineWire.Glass.Request", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpGlassGeometryTests {
using namespace McpGlassOptics;
// The box [Min, Max] appended to T, two triangles a face, wound so (B - A) x (C - A) points out (bOut) or in.
void AddBox(FTriangles &T, const FVector3d &Min, const FVector3d &Max, bool bOut = true) {
  const auto Quad = [&T, bOut](const FVector3d &P, const FVector3d &U, const FVector3d &V) { // U x V is the outward normal
    const FVector3d Q[4] = {P, P + U, P + U + V, P + V};
    T.A.Add(Q[0]), T.B.Add(Q[bOut ? 1 : 2]), T.C.Add(Q[bOut ? 2 : 1]);
    T.A.Add(Q[0]), T.B.Add(Q[bOut ? 2 : 3]), T.C.Add(Q[bOut ? 3 : 2]);
  };
  const FVector3d S = Max - Min, X(S.X, 0, 0), Y(0, S.Y, 0), Z(0, 0, S.Z);
  Quad(Min, Y, X), Quad(Min, X, Z), Quad(Min, Z, Y);
  Quad(Max, -X, -Y), Quad(Max, -Z, -X), Quad(Max, -Y, -Z);
}

bool Closes(FTriangles &T, double &Volume, FString &Why) { return CloseShells(T, 0, T.A.Num(), Volume, Why); }

TSharedPtr<FJsonObject> Request(const TFunctionRef<void(FJsonObject &)> Fill) {
  const TSharedPtr<FJsonObject> P = MakeShared<FJsonObject>();
  P->SetStringField(TEXT("actor"), TEXT("Glass"));
  Fill(*P);
  return P;
}
} // namespace McpGlassGeometryTests

// A slab 0.1 um thick (far under the old fixed offsets): a photon goes in and out, both faces met, and after its last
// surface allowed its way out is still looked for. A photon the outside reflects is not light through the glass.
bool FMcpGlassWalkTest::RunTest(const FString &) {
  using namespace McpGlassGeometryTests;
  FTriangles Slab;
  AddBox(Slab, FVector3d(0, 0, 0), FVector3d(1, 1, 1e-5));
  FBvh Bvh;
  Bvh.Build(Slab);
  const FWalk Through = Walk(Bvh, FVector3d(0.3, 0.6, 1), FVector3d(0, 0, -1), 1.5, 0, [] { return 0.99; }, 2);
  TestTrue(TEXT("through both faces of a thin slab"), Through.bHit && Through.bLeft && Through.bEntered && Through.Bounces == 2);
  TestTrue(TEXT("out under the slab, straight on"), Through.Exit.Z < 1e-9 && Through.Dir.Equals(FVector3d(0, 0, -1), 1e-9));
  TestTrue(TEXT("its path inside is the slab's thickness"), FMath::Abs(Through.Inside - 1e-5) < 1e-9);
  const FWalk Cut = Walk(Bvh, FVector3d(0.3, 0.6, 1), FVector3d(0, 0, -1), 1.5, 0, [] { return 0.99; }, 1);
  TestFalse(TEXT("stopped inside after its last surface: not left"), Cut.bLeft);
  const FWalk Mirror = Walk(Bvh, FVector3d(0.3, 0.6, 1), FVector3d(0, 0, -1), 1.5, 0, [] { return 0.0; });
  TestTrue(TEXT("reflected off the outside: left, never in the glass"), Mirror.bHit && Mirror.bLeft && !Mirror.bEntered && Mirror.Dir.Z > 0);
  return true;
}

// A ray with no motion along two axes, lying in the plane of its box's face: the slab test keeps it (the face's edge is
// hit), where 0 x infinity once made it a miss.
bool FMcpGlassBvhTest::RunTest(const FString &) {
  using namespace McpGlassGeometryTests;
  FTriangles T;
  T.A.Add(FVector3d(1, 0, 0)), T.B.Add(FVector3d(1, 0, 1)), T.C.Add(FVector3d(0, 0, 0));
  FBvh Bvh;
  Bvh.Build(T);
  double Hit = 0;
  int32 Tri = -1;
  TestTrue(TEXT("a ray along the box's face meets the triangle's edge"), Bvh.Trace(FVector3d(1, -5, 0.25), FVector3d(0, 1, 0), 0, Hit, Tri) && FMath::Abs(Hit - 5) < 1e-12);
  TestFalse(TEXT("a flat ray beside the box misses"), Bvh.Trace(FVector3d(1.5, -5, 0.25), FVector3d(0, 1, 0), 0, Hit, Tri));
  TestFalse(TEXT("the triangle stood on is skipped"), Bvh.Trace(FVector3d(1, -5, 0.25), FVector3d(0, 1, 0), 0, Hit, Tri, 0));
  return true;
}

// Closed solids by their shells: a mirrored copy adds its volume and faces out, a cavity takes its volume away, and an
// open or inconsistently wound surface is refused.
bool FMcpGlassShellsTest::RunTest(const FString &) {
  using namespace McpGlassGeometryTests;
  double Volume = 0;
  FString Why;
  FTriangles Pair;
  AddBox(Pair, FVector3d(0, 0, 0), FVector3d(1, 1, 1));
  AddBox(Pair, FVector3d(3, 0, 0), FVector3d(4, 1, 1), false);
  TestTrue(TEXT("a cube and a mirrored cube close"), Closes(Pair, Volume, Why));
  TestTrue(TEXT("their volumes add: 2"), FMath::Abs(Volume - 2) < 1e-9);
  FBvh Bvh;
  Bvh.Build(Pair);
  double Hit = 0;
  int32 Tri = -1;
  TestTrue(TEXT("the mirrored cube now faces out"), Bvh.Trace(FVector3d(2, 0.4, 0.6), FVector3d(1, 0, 0), 0, Hit, Tri) && Bvh.Normal(Tri).Equals(FVector3d(-1, 0, 0), 1e-9));
  FTriangles Hollow;
  AddBox(Hollow, FVector3d(0, 0, 0), FVector3d(3, 3, 3));
  AddBox(Hollow, FVector3d(1, 1, 1), FVector3d(2, 2, 2));
  TestTrue(TEXT("a cube with a cavity closes"), Closes(Hollow, Volume, Why));
  TestTrue(TEXT("the cavity is taken out: 26"), FMath::Abs(Volume - 26) < 1e-9);
  FTriangles Open;
  AddBox(Open, FVector3d(0, 0, 0), FVector3d(1, 1, 1));
  Open.A.SetNum(10), Open.B.SetNum(10), Open.C.SetNum(10);
  TestFalse(TEXT("a box without its lid is refused"), Closes(Open, Volume, Why));
  TestTrue(TEXT("as open"), Why.Contains(TEXT("open")));
  FTriangles Quad;
  Quad.A.Add(FVector3d(0, 0, 3)), Quad.B.Add(FVector3d(1, 0, 3)), Quad.C.Add(FVector3d(1, 1, 3));
  Quad.A.Add(FVector3d(0, 0, 3)), Quad.B.Add(FVector3d(1, 1, 3)), Quad.C.Add(FVector3d(0, 1, 3));
  TestFalse(TEXT("a lone quad (whose sum depends on where it stands) is refused"), Closes(Quad, Volume, Why));
  FTriangles Twisted;
  AddBox(Twisted, FVector3d(0, 0, 0), FVector3d(1, 1, 1));
  Swap(Twisted.B[0], Twisted.C[0]);
  TestFalse(TEXT("one face wound the other way is refused"), Closes(Twisted, Volume, Why));
  TestTrue(TEXT("as not wound one way"), Why.Contains(TEXT("wound")));
  return true;
}

// The last square reaches every texel: four photons in a far corner still give the opposite corner a density.
bool FMcpGlassDensityTest::RunTest(const FString &) {
  TArray<double> Weights;
  TArray<int32> Counts;
  Weights.Init(0, 100 * 100);
  Counts.Init(0, 100 * 100);
  Weights[97 * 100 + 97] = 4;
  Counts[97 * 100 + 97] = 4;
  const TArray<double> Far = McpGlassOptics::KnnDensity(Weights, Counts, 100, 100, 1, 4);
  TestTrue(TEXT("the far corner's density is the whole grid's"), Far.Num() == 100 * 100 && FMath::Abs(Far[2 * 100 + 2] - 4.0 / 10000) < 1e-12);
  const TArray<double> Short = McpGlassOptics::KnnDensity(Weights, Counts, 100, 100, 1, 5);
  TestTrue(TEXT("fewer photons than k on the whole grid: zero"), Short.Num() == 100 * 100 && Short[2 * 100 + 2] == 0 && Short[97 * 100 + 97] == 0);
  return true;
}

// The grid's span ends at the 1st and 99th percentiles: both ends are in it, only what lies beyond is outside. A grid
// holding fewer photons than neighbours draws nothing and is refused.
bool FMcpGlassGridTest::RunTest(const FString &) {
  using namespace McpGlass;
  TArray<FLanding> Landings;
  for (int32 I = 0; I < 100; ++I) {
    Landings.Add(FLanding{float(I), float(I), 1.f, 0});
  }
  FCaustic Caustic;
  FString Why;
  TestTrue(TEXT("drawn"), DrawGrid(Landings, 64, 4, 100, Caustic, Why));
  TestTrue(TEXT("only the landing past the 99th percentile is outside"), FMath::Abs(Caustic.Outside.X - 0.01) < 1e-9);
  TestTrue(TEXT("the red channel peaks, the others hold nothing"), Caustic.Max.X > 0 && Caustic.Max.Y == 0 && Caustic.Max.Z == 0);
  FCaustic Dark;
  TestFalse(TEXT("fewer photons than neighbours: refused"), DrawGrid(Landings, 64, 200, 100, Dark, Why));
  TestTrue(TEXT("saying why"), Why.Contains(TEXT("neighbours")));
  return true;
}

// The request: counts whole and in range before they become integers, numbers finite, the tint three numbers, the
// audit's bars within 0 to 1.
bool FMcpGlassRequestTest::RunTest(const FString &) {
  using namespace McpGlass;
  using namespace McpGlassGeometryTests;
  FSpec Spec;
  FString Why;
  TestTrue(TEXT("the defaults read"), ReadSpec(Request([](FJsonObject &) {}), Spec, Why));
  TestTrue(TEXT("the most photons read"), ReadSpec(Request([](FJsonObject &P) { P.SetNumberField(TEXT("photons"), MaxPhotons); }), Spec, Why) && Spec.Photons == MaxPhotons);
  TestFalse(TEXT("more photons than the most refused"), ReadSpec(Request([](FJsonObject &P) { P.SetNumberField(TEXT("photons"), 2.0 * MaxPhotons); }), Spec, Why));
  TestFalse(TEXT("photons beyond int32 refused"), ReadSpec(Request([](FJsonObject &P) { P.SetNumberField(TEXT("photons"), 1.0e12); }), Spec, Why));
  TestFalse(TEXT("a fraction of a photon refused"), ReadSpec(Request([](FJsonObject &P) { P.SetNumberField(TEXT("photons"), 1500.5); }), Spec, Why));
  TestFalse(TEXT("photons as text refused"), ReadSpec(Request([](FJsonObject &P) { P.SetStringField(TEXT("photons"), TEXT("5000")); }), Spec, Why));
  TestFalse(TEXT("an infinite thickness refused"), ReadSpec(Request([](FJsonObject &P) { P.SetNumberField(TEXT("thicknessCm"), FMath::Exp(1000.0)); }), Spec, Why));
  TestFalse(TEXT("a NaN neighbours refused"), ReadSpec(Request([](FJsonObject &P) { P.SetNumberField(TEXT("neighbours"), FMath::Sqrt(-1.0)); }), Spec, Why));
  const auto Tint = [](TArray<TSharedPtr<FJsonValue>> Values) {
    return Request([&Values](FJsonObject &P) { P.SetArrayField(TEXT("tint"), Values); });
  };
  const TSharedPtr<FJsonValue> Half = MakeShared<FJsonValueNumber>(0.5);
  TestTrue(TEXT("a tint of three numbers reads"), ReadSpec(Tint({Half, Half, Half}), Spec, Why) && Spec.Tint.G == 0.5f);
  TestFalse(TEXT("a tint with text refused"), ReadSpec(Tint({MakeShared<FJsonValueString>(TEXT("0.5")), Half, Half}), Spec, Why));
  TestFalse(TEXT("a tint of two refused"), ReadSpec(Tint({Half, Half}), Spec, Why));
  TestFalse(TEXT("an unknown glass refused"), ReadSpec(Request([](FJsonObject &P) { P.SetStringField(TEXT("glass"), TEXT("unobtainium")); }), Spec, Why));
  FBars Bars;
  TestTrue(TEXT("the bars' defaults read"), ReadBars(Request([](FJsonObject &) {}), Bars, Why) && Bars.MinCorrelation == 0.8);
  TestFalse(TEXT("a correlation above 1 refused"), ReadBars(Request([](FJsonObject &P) { P.SetNumberField(TEXT("minCorrelation"), 1.5); }), Bars, Why));
  TestFalse(TEXT("a tolerance as text refused"), ReadBars(Request([](FJsonObject &P) { P.SetStringField(TEXT("fluxTolerance"), TEXT("0.2")); }), Bars, Why));
  TestFalse(TEXT("a negative shadow bar refused"), ReadBars(Request([](FJsonObject &P) { P.SetNumberField(TEXT("maxShadowLeft"), -0.1); }), Bars, Why));
  TestTrue(TEXT("a look's width and source read"), ReadLook(Request([](FJsonObject &P) { P.SetNumberField(TEXT("lookWidth"), 384), P.SetStringField(TEXT("lookSource"), TEXT("hdr")); }), Why));
  TestFalse(TEXT("a look too wide refused"), ReadLook(Request([](FJsonObject &P) { P.SetNumberField(TEXT("lookWidth"), 4096); }), Why));
  TestFalse(TEXT("a look source not ldr or hdr refused"), ReadLook(Request([](FJsonObject &P) { P.SetStringField(TEXT("lookSource"), TEXT("png")); }), Why));
  TestFalse(TEXT("a look name with a space refused"), ReadLook(Request([](FJsonObject &P) { P.SetStringField(TEXT("keepLook"), TEXT("my look")); }), Why));
  return true;
}
#endif
