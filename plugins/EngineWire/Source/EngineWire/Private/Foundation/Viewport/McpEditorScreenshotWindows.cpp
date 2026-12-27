#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Misc/App.h"

#include "Application/ThrottleManager.h"
#include "Containers/Ticker.h"
#include "Editor/EditorPerformanceSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace {
// Minimized windows used to be filtered out here. Windows parks a minimized
// window at -32000,-32000, so it is not on screen - but excluding it left the
// main editor frame absent from windows[] entirely, and a caller who asked for
// it by title got "No open editor window title contains 'X'. Open windows: ''".
// The list is what a caller navigates by, so list it and un-minimize it at
// capture time instead (RestoreWindowForCaptureForMcp).
bool IsCapturableSlateWindowForMcp(const TSharedPtr<SWindow> &Window) {
  return Window.IsValid() &&
         (Window->IsVisible() || Window->IsWindowMinimized());
}

void CollectSlateWindowsRecursiveForMcp(const TSharedRef<SWindow> &Window,
                                        TArray<TSharedRef<SWindow>> &Out) {
  if (IsCapturableSlateWindowForMcp(Window)) {
    Out.AddUnique(Window);
  }
  // An asset editor opened as a tab of another window is a CHILD window, not a
  // top-level one, so a top-level-only walk reports the main frame and nothing
  // else - which is exactly why a Widget Blueprint designer could not be
  // photographed while it was open next to the level editor.
  for (const TSharedRef<SWindow> &Child : Window->GetChildWindows()) {
    CollectSlateWindowsRecursiveForMcp(Child, Out);
  }
}
}  // namespace

void EnumerateEditorSlateWindowsForMcp(TArray<TSharedRef<SWindow>> &OutWindows) {
  OutWindows.Reset();
  if (McpHandlerUtils::EditorWindowsWithheld() || !FSlateApplication::IsInitialized() ||
      !FSlateApplication::Get().CanDisplayWindows()) {
    return;
  }
  // Seed with the main frame. It is owned by the global tab manager rather than
  // tracked as an interactive top-level window, so enumerating only the latter
  // listed every floating asset editor but not the editor itself - leaving the
  // main window unaddressable by index or title.
  TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
  if (IsCapturableSlateWindowForMcp(RootWindow)) {
    CollectSlateWindowsRecursiveForMcp(RootWindow.ToSharedRef(), OutWindows);
  }
  // GetInteractiveTopLevelWindows() collapses to the topmost MODAL window while
  // one is open, so a single "import these content files?" dialog hid the main
  // frame and every asset editor: the list came back holding one 352x157 entry
  // and full_editor_window cheerfully photographed the dialog while reporting
  // success. Interactivity is about input routing; a screenshot wants whatever
  // is on screen.
  for (const TSharedRef<SWindow> &Window :
       FSlateApplication::Get().GetTopLevelWindows()) {
    CollectSlateWindowsRecursiveForMcp(Window, OutWindows);
  }
}

void AppendEditorWindowListForMcp(const TSharedPtr<FJsonObject> &Resp) {
  if (!Resp.IsValid()) {
    return;
  }
  TArray<TSharedRef<SWindow>> Windows;
  EnumerateEditorSlateWindowsForMcp(Windows);

  TArray<TSharedPtr<FJsonValue>> Entries;
  for (int32 Index = 0; Index < Windows.Num(); ++Index) {
    const TSharedRef<SWindow> &Window = Windows[Index];
    TSharedPtr<FJsonObject> Entry = McpHandlerUtils::CreateResultObject();
    Entry->SetNumberField(TEXT("index"), Index);
    Entry->SetStringField(TEXT("title"), Window->GetTitle().ToString());
    const FVector2D Size = Window->GetSizeInScreen();
    Entry->SetNumberField(TEXT("width"), Size.X);
    Entry->SetNumberField(TEXT("height"), Size.Y);
    // simulate_input's mouse_click takes SCREEN coordinates, so a size with no
    // origin left a caller who could see a window unable to click anything in
    // it.
    const FVector2D Position = Window->GetPositionInScreen();
    Entry->SetNumberField(TEXT("x"), Position.X);
    Entry->SetNumberField(TEXT("y"), Position.Y);
    Entry->SetBoolField(TEXT("isActive"),
                        FSlateApplication::Get().GetActiveTopLevelWindow() == Window);
    // A minimized window is listed but sits off screen, so a click aimed at the
    // x/y above would hit nothing. Capturing it restores it first; say so
    // rather than letting a caller wonder why the coordinates are negative.
    Entry->SetBoolField(TEXT("isMinimized"), Window->IsWindowMinimized());
    // A modal dialog explains why the rest of the editor is ignoring
    // automation; say which window it is instead of leaving the caller to
    // guess from a surprise capture.
    Entry->SetBoolField(TEXT("isModal"),
                        FSlateApplication::Get().GetActiveModalWindow() == Window);
    Entries.Add(MakeShared<FJsonValueObject>(Entry));
  }
  Resp->SetArrayField(TEXT("windows"), Entries);
  Resp->SetNumberField(TEXT("windowCount"), Entries.Num());
}

