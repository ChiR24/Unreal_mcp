#include "Domains/Ui/McpUiScreenshotSupport.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Layout/WidgetPath.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace McpUiHandlers {

bool RestoreGameViewForMcp(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<SWindow> &OutPutAway)
{
    const TCHAR *const Marker = TEXT("_windowRestoredForCapture");
    UWorld *World = GetJsonBoolField(Payload, TEXT("includeUI"), false) ? McpHandlerUtils::GetPlayWorld() : nullptr;
    UGameViewportClient *Client = World ? World->GetGameViewport() : nullptr;
    const TSharedPtr<SViewport> ViewWidget = Client ? Client->GetGameViewportWidget() : nullptr;
    const TSharedPtr<SWindow> Window = ViewWidget.IsValid() ? FSlateApplication::Get().FindWidgetWindow(ViewWidget.ToSharedRef()) : nullptr;
    if (!Window.IsValid())
    {
        return false;
    }
    const bool bAgain = Payload->HasField(Marker);
    if (RestoreWindowForCaptureForMcp(Window.ToSharedRef()) && !bAgain)
    {
        Payload->SetBoolField(Marker, true);
        return true;
    }
    OutPutAway = bAgain ? Window : nullptr;
    return false;
}

// The game view as the player sees it: the play viewport widget read back from its window after Slate has composited
// the widget layer (every UMG widget added with AddToViewport) over the scene. The same window read as the
// full_editor_window capture, redrawn first so the screenshot request is served by this paint, then kept to the play
// viewport's own rectangle, so no editor panel is in it.
bool CaptureGameViewWithUiForMcp(UGameViewportClient *Client, const TSharedPtr<FJsonObject> &Payload,
                                 TArray<uint8> &OutPng, FIntPoint &OutCaptured, FIntPoint &OutTarget, FString &OutError,
                                 FString &OutCode)
{
    OutCode = TEXT("CAPTURE_FAILED");
    const TSharedPtr<SViewport> ViewWidget = Client ? Client->GetGameViewportWidget() : nullptr;
    FSlateApplication &Slate = FSlateApplication::Get();
    const TSharedPtr<SWindow> Window = ViewWidget.IsValid() ? Slate.FindWidgetWindow(ViewWidget.ToSharedRef()) : nullptr;
    FWidgetPath Path;
    // Slate's own screenshot asserts on a widget no window shows (a play view behind another tab, a minimised window).
    if (!Window.IsValid() || !Window->IsVisible() || Window->IsWindowMinimized() || !Slate.GeneratePathToWidgetUnchecked(ViewWidget.ToSharedRef(), Path))
    {
        OutError = TEXT("The play viewport is not on screen (hidden behind another tab, or its window is minimised and could not be put "
                        "back without taking focus), so its widget layer cannot be read: bring it to the front, or capture without "
                        "includeUI for the scene alone.");
        return false;
    }
    if (Client->Viewport && IsInGameThread() && !IsInRenderingThread())
    {
        Client->Viewport->Draw(false);
    }
    Slate.ForceRedrawWindow(Window.ToSharedRef());
    TArray<FColor> Bitmap;
    FIntVector Size;
    if (!Slate.TakeScreenshot(ViewWidget.ToSharedRef(), Bitmap, Size) || Bitmap.Num() == 0 || Size.X <= 0 || Size.Y <= 0)
    {
        // A window that came up minimised passes the check above and has a viewport of no size.
        OutError = TEXT("The play viewport has not been drawn (its window came up minimised, or no frame has run since), so there are "
                        "no pixels to read: bring the window back with control_editor restore_editor_window and let a frame run "
                        "(set_game_speed step_frame while paused), or capture without includeUI for the scene alone.");
        return false;
    }
    for (FColor &Pixel : Bitmap)
    {
        Pixel.A = 255;
    }
    OutCaptured = FIntPoint(Size.X, Size.Y);
    OutTarget = OutCaptured;
    if (!ResolveScreenshotResolutionForMcp(Payload, OutCaptured, OutTarget, OutError))
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    if (OutTarget != OutCaptured && Bitmap.Num() >= OutCaptured.X * OutCaptured.Y)
    {
        TArray<FColor> Resampled;
        ResampleBitmapForMcp(Bitmap, OutCaptured, Resampled, OutTarget);
        Bitmap = MoveTemp(Resampled);
    }
    else
    {
        OutTarget = OutCaptured;
    }
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(OutTarget.X, OutTarget.Y, TArrayView64<const FColor>(Bitmap.GetData(), Bitmap.Num()), Png);
    OutPng = TArray<uint8>(Png.GetData(), static_cast<int32>(Png.Num()));
    if (OutPng.Num() == 0)
    {
        OutError = TEXT("Failed to encode the play view as PNG");
        return false;
    }
    return true;
}

}
