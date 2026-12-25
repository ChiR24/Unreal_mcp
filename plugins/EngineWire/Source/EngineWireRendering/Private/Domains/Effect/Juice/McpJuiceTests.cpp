// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Effect/Juice/McpJuice.h"
#include "Domains/Effect/Juice/McpJuiceBurstStack.h"
#include "Domains/Effect/Juice/McpJuiceLive.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpJuiceTest, "EngineWire.Effect.Juice", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {
TSharedPtr<FJsonObject> JuiceAsk(const TCHAR *Json) {
  TSharedPtr<FJsonObject> O;
  FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O);
  return O;
}
} // namespace

// The laws at known magnitudes, the request's reading and its refusals.
bool FMcpJuiceTest::RunTest(const FString &) {
  using namespace McpJuice;
  FSpec Spec;
  FString Why;
  TestTrue(TEXT("the default bundle reads"), ReadSpec(JuiceAsk(TEXT("{}")), Spec, Why));
  TestEqual(TEXT("one Hit event"), Spec.Events.Num(), 1);
  TestEqual(TEXT("Juice_Hit"), FunctionOf(Spec.Events[0]), FString(TEXT("Juice_Hit")));
  TestTrue(TEXT("a burst to author, from the default look"), Spec.Events[0].bAuthorBurst && Spec.Events[0].Burst.IsEmpty() && Spec.Events[0].Look.Particles == 36);
  Spec.ShakeClass = TEXT("/Game/CS.CS_C");
  const McpJuice::FEvent &Hit = Spec.Events[0];

  // Half the magnitude: area halves (size by 0.5^(1/1.4)), trauma squared is a quarter, the sound 10 dB down
  // (amplitude by 0.5^(1/0.6)), half the pause.
  const FOut Half = Model(Spec, Hit, 0.5);
  TestTrue(TEXT("size by the area law"), FMath::IsNearlyEqual(Half.BurstScale, FMath::Pow(0.5, 1 / 1.4), 1e-12));
  TestTrue(TEXT("the burst's area halves"), FMath::IsNearlyEqual(FMath::Pow(Half.BurstScale * Half.BurstScale, AreaExponent), 0.5, 1e-12));
  TestTrue(TEXT("trauma squared"), FMath::IsNearlyEqual(Half.ShakeScale, 0.25, 1e-12));
  TestTrue(TEXT("10 dB down for half the loudness"), FMath::IsNearlyEqual(20 * FMath::LogX(10.0, Half.Volume), -10 * 0.30103 / 0.3, 1e-3));
  TestTrue(TEXT("half the pause"), FMath::IsNearlyEqual(Half.Hitstop, 0.045, 1e-12) && Half.bFreeze);
  TestTrue(TEXT("pitch a semitone lower, a semitone either way"),
           FMath::IsNearlyEqual(Half.PitchLow, FMath::Pow(2.0, -2.0 / 12), 1e-12) && FMath::IsNearlyEqual(Half.PitchHigh, 1.0, 1e-12));

  const FOut Light = Model(Spec, Hit, 0.1);
  TestFalse(TEXT("9 ms is under a frame: no pause"), Light.bFreeze);
  const FOut None = Model(Spec, Hit, 0);
  TestTrue(TEXT("nothing at zero"), !None.bBurst && !None.bShake && !None.bFreeze && None.Volume == 0);
  const FOut Over = Model(Spec, Hit, 3);
  TestTrue(TEXT("magnitude clamps to 1"), FMath::IsNearlyEqual(Over.ShakeScale, 1.0, 1e-12) && Over.bBurst && Over.bShake);
  TestFalse(TEXT("no sound without one"), Over.bSound);

  FSpec Custom;
  TestTrue(TEXT("two events with overrides"),
           ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Land\",\"burst\":\"none\",\"hitstop\":0,\"shake\":0.4},{\"name\":\"Crit\",\"burstSize\":2,\"loudness\":3}],\"dilation\":0.1,\"shakeDuration\":0.2,\"shakeBlendOut\":0.5}")),
                    Custom, Why));
  TestTrue(TEXT("no burst for Land"), Custom.Events[0].Burst.IsEmpty() && !Custom.Events[0].bAuthorBurst && !Model(Custom, Custom.Events[0], 1).bBurst);
  FSpec Looked;
  TestTrue(TEXT("a look"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Spark\",\"look\":{\"particles\":80,\"speed\":1200,\"spread\":40,\"color\":[0.2,0.6,1]}}]}")), Looked, Why));
  TestTrue(TEXT("the look over the defaults"), Looked.Events[0].Look.Particles == 80 && Looked.Events[0].Look.Speed == 1200 && Looked.Events[0].Look.Spread == 40 &&
                                                   Looked.Events[0].Look.Lifetime == 0.45 && FMath::IsNearlyEqual(Looked.Events[0].Look.Color.B, 1.0f));
  TestFalse(TEXT("a look on a given system"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Spark\",\"burst\":\"/Game/NS\",\"look\":{\"speed\":10}}]}")), Looked, Why));
  TestTrue(TEXT("a style"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Stomp\",\"look\":{\"style\":\"ring\",\"spread\":20}},{\"name\":\"Slash\",\"look\":{\"style\":\"streaks\",\"stretch\":7}}]}")), Looked, Why));
  TestTrue(TEXT("a ring throws flat whatever spread is asked"), Looked.Events[0].Look.Style == EStyle::Ring && Looked.Events[0].Look.Spread == 90);
  TestTrue(TEXT("a streak's stretch"), Looked.Events[1].Look.Style == EStyle::Streaks && Looked.Events[1].Look.Stretch == 7);
  TestFalse(TEXT("a style there is none of"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Spark\",\"look\":{\"style\":\"smoke\"}}]}")), Looked, Why));
  TestFalse(TEXT("a stretch out of range"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Spark\",\"look\":{\"style\":\"streaks\",\"stretch\":0.5}}]}")), Looked, Why));
  TestFalse(TEXT("a look out of range"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Spark\",\"look\":{\"particles\":0}}]}")), Looked, Why));
  TestTrue(TEXT("the blend out fits the duration"), Custom.Shake.BlendOut <= Custom.Shake.Duration && Custom.Shake.BlendIn + Custom.Shake.BlendOut <= Custom.Shake.Duration + 1e-9);
  TestTrue(TEXT("+3 dB at full"), FMath::IsNearlyEqual(Model(Custom, Custom.Events[1], 1).Volume, FMath::Pow(10.0, 3.0 / 20), 1e-12));

  FSpec Bad;
  TestFalse(TEXT("a name that is no identifier"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"big hit\"}]}")), Bad, Why));
  TestFalse(TEXT("two events of one name"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Hit\"},{\"name\":\"hit\"}]}")), Bad, Why));
  TestFalse(TEXT("no events"), ReadSpec(JuiceAsk(TEXT("{\"events\":[]}")), Bad, Why));
  TestFalse(TEXT("a dilation of 0"), ReadSpec(JuiceAsk(TEXT("{\"dilation\":0}")), Bad, Why));
  TestFalse(TEXT("a pause past a second"), ReadSpec(JuiceAsk(TEXT("{\"events\":[{\"name\":\"Hit\",\"hitstop\":5000}]}")), Bad, Why));
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpJuiceHearingTest, "EngineWire.Effect.JuiceHearing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers for measure_juice's ear: a sine of amplitude 0.5 is 9.03 dB under full scale and YIN finds its pitch at
// 440 Hz and at a semitone down; half the amplitude is 6.02 dB down; silence has no onset and no pitch.
bool FMcpJuiceHearingTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpJuiceLive;
  const auto Sine = [](double Hz, double Amplitude) {
    TArray<float> Out;
    for (int32 I = 0; I < 3000; ++I) {
      Out.Add(static_cast<float>(Amplitude * FMath::Sin(2.0 * PI * Hz * I / 48000.0)));
    }
    return Out;
  };
  TestEqual(TEXT("a sine at 0.5 is -9.03 dBFS"), LevelDb(Sine(440, 0.5)), 20.0 * FMath::LogX(10.0, 0.5 / FMath::Sqrt(2.0)), 0.02);
  TestEqual(TEXT("half the amplitude, 6.02 dB down"), LevelDb(Sine(440, 0.5)) - LevelDb(Sine(440, 0.25)), 6.0206, 0.02);
  TestEqual(TEXT("440 Hz"), Pitch(Sine(440, 0.5), 48000, 80, 4000), 440.0, 0.5);
  const double Down = 440.0 * FMath::Pow(2.0, -1.0 / 12.0);
  TestEqual(TEXT("a semitone down"), Pitch(Sine(Down, 0.5), 48000, 80, 4000), Down, 0.5);
  TestEqual(TEXT("1 kHz"), Pitch(Sine(1000, 0.5), 48000, 80, 4000), 1000.0, 1.0);
  TArray<float> Quiet;
  Quiet.Init(0.0f, 3000);
  TestEqual(TEXT("silence has no onset"), Onset(Quiet, 1e-4f), INDEX_NONE);
  TestEqual(TEXT("silence has no pitch"), Pitch(Quiet, 48000, 80, 4000), 0.0);
  return true;
}

