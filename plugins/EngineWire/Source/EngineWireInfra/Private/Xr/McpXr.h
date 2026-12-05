// Copyright (c) 2025 EngineWire Contributors
#pragma once

// XR readiness: what a head-mounted display needs from the project. An XR runtime plugin (OpenXR, or a vendor's) must be
// on; stereo must render in one pass (instanced stereo on desktop, mobile multi-view on mobile) or every draw is made
// twice; the view must follow the head (the player pawn's camera locked to the HMD) and nothing may smear the image
// against head motion (motion blur, temporal anti-aliasing), as the XR template and the vendors' comfort guidance set it.
// Facts reads the engine; the judge is pure.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpXr
{
struct FFacts
{
	FString Platform, Pawn, ActiveSystem;
	// Enabled Virtual Reality plugins, and those of them that are XR runtimes (carry an HMD module).
	TArray<FString> XrPlugins, Runtimes;
	bool bHmdConnected = false, bStartInVR = false, bMobile = false, bOneMultiView = false, bOneInstancedStereo = false;
	bool bPawnFound = false;
	TArray<FString> UnlockedCameras;
	// UI a headset does not show: Blueprint calls putting widgets on the screen, a canvas HUD, screen-space widget components.
	TArray<FString> ScreenSpaceUi;
	FString NativeHud; // a C++ HUD class the game mode's HUD is (or is built on): it may draw on the canvas
	int32 BlueprintsScanned = 0;
	FString DeviceProfile;
	bool bDeviceProfileFound = false;
	TMap<FString, FString> SettingSources;
	int32 Cameras = 0, MotionControllers = 0;
	// The settings as the platform's config has them, by variable.
	TMap<FString, FString> Settings;
	double RefreshHz = 90.0;
};

/** The project's Blueprints (under /Game, those using UMG, at most Max) calling AddToViewport or AddToPlayerScreen, as "<package>: <graph> calls <function>". */
TArray<FString> ScreenSpaceCalls(int32 Max, int32& OutScanned);

/** Empty, or what a HUD class draws on its canvas (a Blueprint implementing Receive Draw HUD). OutNativeHud gets the
 *  C++ HUD class below AHUD it is built on, if any: whether that one draws (overrides DrawHUD) cannot be read. */
FString CanvasHud(UClass* Hud, FString* OutNativeHud = nullptr);

FFacts ReadFacts(const FString& Platform, const FString& DeviceProfile, int32 MaxBlueprints);

TSharedPtr<FJsonObject> Verify(const FFacts& Facts);

bool HandleVerifyXr(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureXr(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpXr
