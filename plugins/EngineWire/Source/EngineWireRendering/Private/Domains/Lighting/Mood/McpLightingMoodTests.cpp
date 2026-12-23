// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Lighting/Mood/McpLightingMood.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLightingMoodTest, "EngineWire.Lighting.Mood", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpLightingMoodTests {
McpLightingMood::FPlace Place(double Lat, double Lon, int32 Y, int32 M, int32 D) {
  McpLightingMood::FPlace P;
  P.Latitude = Lat;
  P.Longitude = Lon;
  P.Year = Y;
  P.Month = M;
  P.Day = D;
  return P;
}
TSharedPtr<FJsonObject> Ask(const TCHAR *Json) {
  TSharedPtr<FJsonObject> O;
  const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
  FJsonSerializer::Deserialize(Reader, O);
  return O;
}
} // namespace McpLightingMoodTests

// The solar and lunar positions against known answers, the hour solved for a sun height, the light's rotation, the
// colour temperature of known colours, and the request's reading and refusals.
bool FMcpLightingMoodTest::RunTest(const FString &) {
  using namespace McpLightingMood;
  using namespace McpLightingMoodTests;
  // Greenwich at the 2026 June solstice, 12:00 UTC: the sun 90 - 51.48 + 23.43 degrees up, due south.
  const FPlace Greenwich = Place(51.4779, -0.0015, 2026, 6, 21);
  const FSky Noon = Sun(Greenwich, 12.0);
  TestTrue(TEXT("solstice noon elevation"), FMath::Abs(Noon.Elevation - 61.97) < 0.05);
  TestTrue(TEXT("solstice noon azimuth"), FMath::Abs(Noon.Azimuth - 179.1) < 0.5);
  TestTrue(TEXT("solar noon a couple of minutes after 12:00 UTC"), FMath::Abs(NoonHour(Greenwich) - 12.03) < 0.02);
  // London's sunrise that day is 03:43 UTC (the upper limb at -0.833 degrees, refraction included).
  double Rise = 0;
  TestTrue(TEXT("the sun rises"), HourFor(Greenwich, -0.833 + 0.57, true, Rise));
  TestTrue(TEXT("sunrise 03:43 UTC"), FMath::Abs(Rise - 3.72) < 0.05);
  double Set = 0;
  TestTrue(TEXT("golden hour in the evening"), HourFor(Greenwich, 6, false, Set) && Set > 19 && Set < 20.5);
  TestTrue(TEXT("evening golden hour stands 6 degrees up"), FMath::Abs(Sun(Greenwich, Set).Elevation - 6) < 0.01);
  double Never = 0;
  TestFalse(TEXT("no 70 degree sun in London"), HourFor(Greenwich, 70, true, Never));
  // The full moon of the 2026-03-03 eclipse, the new moon of 2026-03-19.
  double Lit = 0, Lux = 0;
  Moon(Place(0, 0, 2026, 3, 3), 11.6, Lit, Lux);
  TestTrue(TEXT("full moon fully lit"), Lit > 0.99 && FMath::Abs(Lux - 0.32) < 0.02);
  Moon(Place(0, 0, 2026, 3, 19), 1.4, Lit, Lux);
  TestTrue(TEXT("new moon dark"), Lit < 0.01 && Lux < 0.001);
  // A light from due south, 30 degrees up, with north along +X: it points north and down.
  FSky South;
  South.Elevation = 30;
  South.Azimuth = 180;
  const FVector Along = LightRotation(South, 0).Vector();
  TestTrue(TEXT("the light shines north and down"), Along.X > 0.8 && Along.Z < -0.45 && FMath::Abs(Along.Y) < 1e-6);
  TestTrue(TEXT("white is about 6500 K"), FMath::Abs(Cct(FLinearColor(1, 1, 1)) - 6504) < 50);
  TestTrue(TEXT("orange is about 2640 K"), FMath::Abs(Cct(FLinearColor(1, 0.4f, 0.1f)) - 2640) < 60);
  TestTrue(TEXT("middle grey key"), FMath::IsNearlyEqual(KeyTarget(0), 0.18) && FMath::IsNearlyEqual(KeyTarget(-1), 0.09));

  FSpec Spec;
  FString Why;
  TestTrue(TEXT("a mood reads"), ReadSpec(Ask(TEXT("{\"mood\":\"golden_hour\",\"latitude\":51.5,\"date\":\"2026-09-01\"}")), Spec, Why));
  TestEqual(TEXT("the golden hour's sun"), Spec.Mood.SunElevation, 6.0);
  TestTrue(TEXT("golden hour is warm"), Spec.Mood.bWarm);
  TestEqual(TEXT("the month"), Spec.Place.Month, 9);
  FSpec ByHour;
  TestTrue(TEXT("an hour alone reads"), ReadSpec(Ask(TEXT("{\"hour\":23.5,\"latitude\":45,\"longitude\":0}")), ByHour, Why));
  TestEqual(TEXT("midnight in June at 45 north is night"), ByHour.Mood.Name, FString(TEXT("night")));
  FSpec Bad;
  TestFalse(TEXT("an unknown mood"), ReadSpec(Ask(TEXT("{\"mood\":\"teatime\"}")), Bad, Why));
  TestFalse(TEXT("a mood or an hour is needed"), ReadSpec(Ask(TEXT("{}")), Bad, Why));
  TestFalse(TEXT("no 31st of February"), ReadSpec(Ask(TEXT("{\"mood\":\"dawn\",\"date\":\"2026-02-31\"}")), Bad, Why));
  TestFalse(TEXT("a view needs both halves"), ReadSpec(Ask(TEXT("{\"mood\":\"dawn\",\"viewLocation\":[0,0,100]}")), Bad, Why));
  TestFalse(TEXT("a ratio below 1"), ReadSpec(Ask(TEXT("{\"mood\":\"dawn\",\"lightingRatio\":0.5}")), Bad, Why));

  // Only true or a name asks to keep a look (every compiler's keepLook): what the gate lets a held caller send keeps none.
  for (const TCHAR *None : {TEXT("{}"), TEXT("{\"keepLook\":null}"), TEXT("{\"keepLook\":false}"), TEXT("{\"keepLook\":[]}"), TEXT("{\"keepLook\":{}}")}) {
    TestFalse(FString::Printf(TEXT("%s asks to keep no look"), None), AsksToKeepLook(Ask(None)));
  }
  TestTrue(TEXT("keepLook true asks to keep one"), AsksToKeepLook(Ask(TEXT("{\"keepLook\":true}"))));
  TestTrue(TEXT("so does a name"), AsksToKeepLook(Ask(TEXT("{\"keepLook\":\"Mood_dawn\"}"))));
  return true;
}
#endif