TSharedPtr<SWindow> FindEditorSlateWindowForMcp(const FString &Query,
                                                FString &OutResolvedTitle,
                                                FString &OutError) {
  TArray<TSharedRef<SWindow>> Windows;
  EnumerateEditorSlateWindowsForMcp(Windows);
  if (Windows.Num() == 0) {
    OutError = TEXT("No visible editor windows to capture");
    return nullptr;
  }

  const FString Trimmed = Query.TrimStartAndEnd();

  // A bare number addresses the list this action reports, so a caller can go
  // straight from the windows[] it just read to the capture.
  if (Trimmed.IsNumeric()) {
    const int32 Index = FCString::Atoi(*Trimmed);
    if (!Windows.IsValidIndex(Index)) {
      OutError = FString::Printf(
          TEXT("Window index %d is out of range; %d window(s) are open"), Index,
          Windows.Num());
      return nullptr;
    }
    OutResolvedTitle = Windows[Index]->GetTitle().ToString();
    return Windows[Index];
  }

  for (const TSharedRef<SWindow> &Window : Windows) {
    if (Window->GetTitle().ToString().Contains(Trimmed, ESearchCase::IgnoreCase)) {
      OutResolvedTitle = Window->GetTitle().ToString();
      return Window;
    }
  }

  FString Available;
  for (const TSharedRef<SWindow> &Window : Windows) {
    if (!Available.IsEmpty()) {
      Available += TEXT(", ");
    }
    Available += FString::Printf(TEXT("'%s'"), *Window->GetTitle().ToString());
  }
  OutError = FString::Printf(
      TEXT("No open editor window title contains '%s'. Open windows: %s"),
      *Trimmed, *Available);
  return nullptr;
}

// Counts the bridge's restores of a window: every un-minimize it made, and every configure_editor restore request,
// even of a window already up. What puts the window away again on its own (the -McpStartMinimized startup hold, the
// end of a timed run) stands down once the count moved past what it saw, since a caller wanted the window up.
static uint32 GMcpWindowRestoreCount = 0;

void CountWindowRestoreRequestForMcp() {
  ++GMcpWindowRestoreCount;
}

#if PLATFORM_WINDOWS
// Shows Window the ShowCmd way through its window placement, which never activates it; false without a native handle.
static bool McpShowWindowNoActivate(const TSharedRef<SWindow> &Window, int32 ShowCmd) {
  TSharedPtr<FGenericWindow> Native = Window->GetNativeWindow();
  void *Handle = Native.IsValid() ? Native->GetOSWindowHandle() : nullptr;
  if (Handle == nullptr) {
    return false;
  }
  const HWND Hwnd = static_cast<HWND>(Handle);
  WINDOWPLACEMENT Placement = {};
  Placement.length = sizeof(WINDOWPLACEMENT);
  if (::GetWindowPlacement(Hwnd, &Placement)) {
    Placement.showCmd = static_cast<UINT>(ShowCmd);
    ::SetWindowPlacement(Hwnd, &Placement);
  }
  return true;
}
#endif

