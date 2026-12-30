// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/Scene.h"
#include "Foundation/Image/McpFlip.h"

class UWorld;

// Looks: how a view of the level renders, kept as a baseline and compared later with FLIP (Foundation/Image/McpFlip.h),
// so a change that alters what a player would see is caught and placed (where on the frame, which actor is there) while
// one that does not change the picture passes. A baseline is a converged scene capture from a camera actor or a pose,
// either what the player sees (ldr: the final colour after tone mapping and post, judged with LDR-FLIP) or the scene's
// light before the tone mapper (hdr: linear scene colour, judged with HDR-FLIP over the reference's exposure range). It
// is kept under the project's Tests/EngineWire/Looks as <name>.exr (32-bit float RGBA, so nothing is quantised) and
// <name>.json (the view, the source, the level and the engine that made it).
namespace McpLook
{
enum class ESource : uint8
{
    Ldr,
    Hdr
};

struct FView
{
    FVector Location = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
    float Fov = 90.f;             // degrees across
    FIntPoint Size = FIntPoint(512, 288);
    ESource Source = ESource::Ldr;
    FString Camera;               // the camera actor it was taken from, empty for a pose
    bool bPostProcess = false;    // the camera's own post-process settings, applied as a player looking through it sees
    FPostProcessSettings PostProcess;
    float PostProcessWeight = 0.f;
};

/** "ldr" (or empty) or "hdr", in any case; false for anything else. */
ENGINEWIRE_API bool ParseSource(const FString& Text, ESource& Out);

/** The baseline folder: <project>/Tests/EngineWire/Looks. */
FString BaselineFolder();

/** A look is kept when both its image (.exr) and its record (.json) are in the baseline folder: one without the other is
 *  a capture that failed halfway, which a new capture may replace without replace true. */
bool IsLookKept(const FString& Name);

/** The scalability levels this editor draws at, by variable ("sg.ShadowQuality" 0): a look is kept with them, and a packaged
 *  game held against it is drawn at the same. The resolution's is left out, as a look is drawn at its full size. */
ENGINEWIRE_API TMap<FString, int32> QualityLevels();

/** A baseline name is letters, digits, '_' and '-', 1-64 characters. */
ENGINEWIRE_API bool ValidName(const FString& Name, FString& OutError);

/** The view of the camera actor Name (label, name or path) in World as it is now: a UCameraComponent's place, turn,
 *  field of view and post-process settings, or, for "player" while Play runs, the first player's camera. Size keeps
 *  Width and takes the camera's aspect ratio when it constrains one, else Aspect. */
bool CameraView(UWorld* World, const FString& Name, int32 Width, double Aspect, FView& Out, FString& OutCode, FString& OutError);

/** The view as a payload gives it (camera, or location/rotation/fov, else the level viewport's camera), at width
 *  (64-2048, default 512) and source ("ldr" or "hdr"). */
bool ReadView(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FView& Out, FString& OutCode, FString& OutError);

/** Real seconds one capture (CaptureSettled with every frame it draws, or one frame's sky) waits for the pipelines the
 *  scene asked for to precache on worker threads: the game thread is held while it waits. */
constexpr double BuildWaitSeconds = 120.0;

/** Renders View in World and returns its pixels (Size.X * Size.Y, row major): the capture keeps its view state and is
 *  drawn WarmupFrames times before the one read, so temporal anti-aliasing, eye adaptation and volumetric fog have the
 *  history a camera there would have. Building is waited for until Deadline (FPlatformTime::Seconds); bOutBuildCut true
 *  when pipelines were still precaching then, so the frame may miss what they draw. Empty when the editor cannot render
 *  (-nullrhi). */
TArray<FLinearColor> Capture(UWorld* World, const FView& View, int32 WarmupFrames, double Deadline, bool& bOutBuildCut);

/** Captures World's real-time sky light (if it has one) at the world's time now, by drawing one frame of View as a game
 *  would (a scene capture never updates it): the frames of a look drawn after it in the engine frame are lit by that
 *  sky. The engine captures the sky at most once an engine frame, in the first view family drawn in it. */
bool CaptureSkyLight(UWorld* World, const FView& View);

/** Finishes what World's scene has asked the editor to build (shaders, compiled assets, pipelines, streaming) so a
 *  frame drawn next draws it whole, waiting for pipelines to precache until Deadline (FPlatformTime::Seconds) at most;
 *  true when anything was still being built. bOutBuildCut true when pipelines were still precaching at Deadline. */
bool FinishBuilding(UWorld* World, double Deadline, bool& bOutBuildCut);

/** Asks the next engine frame to capture the sky light at the held instant once the worlds have ticked, before the editor
 *  draws its viewports (McpLookFrameSky.cpp); FrameSkyCaptured is true for the rest of that frame. Nothing when bAsk is
 *  false (a runner asks a frame ahead only when its next frame judges a look). */
void RequestFrameSky(bool bAsk = true);
bool FrameSkyCaptured();

/** For a look drawn as a runner goes (a script, a Play test, a playtest leg, explore), not as a call: true when it may be
 *  drawn in this engine frame (the frame captured the sky for it, or the editor cannot render and the look says so);
 *  else the sky is asked of the next frame (RequestFrameSky), and the runner draws the look then. */
bool LookFrameReady();

/** Whether a call of Tool with Payload draws a look (inspect capture_look, diff_look, capture_views and compile_store_shots), or is given one
 *  to draw as it runs (a string anywhere in Payload naming looksLike, capture_look, diff_look or capture_views). */
bool DrawsLook(const FString& Tool, const TSharedPtr<FJsonObject>& Payload);

/** Default frames drawn before the one read. */
constexpr int32 DefaultWarmupFrames = 8;

/** A frame of the view once it has settled: the view captured again until two captures in a row differ by a mean FLIP
 *  of at most SettledResidual (McpLookSettle.cpp), at most MaxSettleCaptures times, all within one BuildWaitSeconds of
 *  waiting for pipelines. Pixels is the last capture; Residual the mean FLIP between the last two (-1 after one
 *  capture); bSettled false when it never settled or the wait ran out, NotSettledWhy then saying which. */
struct FSettledCapture
{
    TArray<FLinearColor> Pixels;
    double Residual = -1.0;
    int32 Captures = 0;
    int32 NonFinitePixels = 0;
    bool bSettled = false;
    FString NotSettledWhy;
    bool Complete(FIntPoint Size) const {
        return bSettled && NotSettledWhy.IsEmpty() && NonFinitePixels == 0 && Size.X > 0 && Size.Y > 0 &&
            int64(Size.X) * Size.Y == Pixels.Num() && !Pixels.ContainsByPredicate([](const FLinearColor& P) {
                return !FMath::IsFinite(P.R) || !FMath::IsFinite(P.G) || !FMath::IsFinite(P.B) || !FMath::IsFinite(P.A);
            });
    }
};
constexpr double SettledResidual = 0.01;
constexpr int32 MaxSettleCaptures = 4;
ENGINEWIRE_API FSettledCapture CaptureSettled(UWorld* World, const FView& View, int32 WarmupFrames, double PixelsPerDegree);

ENGINEWIRE_API bool Save(const FString& Name, const FView& View, const TArray<FLinearColor>& Pixels, UWorld* World, int32 WarmupFrames, bool bReplace,
          FString& OutPath, FString& OutCode, FString& OutError);

bool Load(const FString& Name, FView& OutView, TArray<FLinearColor>& OutPixels, TSharedPtr<FJsonObject>& OutMeta, FString& OutCode,
          FString& OutError);

/** Removes the kept look Name (its .exr and .json, whichever are there): false with OutCode INVALID_ARGUMENT,
 *  LOOK_NOT_FOUND (neither is) or DELETE_FAILED. OutRemoved the files removed. */
ENGINEWIRE_API bool Delete(const FString& Name, TArray<FString>& OutRemoved, FString& OutCode, FString& OutError);

/** How far a frame is viewed: the reference display (0.7 m from a 0.7 m wide, 3840 pixel screen, 67 pixels per degree)
 *  with the frame filling its width, unless the payload says otherwise: ppd, or viewing {distanceM, displayWidthPx,
 *  displayWidthM}, or ppdFrom "fov" (the frame seen at the field of view it was rendered with). Each of the three sets
 *  it alone: two of them together are refused (ppd with any ppdFrom, viewing with ppdFrom "fov"). */
ENGINEWIRE_API bool ReadPixelsPerDegree(const TSharedPtr<FJsonObject>& Payload, const FIntPoint& Size, float Fov, double& OutPpd, FString& OutError);

/** FLIP of Test against Reference as Source says (LDR-FLIP for ldr, HDR-FLIP with Tone for hdr). */
bool Compare(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, ESource Source,
             double Ppd, McpFlip::ETone Tone, McpFlip::FResult& Out, FString& OutError);

/** The reply block of a comparison: mean, weighted median and quartiles, p95, p99, max, the share of pixels above 0.1,
 *  0.25 and 0.5, the regions above RegionThreshold with the actor drawn at each (traced through View in World when
 *  World is given), and the exposure range for HDR. */
TSharedPtr<FJsonObject> Report(const McpFlip::FResult& Result, UWorld* World, const FView* View, float RegionThreshold);

/** Writes the magma error map as a PNG; false with OutError when it cannot. */
bool WriteErrorMap(const FString& AbsolutePath, const McpFlip::FResult& Result, FString& OutError);

/** Writes a capture beside its error map (PNG for ldr, EXR for hdr) for a person to look at. */
bool WriteCapture(const FString& AbsolutePathNoExtension, const TArray<FLinearColor>& Pixels, const FIntPoint& Size, ESource Source,
                  FString& OutPath, FString& OutError);

/** The most pixels an image read for comparison may hold (4096 x 4096): each costs 16 bytes read and more than 15 floats
 *  in FLIP, all on the game thread. */
constexpr int64 MaxImagePixels = int64(4096) * 4096;
/** Whether an image of Width x Height may be read for comparison (counted in 64 bits); OutError says why not. */
ENGINEWIRE_API bool ImageSizeAllowed(int64 Width, int64 Height, FString& OutError);

/** Reads an image file into linear floats: PNG, JPEG, BMP, TGA as display-encoded values in [0, 1], EXR as stored.
 *  OutCode: SOURCE_NOT_FOUND (unreadable, not an image), IMAGE_TOO_LARGE (refused from its header, before its pixels are
 *  decoded: ImageSizeAllowed). */
bool ReadImage(const FString& AbsolutePath, TArray<FLinearColor>& OutPixels, FIntPoint& OutSize, bool& bOutFloat, FString& OutCode, FString& OutError, const FString& Digest = FString());

/** The looksLike assertion: what the camera Camera sees in World now ("pose": the view the look was kept at, when no actor
 *  is so named), against baseline Baseline; ok when the mean FLIP
 *  error is at most Threshold. OutActual says the mean and where the largest difference is. bOutUnknown when it cannot
 *  be judged (no baseline, no camera, the editor cannot render). */
bool JudgeLooksLike(UWorld* World, const FString& Camera, const FString& Baseline, double Threshold, FString& OutActual, bool& bOutUnknown,
                    TSharedPtr<FJsonObject>& OutNextCall);

/** View (at the baseline's size and source) drawn settled in World and judged against Reference with FLIP: true when the
 *  mean is at most Threshold. OutActual says the mean and where the largest difference is, around which actor; OutMean
 *  the mean. bOutUnknown when no frame could be judged (OutActual says why). */
bool JudgeFrame(UWorld* World, const FView& View, const TArray<FLinearColor>& Reference, const FString& Baseline, double Threshold,
                FString& OutActual, bool& bOutUnknown, double& OutMean, double RegionShare = -1.0);

/** Whether a FLIP comparison is a changed look: its mean above Threshold, or one connected area of perceptible
 *  difference (error above 0.5) covering at least RegionShare of the frame (DefaultRegionShare when below 0), so a
 *  small object that enters the view fails though the mean over the whole frame stays low. OutWhy: that area's
 *  share and box, said in words ("" when none). */
bool LookChanged(const McpFlip::FResult& Result, double Threshold, double RegionShare, FString* OutWhy = nullptr);

/** A kept look judged as a visual regression check (McpLookRegressions.cpp). */
struct FKeptVerdict
{
    FString Name;
    FString Verdict; // same, changed or unknown
    FString Actual;  // the mean and where the largest difference is, or why it could not be judged
    double Mean = -1.0;
};

/** Visual regressions: the looks kept for World's level (as its .json names it; only those in Names when it is not
 *  empty, a name with no look kept, kept for another level, or whose image cannot be read being unknown with why, as is
 *  a look of this level whose image cannot be read), each drawn now as diff_look draws it by default (its camera as that
 *  stands now, else the pose it was kept at) and judged against Threshold (DefaultThreshold when 0 or less), in name
 *  order. Empty when the level has no kept look. Under -nullrhi each is unknown. */
TArray<FKeptVerdict> JudgeKeptLooks(UWorld* World, double Threshold, const TArray<FString>& Names, double RegionShare = -1.0);

/** The audits' looks check, as Payload asks it (lookNames, lookThreshold): JudgeKeptLooks as a reply block {judged,
 *  changed, unknown, threshold, looks[{name, verdict, mean, actual}]}; OutChanged the changed ones. */
ENGINEWIRE_API TSharedPtr<FJsonObject> KeptLooksBlock(UWorld* World, const TSharedPtr<FJsonObject>& Payload, TArray<FKeptVerdict>& OutChanged);

/** The mean FLIP error looksLike allows when the assertion gives no within. */
constexpr double DefaultThreshold = 0.05;
/** The share of the frame one area of perceptible difference may cover before the look counts as changed. */
constexpr double DefaultRegionShare = 0.005;
} // namespace McpLook
