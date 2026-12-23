// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Blueprint/Twin/McpTwin.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/PointLightComponent.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTwinTest, "EngineWire.Blueprint.DigitalTwin.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers from MQTT 3.1.1 section 4.7: sport/tennis/player1/# matches sport/tennis/player1 and below it,
// sport/+ matches sport/ but not sport, + is one whole level, # stands alone last, and $SYS topics are hidden from a
// leading wildcard, so no filter that starts with one overlaps a $ filter. Reads: a plain number, a JSON field among
// others, a quoted number, a word, a field that is absent, a value equal to the key, keys in another case.
// The mapping clamps; an integer rounds; a bool thresholds; a colour runs along its ramp. Bindings survive storing.
bool FMcpTwinTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpTwin;
  FString Why;
  TestTrue(TEXT("# matches the parent"), Matches(TEXT("sport/tennis/player1/#"), TEXT("sport/tennis/player1")));
  TestTrue(TEXT("# matches below"), Matches(TEXT("sport/tennis/player1/#"), TEXT("sport/tennis/player1/score/wimbledon")));
  TestTrue(TEXT("+ matches an empty level"), Matches(TEXT("sport/+"), TEXT("sport/")));
  TestFalse(TEXT("+ needs the level"), Matches(TEXT("sport/+"), TEXT("sport")));
  TestTrue(TEXT("+ in the middle"), Matches(TEXT("plant/+/temp"), TEXT("plant/line1/temp")));
  TestFalse(TEXT("+ is one level"), Matches(TEXT("plant/+/temp"), TEXT("plant/line1/motor/temp")));
  TestFalse(TEXT("$SYS hidden from #"), Matches(TEXT("#"), TEXT("$SYS/broker/load")));
  TestTrue(TEXT("but not from its own name"), Matches(TEXT("$SYS/#"), TEXT("$SYS/broker/load")));
  TestFalse(TEXT("case matters"), Matches(TEXT("Plant/a"), TEXT("plant/a")));
  TestTrue(TEXT("a plain filter"), ValidFilter(TEXT("plant/line1/temp"), Why));
  TestFalse(TEXT("# not last"), ValidFilter(TEXT("plant/#/temp"), Why));
  TestFalse(TEXT("# inside a level"), ValidFilter(TEXT("plant/line#"), Why));
  TestFalse(TEXT("+ inside a level"), ValidFilter(TEXT("plant/line+/temp"), Why));
  TestFalse(TEXT("empty"), ValidFilter(TEXT(""), Why));
  TestTrue(TEXT("overlap through +"), Overlap(TEXT("plant/+/temp"), TEXT("plant/line1/+")));
  TestTrue(TEXT("overlap through # and its parent"), Overlap(TEXT("plant/#"), TEXT("plant")));
  TestFalse(TEXT("no overlap"), Overlap(TEXT("plant/+/temp"), TEXT("plant/line1/rpm")));
  TestFalse(TEXT("no overlap by length"), Overlap(TEXT("a/+"), TEXT("a/b/c")));
  TestEqual(TEXT("a sample topic"), SampleTopic(TEXT("plant/+/temp/#")), FString(TEXT("plant/sample/temp/sample")));

  double Value = 0.0;
  TestTrue(TEXT("a plain number"), Read(TEXT(" 72.5"), TEXT(""), Value) && FMath::IsNearlyEqual(Value, 72.5));
  TestTrue(TEXT("a JSON field"), Read(TEXT("{\"ts\": 17, \"temp\": -3.25, \"unit\": \"C\"}"), TEXT("temp"), Value) && FMath::IsNearlyEqual(Value, -3.25));
  TestTrue(TEXT("a quoted number"), Read(TEXT("{\"temp\":\"12\"}"), TEXT("temp"), Value) && FMath::IsNearlyEqual(Value, 12.0));
  TestTrue(TEXT("ON is 1"), Read(TEXT("{\"state\": \"ON\"}"), TEXT("state"), Value) && Value == 1.0);
  TestTrue(TEXT("off is 0"), Read(TEXT("off"), TEXT(""), Value) && Value == 0.0);
  TestTrue(TEXT("true is 1"), Read(TEXT("true"), TEXT(""), Value) && Value == 1.0);
  TestFalse(TEXT("an absent field is not found"), Read(TEXT("{\"rpm\": 5}"), TEXT("temp"), Value));
  TestTrue(TEXT("a string value equal to the key is not the key"),
           Read(TEXT("{\"name\":\"temp\",\"x\":1,\"temp\":5}"), TEXT("temp"), Value) && FMath::IsNearlyEqual(Value, 5.0));
  TestTrue(TEXT("keys are case-sensitive"), Read(TEXT("{\"Temp\": 3, \"temp\": 7}"), TEXT("temp"), Value) && FMath::IsNearlyEqual(Value, 7.0));
  TestFalse(TEXT("a key in another case is not the field"), Read(TEXT("{\"TEMP\": 3}"), TEXT("temp"), Value));
  TestFalse(TEXT("# shares no topic with a $ filter"), Overlap(TEXT("#"), TEXT("$SYS/broker")));
  TestFalse(TEXT("nor does a leading +"), Overlap(TEXT("$SYS/+"), TEXT("+/broker")));
  TestTrue(TEXT("a $ filter overlaps its own wildcards"), Overlap(TEXT("$SYS/#"), TEXT("$SYS/broker")));
  TestTrue(TEXT("two leading wildcards overlap"), Overlap(TEXT("#"), TEXT("+/x")));

  FBinding B;
  B.bMapped = true;
  B.InMin = 20.0;
  B.InMax = 90.0;
  B.OutMin = 0.0;
  B.OutMax = 5000.0;
  TestTrue(TEXT("mapped"), FMath::IsNearlyEqual(Scaled(B, 55.0), 2500.0));
  TestTrue(TEXT("clamped below"), FMath::IsNearlyEqual(Scaled(B, 0.0), 0.0));
  TestTrue(TEXT("clamped above"), FMath::IsNearlyEqual(Scaled(B, 200.0), 5000.0));
  B.Kind = EKind::Integer;
  B.OutMax = 10.0;
  TestEqual(TEXT("rounded"), Scaled(B, 41.0), 3.0);
  B.Kind = EKind::Bool;
  B.Threshold = 0.5;
  TestTrue(TEXT("on above the threshold"), Scaled(B, 0.6) == 1.0 && Scaled(B, 0.5) == 0.0);
  B.Kind = EKind::Color;
  B.Low = FLinearColor(0, 0, 1, 1);
  B.High = FLinearColor(1, 0, 0, 1);
  TestTrue(TEXT("halfway along the ramp"), ColorOf(B, 55.0).Equals(FLinearColor(0.5f, 0, 0.5f, 1), 1e-4f));
  TestEqual(TEXT("three samples along the range"), SamplePayloads(B).Num(), 3);

  B.Topic = TEXT("plant/+/temp");
  B.Field = TEXT("temp");
  B.Target = TEXT("Lamp");
  B.Member = TEXT("SetLightColor");
  B.ReadBack = TEXT("LightColor");
  TArray<FBinding> Back;
  TestTrue(TEXT("stored and parsed"), Parse(Store({B}), Back, Why) && Back.Num() == 1);
  TestTrue(TEXT("the same binding"), Back.Num() == 1 && Back[0].Topic == B.Topic && Back[0].Kind == EKind::Color && Back[0].bMapped &&
                                         Back[0].High.Equals(B.High) && Back[0].ReadBack == B.ReadBack && !Back[0].bProperty);
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTwinSnapshotTest, "EngineWire.Blueprint.DigitalTwin.Snapshot",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What the audit puts back: every saved property of a target, not only the one a binding reads, so a setter that
// changed more than its member is undone and an object that could not be put back is named.
bool FMcpTwinSnapshotTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpTwin;
  UPointLightComponent *Light = NewObject<UPointLightComponent>(GetTransientPackage());
  const float Intensity = Light->Intensity;
  const float Radius = Light->AttenuationRadius;
  const FSnapshot Snapshot = TakeSnapshot(*Light);
  TestTrue(TEXT("a snapshot holds the saved properties"), Snapshot.Values.Num() > 10);
  TestEqual(TEXT("nothing changed, nothing differs"), RestoreSnapshot(Snapshot).Num(), 0);
  // A binding's member and a second property changed beside it.
  Light->SetIntensity(Intensity + 1234.f);
  Light->SetAttenuationRadius(Radius + 50.f);
  TestEqual(TEXT("both are put back"), RestoreSnapshot(Snapshot).Num(), 0);
  TestEqual(TEXT("the member as it was"), Light->Intensity, Intensity);
  TestEqual(TEXT("the property beside it as it was"), Light->AttenuationRadius, Radius);
  // An object gone before it could be put back is reported, not passed.
  FSnapshot Gone;
  TestEqual(TEXT("an object that is gone cannot be put back"), RestoreSnapshot(Gone).Num(), 1);
  return true;
}
#endif
