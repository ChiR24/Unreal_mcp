#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class SWindow;
class UGameViewportClient;

namespace McpUiHandlers {

constexpr int32 MaxScreenshotPngBytesForBase64ForMcp = 3 * 1024 * 1024;

FString MakeSafeUiScreenshotFilenameForMcp(
    const TSharedPtr<FJsonObject> &Payload);

FString MakeScreenshotTooLargeMessageForUiMcp(int32 SizeBytes);

void AddViewportDetailsForUiScreenshot(
    const TSharedPtr<FJsonObject> &Resp, UGameViewportClient *ViewportClient,
    const FString &ActiveViewTargetPath, bool bHasPlayerCamera,
    const FVector &ActiveCameraLocation, const FRotator &ActiveCameraRotation,
    float ActiveCameraFov, const FVector2D &RenderedFov);

// game_viewport with includeUI: the play viewport as the player sees it, the widget layer included, PNG-encoded at the
// payload's resolution (McpUiScreenshotWidgetLayer.cpp). False with OutError and OutCode: INVALID_ARGUMENT for a
// resolution the call cannot have, CAPTURE_FAILED when the play view is not on screen or gives no pixels.
bool CaptureGameViewWithUiForMcp(UGameViewportClient *Client, const TSharedPtr<FJsonObject> &Payload,
                                 TArray<uint8> &OutPng, FIntPoint &OutCaptured, FIntPoint &OutTarget, FString &OutError,
                                 FString &OutCode);

// The same picture is read off the screen. True when the running game's window was minimized and has just been put back
// for it, without taking focus: take the picture a few frames later. OutPutAway is the window to minimize again after it.
bool RestoreGameViewForMcp(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<SWindow> &OutPutAway);

// What a picture without includeUI leaves out: a widget of World's that is on screen, told once a Play; empty for none.
FString WidgetsLeftOutForMcp(const UWorld *World);

}