#if MCP_JUICE_AUTHORS_BURST
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpJuiceBurstUndoTest, "EngineWire.Effect.JuiceBurstUndo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A new burst is no part of an undo step: compile_juice saves it, and an undo left it dead over its file, with the next
// compile refused. Built again it is one step, and undone it can be built once more.
bool FMcpJuiceBurstUndoTest::RunTest(const FString &) {
  if (!McpRequireIsolatedTest(*this)) return false;
  using namespace McpJuice;
  FSpec Spec;
  FString Why;
  if (!TestTrue(TEXT("the default bundle reads"), GEditor && GEditor->Trans && ReadSpec(JuiceAsk(TEXT("{}")), Spec, Why))) {
    return false;
  }
  const FText Clean = FText::FromString(TEXT("juice burst undo test"));
  const FString Path = TEXT("/Game/McpJuiceUndo/NS_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
  GEditor->ResetTransaction(Clean);
  const UNiagaraSystem *Made = AuthorBurst(Path, Spec.Events[0], Why);
  if (TestNotNull(FString::Printf(TEXT("a burst is made (%s)"), *Why), Made)) {
    TestEqual(TEXT("and leaves no undo step"), GEditor->Trans->GetQueueLength(), 0);
    TestTrue(TEXT("built again, it is the same system"), AuthorBurst(Path, Spec.Events[0], Why) == Made);
    TestEqual(TEXT("in one undo step"), GEditor->Trans->GetQueueLength(), 1);
    TestTrue(TEXT("one undo"), GEditor->UndoTransaction());
    TestTrue(FString::Printf(TEXT("and it can be built once more (%s)"), *Why), AuthorBurst(Path, Spec.Events[0], Why) == Made);
  }
  GEditor->ResetTransaction(Clean);
  McpSafeOperations::McpDeleteAssetAndFile(Path);
  return true;
}
#endif
#endif
