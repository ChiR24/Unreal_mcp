// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVolumetricLightingTest, "EngineWire.Lighting.Volumetric", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpVolumetricLightingTests {
TSharedPtr<FJsonObject> Ask(const TCHAR *Json) {
  TSharedPtr<FJsonObject> O;
  FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O);
  return O;
}
McpVolumetricLighting::FLocal Light(double Weight, TArray<int32> Covers) {
  McpVolumetricLighting::FLocal L;
  L.bShadowed = true;
  L.Weight = Weight;
  L.Covers = MoveTemp(Covers);
  return L;
}
} // namespace McpVolumetricLightingTests

// The medium's density and its visibility both ways, the falloff's half height, the request's reading and refusals,
// and the greedy shadow cover on a known case.
bool FMcpVolumetricLightingTest::RunTest(const FString &) {
  using namespace McpVolumetricLighting;
  using namespace McpVolumetricLightingTests;
  // 1 km of visibility is an extinction of 3.912e-3 per metre, a density of 0.07824 at scale 1.
  TestTrue(TEXT("1 km visibility"), FMath::IsNearlyEqual(FogDensityFor(1000, 1), 0.07824, 1e-6));
  TestTrue(TEXT("density back to visibility"), FMath::IsNearlyEqual(VisibilityFor(FogDensityFor(300, 2), 2), 300.0, 1e-6));
  TestTrue(TEXT("the engine's default density sees about 3.9 km"), FMath::Abs(VisibilityFor(0.02, 1) - 3912) < 1);
  TestTrue(TEXT("the engine's default falloff halves over 50 m"), FMath::IsNearlyEqual(FalloffFor(50), 0.2, 1e-9));

  FSpec Spec;
  FString Why;
  TestTrue(TEXT("fog reads"), ReadSpec(Ask(TEXT("{\"medium\":\"fog\",\"shadowBudget\":3}")), Spec, Why));
  TestEqual(TEXT("fog's visibility"), Spec.Medium.Visibility, 300.0);
  TestEqual(TEXT("the budget"), Spec.ShadowBudget, 3);
  FSpec Dust;
  TestTrue(TEXT("dust with overrides"), ReadSpec(Ask(TEXT("{\"medium\":\"dust\",\"visibility\":500,\"anisotropy\":0.3,\"albedo\":[0.8,0.6,0.4]}")), Dust, Why));
  TestTrue(TEXT("dust's albedo given"), FMath::IsNearlyEqual(Dust.Medium.Albedo.G, 0.6f));
  FSpec Bad;
  TestFalse(TEXT("an unknown medium"), ReadSpec(Ask(TEXT("{\"medium\":\"soup\"}")), Bad, Why));
  TestFalse(TEXT("anisotropy past 0.95"), ReadSpec(Ask(TEXT("{\"anisotropy\":0.99}")), Bad, Why));
  TestFalse(TEXT("megaLights is auto, on or off"), ReadSpec(Ask(TEXT("{\"megaLights\":\"maybe\"}")), Bad, Why));
  TestFalse(TEXT("albedo needs three channels"), ReadSpec(Ask(TEXT("{\"albedo\":[1,1]}")), Bad, Why));

  // Four points; lights A (heavy) and B, C, D (light) all over points 0 and 1, budget 2: two shadows go, the lightest
  // per point relieved first, and the heavy light keeps its shadow.
  FOverlap O;
  O.Lights = {Light(100, {0, 1, 2, 3}), Light(1, {0, 1}), Light(2, {0, 1}), Light(3, {0, 1})};
  O.Count = {4, 4, 1, 1};
  O.Over = 2;
  const TArray<ALight *> Culled = CullShadows(O, 2);
  TestEqual(TEXT("two shadows off"), Culled.Num(), 2);
  TestEqual(TEXT("no point over"), O.Over, 0);
  TestEqual(TEXT("at most two over a point"), O.Max, 2);
  TestTrue(TEXT("the heavy light keeps its shadow"), O.Lights[0].bShadowed && !O.Lights[1].bShadowed && !O.Lights[2].bShadowed && O.Lights[3].bShadowed);
  return true;
}
#endif
