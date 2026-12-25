#include "Domains/Sequence/Validation/McpSeqFrameMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Domains/Sequence/McpSeqFrameRate.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpSequenceFrameMathTest,
    "EngineWire.Sequence.FrameMath.Boundaries",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSequenceFrameMathTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  FString Error;
  // A rate sent as a number is the editor's own fraction for it.
  const TPair<double, FFrameRate> Rates[] = {{30.0, FFrameRate(30, 1)}, {24.0, FFrameRate(24, 1)}, {23.976, FFrameRate(24000, 1001)},
                                             {29.97, FFrameRate(30000, 1001)}, {59.94, FFrameRate(60000, 1001)}, {12.5, FFrameRate(25, 2)}};
  for (const TPair<double, FFrameRate> &Each : Rates) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetNumberField(TEXT("frameRate"), Each.Key);
    FFrameRate Rate;
    TestTrue(FString::Printf(TEXT("%g frames a second"), Each.Key),
             McpSequenceFrameRate::TryParse(Payload, TEXT("frameRate"), Rate, Error) && Rate == Each.Value);
  }
  FFrameNumber Frame;
  TestTrue(
      TEXT("safe transformed frame is accepted"),
      McpSequenceFrameMath::TryTransformFrame(
          24, FFrameRate(24, 1), FFrameRate(24000, 1), Frame, Error));
  TestEqual(TEXT("safe transformed frame value"), Frame.Value, 24000);

  Error.Reset();
  TestTrue(
      TEXT("fractional keyframe conversion is accepted"),
      McpSequenceFrameMath::TryTransformFrameFloor(
          1, FFrameRate(24, 1), FFrameRate(1000, 1), Frame, Error));
  TestEqual(TEXT("fractional keyframe conversion floors"), Frame.Value, 41);

  Error.Reset();
  TestTrue(
      TEXT("negative fractional keyframe conversion is accepted"),
      McpSequenceFrameMath::TryTransformFrameFloor(
          -1, FFrameRate(24, 1), FFrameRate(1000, 1), Frame, Error));
  TestEqual(
      TEXT("negative fractional keyframe conversion floors"),
      Frame.Value, -42);

  Error.Reset();
  TestTrue(TEXT("minimum frame endpoint is accepted"),
           McpSequenceFrameMath::TryFrameNumber(
               MIN_int32, Frame, Error));
  Error.Reset();
  TestTrue(TEXT("maximum frame endpoint is accepted"),
           McpSequenceFrameMath::TryFrameNumber(
               MAX_int32, Frame, Error));

  Error.Reset();
  TestFalse(
      TEXT("transformed maximum is rejected"),
      McpSequenceFrameMath::TryTransformFrame(
          MAX_int32, FFrameRate(24, 1), FFrameRate(24000, 1), Frame, Error));

  int32 Difference = 0;
  Error.Reset();
  TestFalse(
      TEXT("duration subtraction overflow is rejected"),
      McpSequenceFrameMath::TrySubtractFrames(
          MAX_int32, MIN_int32, Difference, Error));

  UMovieScene *MovieScene =
      NewObject<UMovieScene>(GetTransientPackage());
  if (!TestNotNull(TEXT("MovieScene exists"), MovieScene)) {
    return false;
  }
  MovieScene->SetDisplayRate(FFrameRate(1, 1));
  MovieScene->SetTickResolutionDirectly(FFrameRate(1, 1));
  TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
  Payload->SetNumberField(TEXT("startFrame"), MAX_int32);
  Payload->SetNumberField(TEXT("durationFrames"), 1);
  Error.Reset();
  TestFalse(
      TEXT("range endpoint overflow is rejected"),
      McpSequenceFrameMath::ValidateCinematicFrameRequest(
          Payload, MovieScene, Error));

  // A key goes to the section its frame falls in, or to the one before it: two takes on one track stay two.
  UMovieSceneFloatTrack *Track = NewObject<UMovieSceneFloatTrack>(MovieScene, NAME_None, RF_Transactional);
  MovieScene->SetPlaybackRange(TRange<FFrameNumber>(0, 400));
  const auto KeyAt = [MovieScene, Track](int32 At) { return McpSequenceKeyframes::FindOrAddKeySection(MovieScene, Track, FFrameNumber(At)); };
  TestTrue(TEXT("a track with no section gets one over the playback range"), KeyAt(40) && KeyAt(40)->GetRange() == TRange<FFrameNumber>(0, 400));
  Track->RemoveAllAnimationData();
  UMovieSceneSection *Takes[2];
  for (int32 I = 0; I < 2; ++I) {
    Takes[I] = Track->CreateNewSection();
    Takes[I]->SetRange(TRange<FFrameNumber>(200 * I, 200 * I + 100));
    Track->AddSection(*Takes[I]);
  }
  TestTrue(TEXT("a key inside the first take joins the first take"), KeyAt(50) == Takes[0] && Takes[1]->GetRange() == TRange<FFrameNumber>(200, 300));
  TestTrue(TEXT("a key inside the second take joins the second take"), KeyAt(250) == Takes[1] && Takes[0]->GetRange() == TRange<FFrameNumber>(0, 100));
  TestTrue(TEXT("a key after it stretches it"), KeyAt(320) == Takes[1] && Takes[1]->GetRange() == TRange<FFrameNumber>(200, 321));
  TestTrue(TEXT("a key between them joins the one before it"), KeyAt(110) == Takes[0] && Takes[0]->GetRange() == TRange<FFrameNumber>(0, 111) && Track->GetAllSections().Num() == 2);
  return true;
}
#endif
