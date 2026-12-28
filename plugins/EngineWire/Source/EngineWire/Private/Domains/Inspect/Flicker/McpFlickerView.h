// McpFlickerView.h: the picture find_flicker looks at (McpFlicker.h), and how it is held while it is drawn again and again.
#pragma once

#include "Domains/Inspect/Flicker/McpFlicker.h"

#include "Camera/CameraTypes.h"

class APlayerCameraManager;
class FEditorViewportClient;
class FViewport;
class UGameViewportClient;

namespace McpFlicker
{
struct FPicture
{
    UWorld* World = nullptr;
    FViewport* Viewport = nullptr;
    UGameViewportClient* Game = nullptr;     // the running game's, or
    FEditorViewportClient* Editor = nullptr; // the level viewport's
};

/** The running game's picture, else the level viewport's, first moved to where Payload asks. False with OutError and OutCode. */
bool Take(const TSharedPtr<FJsonObject>& Payload, FPicture& Out, FString& OutError, FString& OutCode);

/** The view as it is drawn in play, for as long as this lives: a level viewport that is not realtime is smoothed another way, and
 *  in a paused game the smoothing stands still with everything else, so nothing would seem to flicker. What moves in the game has
 *  no speed meanwhile: with that of its last frame the smoothing would look for it in a wrong place at every drawing. And each
 *  drawing is told that a sixtieth of a second has passed: the slower the last frame was, the longer the smoothing holds on to
 *  what goes on and off (r.TSR.ShadingRejection.Flickering.AdjustToFrameRate), and a blinking lamp was a steady one on a busy
 *  machine. */
class FAsPlayed
{
public:
    explicit FAsPlayed(const FPicture& In);
    ~FAsPlayed();
    FAsPlayed(const FAsPlayed&) = delete;
    FAsPlayed& operator=(const FAsPlayed&) = delete;
    /** The camera a hair aside, for the next drawing, and where it was in the end: in play it never stands quite still. While it
     *  does, the same of two faces in one plane wins every time, and a wall that flickers at every step looked calm. A hundredth
     *  of a centimetre, a sixteenth of a pixel at a metre, and never the same place again. */
    void Sway();

private:
    void Put(const FVector& Aside);
    FPicture Of;
    bool bMoveable, bEditorView;
    float LastStep, LastRealStep; // of the world's time
    double LastFrame;             // of the editor's, which a level viewport goes by
    APlayerCameraManager* Manager = nullptr;
    FMinimalViewInfo Eye;
    int32 Step = 0;
};
} // namespace McpFlicker
