// Shared screenshot downscaling for every capture surface.
//
// Three handlers capture pixels — the editor viewport, the full Slate window,
// and the game viewport — and each declares a `resolution` parameter. Keeping
// the implementation here means a fix to one is a fix to all three, rather than
// the previous state where the parameter was honoured by none of them.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

/**
 * Resolve the payload's "resolution" into the size this capture should encode at.
 *
 * The capture is a resample of one already-rendered frame, not a re-render, so
 * the requested WxH is treated as a bounding box: the aspect ratio is preserved
 * and a box at least as large as the source is a no-op rather than an upscale.
 *
 * Returns false and fills OutError only when "resolution" is present but
 * malformed. An absent resolution keeps the source size for a file-only capture
 * and fits McpInlineScreenshotBox for one whose image is handed back inline.
 */
bool ResolveScreenshotResolutionForMcp(const TSharedPtr<FJsonObject> &Payload,
                                       FIntPoint SourceSize, FIntPoint &OutSize,
                                       FString &OutError);

/**
 * Fit SourceSize inside a "WxH" box: aspect kept, never enlarged. An empty Resolution keeps SourceSize. Returns false
 * and fills OutError when Resolution is not WxH with positive numbers. ResolveScreenshotResolutionForMcp ends here;
 * a reader that takes only a WxH box (system_control read_output_file) calls it with that box alone.
 */
bool FitInsideResolutionForMcp(const FString &Resolution, FIntPoint SourceSize,
                               FIntPoint &OutSize, FString &OutError);

/**
 * Whether the capture hands its PNG back inline (returnBase64, true unless the
 * caller says false). A caller on the far side of the bridge is usually a model
 * that cannot open the saved file, so a plain "take a screenshot" must show it.
 */
bool McpScreenshotReturnsImage(const TSharedPtr<FJsonObject> &Payload);

/** keepFile false and returnBase64 false: the picture would go nowhere. The screenshot handlers refuse it before a
 *  window is restored or a frame drawn. */
bool McpScreenshotGoesNowhere(const TSharedPtr<FJsonObject> &Payload);

/** The box an inline image fits when no resolution was asked for: a native
 *  2580x1460 editor window is ~2 MB of PNG and can pass the 3 MB base64 cap
 *  once busy, while 1600x900 stays well under it. */
constexpr const TCHAR *McpInlineScreenshotBox = TEXT("1600x900");

/** Area-average resample of a BGRA bitmap. Alpha is forced opaque (a capture's alpha is not coverage), unless
 *  bKeepAlpha: then alpha is averaged too and each colour weighted by its alpha, so a clear pixel's hidden colour
 *  does not bleed into an edge. */
void ResampleBitmapForMcp(const TArray<FColor> &SrcBitmap, FIntPoint SrcSize,
                          TArray<FColor> &OutBitmap, FIntPoint DstSize,
                          bool bKeepAlpha = false);

/**
 * The directory a capture is saved in: the payload's "path" (a directory inside
 * the project, relative to it or absolute) or DefaultDir when none was given.
 * Every capture surface declares "path"; the editor ones used to ignore it and
 * always wrote to Saved/Screenshots. False with OutError for a path that is
 * absolute outside the project or climbs out of it.
 */
bool ResolveScreenshotDirectoryForMcp(const TSharedPtr<FJsonObject> &Payload,
                                      const FString &DefaultDir, FString &OutDir,
                                      FString &OutError);

/** Shader compile jobs still outstanding (GShaderCompilingManager); 0 when none, or when there is no manager. */
int32 McpShaderJobsRemaining();

/** Meshes, textures and the other assets still building, shaders aside. */
int32 McpAssetBuildsRemaining();

/**
 * A reply that read a frame of the level viewport (describe_view, analyze_view, audit_materials) gets a warning while
 * shader jobs or asset builds (meshes, textures: FAssetCompilingManager) are still running: until they finish a
 * material draws as the engine's stand-in, and a mesh still building may be missing or coarse (a water body whose mesh
 * is still building is left out of the water), so the frame is not the final one. Nothing when all is built.
 */
void McpWarnFrameStillBuilding(const TSharedPtr<FJsonObject> &Resp);

/** The longest a waitForShaders capture waits: the bridge's client gives up on a call at 30 s. */
constexpr double McpShaderWaitMaxSeconds = 25.0;

/**
 * Puts shadersCompiling (the outstanding shader jobs) on a capture or editor-state reply and, while some are, a
 * warning: surfaces they cover are drawn with the engine's default material (black foliage, grey ground), which
 * nothing in the picture says. A wait McpDeferForShaderCompile ran is reported as shaderWait. While meshes or textures
 * are still building it also puts assetsBuilding (their count) and a warning of its own. Payload is the capture's; null
 * for an editor-state reply, which gets the counts and no warning: no picture is taken there.
 */
void McpAddShaderCompileState(const TSharedPtr<FJsonObject> &Resp,
                              const TSharedPtr<FJsonObject> &Payload);

/**
 * waitForShaders: when the payload asks for it and shaders are compiling, polls on the core ticker (the game
 * thread keeps running, which is what lets the compiling finish) for at most McpShaderWaitMaxSeconds, then calls
 * Resume with the payload carrying shaderWait {waitedSeconds, jobsLeft, timedOut}. True when it deferred: the
 * caller returns at once and Resume captures. False when the capture should go ahead now (not asked for,
 * nothing compiling, or already waited).
 */
bool McpDeferForShaderCompile(const TSharedPtr<FJsonObject> &Payload,
                              TFunction<void(const TSharedPtr<FJsonObject> &)> Resume);