bool RestoreWindowForCaptureForMcp(const TSharedRef<SWindow> &Window) {
  if (!Window->IsWindowMinimized()) {
    return false;
  }
#if PLATFORM_WINDOWS
  // SW_SHOWNOACTIVATE, not SW_RESTORE: the editor is being driven by
  // automation next to a human, and restoring it must not pull focus or the
  // cursor away from whatever they are doing. Applied through the window
  // placement: ShowWindow(SW_SHOWNOACTIVATE) on a minimized window left it
  // parked at -32000,-32000, while the placement form restores it to its
  // normal rectangle without activating it.
  if (McpShowWindowNoActivate(Window, SW_SHOWNOACTIVATE)) {
    ++GMcpWindowRestoreCount;
    // Slate composites on the game thread; one tick gives the restored window a
    // frame to draw before ReadPixels runs, otherwise the capture is blank.
    FSlateApplication::Get().Tick();
    return true;
  }
#endif
  // Every other platform: Slate's own Restore() activates the window, taking
  // the user's focus, so it is left minimized and the caller reports that.
  return false;
}

void MinimizeWindowForMcp(const TSharedRef<SWindow> &Window) {
  if (Window->IsWindowMinimized()) {
    return;
  }
#if PLATFORM_WINDOWS
  // SW_SHOWMINNOACTIVE, not SW_MINIMIZE (what SWindow::Minimize() sends): that one
  // activates the next window in the Z order, so putting the editor away would move
  // the focus of whoever is working beside it. Applied through the window placement,
  // as the restore is.
  if (McpShowWindowNoActivate(Window, SW_SHOWMINNOACTIVE)) {
    return;
  }
#endif
  Window->Minimize();
}

// A launch for an automated session sat in the foreground, rendering flat out, until a caller could minimize it over
// the bridge. The editor adds its main window hidden and shows it, maximized, at the end of startup
// (FMainFrameHandler::ShowMainFrameWindow), which undid a minimize made before that. So this waits until the window is
// on screen, puts it away and keeps it down for 10 s in case startup brings it back. Bounded, because a ticker left
// registered would outlive a Live Coding module unload. A restore made over the bridge ends the hold: one asked for
// 3 minutes after launch was put away again within seconds, while a second one 23 s later stayed up.
void HoldEditorMinimizedAtStartupForMcp() {
  if (!FParse::Param(FCommandLine::Get(), TEXT("McpStartMinimized"))) {
    return;
  }
  const double GiveUpAt = FPlatformTime::Seconds() + 600.0;
  const TSharedRef<double> HoldUntil = MakeShared<double>(0.0);
  FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([GiveUpAt, HoldUntil](float) {
    if (GMcpWindowRestoreCount != 0) {
      return false;
    }
    const double Now = FPlatformTime::Seconds();
    const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
    // The hold starts the first time the window is on screen, down already or not: a window that came up minimized
    // kept this waiting, and the first restore made over the bridge minutes later was put away.
    if (Root.IsValid() && Root->GetNativeWindow().IsValid() && Root->IsVisible()) {
      if (!Root->IsWindowMinimized()) {
        MinimizeWindowForMcp(Root.ToSharedRef());
      }
      if (*HoldUntil == 0.0) {
        *HoldUntil = Now + 10.0;
      }
    }
    return *HoldUntil == 0.0 ? Now < GiveUpAt : Now < *HoldUntil;
  }), 0.25f);
}

static TSet<uint32> GMcpRunsHeld; // by number, so a run ended twice is ended once

void KeepGameGoingForMcp(const bool bOn) {
#if MCP_HAS_SLATE_THROTTLE_OFF
  FSlateThrottleManager::Get().DisableThrottle(bOn);
#endif
}

bool IsEditorRunHeldForMcp() {
  return GMcpRunsHeld.Num() > 0;
}

FMcpEditorRunHold BeginEditorRunForMcp(const bool bDrawn) {
  static uint32 Runs = 0;
  FMcpEditorRunHold Hold;
  Hold.Run = ++Runs;
  GMcpRunsHeld.Add(Hold.Run);
  KeepGameGoingForMcp(true);
  const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
  if (Root.IsValid() && (bDrawn || !MCP_HAS_EDITOR_THROTTLE_VETO)) {
    Hold.bWindowRestored = RestoreWindowForCaptureForMcp(Root.ToSharedRef());
  }
  Hold.RestoreCount = GMcpWindowRestoreCount;
#if !MCP_HAS_EDITOR_THROTTLE_VETO
  UEditorPerformanceSettings *Performance = GetMutableDefault<UEditorPerformanceSettings>();
  Hold.bThrottleWasOn = Performance && Performance->bThrottleCPUWhenNotForeground;
  if (Hold.bThrottleWasOn) {
    Performance->bThrottleCPUWhenNotForeground = false;
  }
#endif
  return Hold;
}

