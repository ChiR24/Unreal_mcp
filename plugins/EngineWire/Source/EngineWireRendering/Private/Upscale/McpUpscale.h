// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Upscalers: the engine's own (TSR, TAA, FXAA, MSAA, none: r.AntiAliasingMethod) and the vendors' (DLSS, FSR, XeSS,
// plugins found by their console variables), the screen percentage they upscale from, and what makes them smear or
// do nothing: a second upscaler at once, a low resolution with no temporal upscaler, MSAA on the deferred renderer,
// World Position Offset with no velocity for it, a vendor upscaler with no temporal pass to replace. The judge is pure;
// McpUpscaleState.cpp reads and sets the engine.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

namespace McpUpscale
{
// r.AntiAliasingMethod's values.
enum EMethod : int32 { MethodNone = 0, MethodFxaa = 1, MethodTaa = 2, MethodMsaa = 3, MethodTsr = 4 };
FString MethodName(int32 Method);

// A vendor upscaler: present when its plugin is loaded (its enable variable exists), active when that variable is on.
struct FVendor
{
	FString Name, EnableVar, QualityVar;
	bool bPresent = false, bEnabled = false, bPluginEnabled = false;
};

struct FFacts
{
	int32 Method = MethodTsr, ProjectMethod = -1, MsaaCount = 4, DynamicResMode = 0;
	bool bForwardShading = false, bScreenPercentageAuto = false;
	double ScreenPercentage = 100.0, DynamicResMin = 50.0, DynamicResMax = 100.0, HistoryPercentage = 100.0;
	// r.Velocity.EnableVertexDeformation and r.VelocityOutputPass: Auto (2) is on unless velocity is written after the
	// base pass (2).
	int32 VertexVelocity = 2, VelocityPass = 0;
	TArray<FVendor> Vendors;
	int32 WpoPrimitives = 0;
	TArray<FString> WpoAt;
	FIntPoint Output = FIntPoint(1920, 1080);
};

bool VertexVelocityOn(const FFacts& Facts);
/** verdict, problems, notes and the setup as read: method, screen percentage, the input resolution, vendors. */
TSharedPtr<FJsonObject> Verify(const FFacts& Facts);
/** The screen percentage a quality mode renders at for an upscaler (XeSS names its modes by other ratios); < 0 for a
 *  mode it has no name for. */
double ModePercentage(const FString& Upscaler, const FString& Mode);
/** The value an FSR or XeSS quality variable takes for a mode, or -1. */
int32 VendorQuality(const FString& Vendor, const FString& Mode);

FFacts ReadFacts(UWorld* World, const FIntPoint& Output);
/** Sets a console variable at no lower priority than it already holds; false when it is missing or did not take. */
bool SetVar(const TCHAR* Name, const FString& Value);

bool HandleVerifyUpscaler(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureUpscaler(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpUpscale
