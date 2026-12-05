#pragma once

#include "CoreMinimal.h"


// What `game_viewport` can and cannot show, said out loud in the receipt.
//
// FViewport::ReadPixels returns the 3D scene render target and nothing else.
// Every widget added with AddToViewport is a Slate widget layered ON TOP of
// that target and composited by the window, so a HUD, a menu, or any UMG at all
// is simply absent from these pixels -- while the receipt used to say nothing
// but "Screenshot captured". Anyone using this capability to check a UI got a
// confidently UI-free image and no hint that a whole layer had been dropped,
// which reads exactly like the UI failing to appear at runtime.
//
// Compositing the Slate layer into this read is NOT an option:
// FSlateApplication::TakeScreenshot hands the renderer a raw pointer to the
// caller's colour array and then asks for a draw. When that draw does not
// happen -- a throttled editor, a window that is not being painted -- the
// request stays registered against an array that has since left scope, and the
// next ordinary Slate paint writes through it and takes the editor down with an
// invalid-shared-pointer assert.
//
// So the plain `game_viewport` read stays scene-only and states its limit.
// includeUI takes the other road, the one full_editor_window has always taken:
// it reads the play viewport widget from its window after a forced redraw of
// that window, only when the widget is on screen, so the request is served by
// that paint (McpUiScreenshotWidgetLayer.cpp).
inline FString McpSceneOnlyCaptureWarning() {
  return FString(
      TEXT("This image is the game viewport render target: the 3D scene plus "
           "whatever an AHUD draws on its canvas. No UMG widget added with "
           "AddToViewport (widget HUD, menu) appears in it, because Slate "
           "composites those over the viewport rather than into it. Do NOT "
           "read an empty-looking UI here as the UI being absent at runtime "
           "-- re-capture with includeUI true to see the play view with its "
           "widget layer."));
}
