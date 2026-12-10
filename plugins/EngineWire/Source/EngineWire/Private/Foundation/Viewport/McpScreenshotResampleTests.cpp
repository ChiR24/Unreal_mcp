#include "Foundation/Viewport/McpScreenshotResample.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

// A destination column times a source side outgrows 32 bits once a side passes about 46000: a 50000-wide strip fitted
// into a 49833-wide box read before the start of the strip. Each column of the box averages the strip's columns under
// it, to the last one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpScreenshotResampleWideTest,
    "EngineWire.Foundation.ScreenshotResample.WideSource",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScreenshotResampleWideTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  const FIntPoint Source(50000, 1);
  const FIntPoint Box(49833, 1);
  const auto Shade = [&Source](int64 X) { return uint8(X * 255 / (Source.X - 1)); };
  TArray<FColor> Strip;
  Strip.SetNumUninitialized(Source.X);
  for (int32 X = 0; X < Source.X; ++X) {
    Strip[X] = FColor(7, Shade(X), 7, 255);
  }
  TArray<FColor> Fitted;
  ResampleBitmapForMcp(Strip, Source, Fitted, Box);
  TestEqual(TEXT("one pixel per column of the box"), Fitted.Num(), Box.X);
  int32 Wrong = 0;
  for (int32 X = 0; X < Fitted.Num(); ++X) {
    const int64 First = int64(X) * Source.X / Box.X;
    const int64 Last = FMath::Max(First + 1, int64(X + 1) * Source.X / Box.X) - 1;
    const FColor &Pixel = Fitted[X];
    Wrong += Pixel.R != 7 || Pixel.B != 7 || Pixel.G < Shade(First) || Pixel.G > Shade(Last) ? 1 : 0;
  }
  TestEqual(TEXT("each column averages the strip's columns under it"), Wrong, 0);
  return true;
}
#endif