// A film can end before its sampler. Only the first owner snapshots the editor, and only the last restores it.
void SetMcpClockStep(uint32 Owner, double Delta) {
  static TArray<TPair<uint32, double>> Held;
  static bool bFixed = false;
  static double Before = 0.0;
  if (Held.IsEmpty()) {
    if (Delta <= 0.0) {
      if (!Owner) FApp::SetUseFixedTimeStep(false); // explicit set_fixed_delta_time 0
      return;
    }
    bFixed = FApp::UseFixedTimeStep();
    Before = FApp::GetFixedDeltaTime();
  }
  Held.RemoveAll([Owner](const TPair<uint32, double>& Item) { return Item.Key == Owner; });
  if (Delta > 0.0) Held.Emplace(Owner, Delta);
  FApp::SetFixedDeltaTime(Held.IsEmpty() ? Before : Held.Last().Value);
  FApp::SetUseFixedTimeStep(!Held.IsEmpty() || bFixed);
}

void HoldFixedStepForMcp(FMcpEditorRunHold &Hold, double Fps) {
  if (!GMcpRunsHeld.Contains(Hold.Run)) return;
  Hold.bFixedStep = true;
  Hold.FixedFps = FMath::Clamp(Fps, 5.0, 240.0);
  SetMcpClockStep(Hold.Run, 1.0 / Hold.FixedFps);
}

void EndEditorRunForMcp(const FMcpEditorRunHold &Hold) {
  if (!GMcpRunsHeld.Remove(Hold.Run)) return;
  KeepGameGoingForMcp(false);
  if (Hold.bFixedStep) SetMcpClockStep(Hold.Run, 0.0);
  if (Hold.bThrottleWasOn) {
    GetMutableDefault<UEditorPerformanceSettings>()->bThrottleCPUWhenNotForeground = true;
  }
  if (Hold.bWindowRestored && Hold.RestoreCount == GMcpWindowRestoreCount) {
    if (const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow()) {
      MinimizeWindowForMcp(Root.ToSharedRef());
    }
  }
}

void DrawViewportFramesForMcp(FViewport *Viewport, UWorld *World, int32 Frames) {
  for (int32 Frame = 0; Frame < Frames; ++Frame) {
    if (World) {
      World->SendAllEndOfFrameUpdates();
    }
    // Each draw is a frame of its own to the renderer, as the engine's own off-tick draws make it (a reflection
    // capture, a high-resolution screenshot): work the renderer does once a frame, such as a real-time Sky Light's
    // capture of the sky, otherwise runs for the first draw of the engine's frame only, so a sun moved within one
    // call went on lighting the sky it had before.
    ENQUEUE_RENDER_COMMAND(McpDrawnFrame)([](FRHICommandListImmediate &) { ++GFrameNumberRenderThread; });
    Viewport->Draw();
    FlushRenderingCommands();
  }
}

bool PlaceViewCameraForMcp(FEditorViewportClient *Client, const TSharedPtr<FJsonObject> &Payload) {
  Client->SetViewLocation(ExtractVectorField(Payload, TEXT("location"), Client->GetViewLocation()));
  Client->SetViewRotation(ExtractRotatorField(Payload, TEXT("rotation"), Client->GetViewRotation()));
  double Fov = 0.0;
  if (Payload->TryGetNumberField(TEXT("fov"), Fov)) {
    Client->ViewFOV = static_cast<float>(FMath::Clamp(Fov, 5.0, 170.0));
    Client->FOVAngle = Client->ViewFOV;
  }
  return Payload->HasField(TEXT("location")) || Payload->HasField(TEXT("rotation")) || Payload->HasField(TEXT("fov"));
}
