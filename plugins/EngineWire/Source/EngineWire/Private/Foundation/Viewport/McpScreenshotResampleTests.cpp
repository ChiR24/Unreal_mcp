#include "Foundation/Viewport/McpScreenshotResample.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/Viewport/McpPictureQuality.h"
#include "Foundation/Viewport/McpViewPin.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Scalability.h"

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

// A picture drawn at a quality of its own leaves the editor as it was set: held by hand, a picture inside a Play that has one of its
// own; and asked for in a script, whose picture this editor may refuse to take (-nullrhi has none).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPictureQualityTest, "EngineWire.Foundation.PictureQuality", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPictureQualityTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  const Scalability::FQualityLevels Before = Scalability::GetQualityLevels();
  const auto Shadows = [] { return Scalability::GetQualityLevels().ShadowQuality; };
  const auto Asks = [](double Level) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetNumberField(TEXT("quality"), Level);
    return Payload;
  };
  TestTrue(TEXT("none asked for, none taken"), McpPictureQuality::Take(TEXT("a"), MakeShared<FJsonObject>()).IsEmpty() && Scalability::GetQualityLevels() == Before);
  TestFalse(TEXT("a level there is not is refused"), McpPictureQuality::Take(TEXT("a"), Asks(7.0)).IsEmpty());
  TestTrue(TEXT("a Play at medium"), McpPictureQuality::Take(TEXT("a"), Asks(1.0)).IsEmpty() && Shadows() == 1);
  TestTrue(TEXT("a picture of it at high"), McpPictureQuality::Take(TEXT("b"), Asks(2.0)).IsEmpty() && Shadows() == 2);
  McpPictureQuality::GiveBack(TEXT("b"));
  TestEqual(TEXT("then the Play's again"), Shadows(), 1);
  McpPictureQuality::GiveBack(TEXT("somebody else"));
  TestEqual(TEXT("whoever took none gives none back"), Shadows(), 1);
  McpPictureQuality::GiveBack(TEXT("a"));
  TestTrue(TEXT("and the editor's own at the end"), Scalability::GetQualityLevels() == Before);

  const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
  Daily->Start(TEXT(R"ew((let taken (try (control_editor.screenshot :quality 4 :returnBase64 false :filename "DAILY") "refused"))
(return (list "asked")))ew"));
  ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Before, Until = FPlatformTime::Seconds() + 60.0]() -> bool {
    if (!Daily->IsDone() && FPlatformTime::Seconds() < Until) {
      return false;
    }
    TestEqual(TEXT("a script asks for it"), Daily->Finish(), FString(Daily->bOff ? TEXT("") : TEXT("asked")));
    TestTrue(TEXT("and has given it back with its picture's reply"), Scalability::GetQualityLevels() == Before);
    IFileManager::Get().Delete(*(FPaths::ProjectSavedDir() / TEXT("Screenshots") / (Daily->Name + TEXT(".png"))), false, true, true);
    return true;
  }));
  return true;
}

// A picture from another place with restoreView leaves the view as whoever looks around in the editor had it: with two calls
// waiting for their pictures at once, not for one that did not ask, and in a script (an editor that draws takes it from there).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPictureLeavesViewTest, "EngineWire.Foundation.PictureLeavesView", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPictureLeavesViewTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  FEditorViewportClient *const Client = GetActiveEditorViewportClientForMcp();
  if (!TestNotNull(TEXT("a level viewport is open"), Client)) {
    return false;
  }
  const FVector Location = Client->GetViewLocation();
  const FRotator Rotation = Client->GetViewRotation();
  const auto View = [Client] {
    return FString::Printf(TEXT("%s, %s, %.1f"), *Client->GetViewLocation().ToString(), *Client->GetViewRotation().ToString(), Client->ViewFOV);
  };
  const auto Call = [Client](const TCHAR *Holder, double X, bool bRestore) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(FVector(X, 20.0, 300.0)));
    Payload->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(FRotator(-20.0, 70.0, 0.0)));
    Payload->SetNumberField(TEXT("fov"), 40.0);
    Payload->SetBoolField(TEXT("restoreView"), bRestore);
    McpViewBefore::Take(Holder, Payload);
    PlaceViewCameraForMcp(Client, Payload);
  };
  const FString Before = View();
  Call(TEXT("a"), 1000.0, true);
  Call(TEXT("b"), 2000.0, true);
  const FString Second = View();
  McpViewBefore::GiveBack(TEXT("a"));
  TestEqual(TEXT("one has its picture, the other still waits for its own"), View(), Second);
  McpViewBefore::GiveBack(TEXT("b"));
  TestEqual(TEXT("both have: the view is as it was"), View(), Before);
  const float Fov = Client->ViewFOV;
  Call(TEXT("c"), 3000.0, false);
  const FString Left = View();
  McpViewBefore::GiveBack(TEXT("c"));
  TestTrue(TEXT("a call that did not ask leaves it where its picture was taken"), View() == Left && Left != Before);
  Client->SetViewLocation(Location);
  Client->SetViewRotation(Rotation);
  Client->ViewFOV = Client->FOVAngle = Fov;

  const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
  Daily->Start(TEXT(R"ew((let taken (try (control_editor.screenshot :returnBase64 false :filename "DAILY" :restoreView true
  :location (obj :x 4000 :y 0 :z 500) :rotation (obj :pitch -30 :yaw 10 :roll 0) :fov 50) (obj :cameraLocation (obj :x 4000))))
(return (list (round taken.cameraLocation.x))))ew"));
  ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Before, View, Until = FPlatformTime::Seconds() + 60.0]() -> bool {
    if (!Daily->IsDone() && FPlatformTime::Seconds() < Until) {
      return false;
    }
    TestEqual(TEXT("a script's picture is taken from there"), Daily->Finish(), FString(Daily->bOff ? TEXT("") : TEXT("4000")));
    TestEqual(TEXT("and the view is as it was"), View(), Before);
    IFileManager::Get().Delete(*(FPaths::ProjectSavedDir() / TEXT("Screenshots") / (Daily->Name + TEXT(".png"))), false, true, true);
    return true;
  }));
  return true;
}
#endif
