// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Ship-readiness for a target platform, judged as its cook would see the project. A platform renders through the shader
// platforms it targets (Android: Vulkan ES3.1 and OpenGL ES3.1, say), each with its own feature set in the engine's
// data-driven shader platform table (Nanite, Lumen, virtual shadow maps, ray tracing, its feature level). The project's
// renderer settings are read through that platform's own config hierarchy, so a Lumen project whose mobile target cannot
// run Lumen is caught, and every material the level uses is compiled for each targeted shader platform the way the cook
// compiles it (an FMaterialResource cached for that platform), so a material that only fails on mobile fails here.
// Facts reads the engine; the judge is pure.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpPlatform
{
// One shader platform the platform has: what the engine's table says it supports.
struct FShaderTarget
{
	FString Name, Format, FeatureLevel;
	bool bTargeted = false, bCanCompile = false, bMobile = false, bNanite = false, bLumen = false, bVirtualShadows = false, bRayTracing = false;
	bool bInstancedStereo = false, bMultiView = false;
};

// One material compiled for one shader platform.
struct FCompiled
{
	FString Material, Target;
	TArray<FString> Errors;
	bool bFinished = false;
	int32 Samplers = -1, PixelSamples = 0, VertexSamples = 0, PixelInstructions = 0;
};

struct FFacts
{
	FString Platform, SdkDocs, DeviceProfile;
	bool bDeviceProfileFound = false;
	// Where each setting came from: deviceProfile, config or default.
	TMap<FString, FString> SettingSources;
	bool bTargetPlatform = false, bSdkInstalled = false, bBuiltLighting = false, bMaterialsChecked = false;
	TArray<FShaderTarget> Targets;
	// The renderer settings as the platform's config has them (r.DynamicGlobalIlluminationMethod...), by variable.
	TMap<FString, FString> Settings;
	TArray<FString> NaniteMeshes;
	int32 NaniteFallbackTriangles = 0;
	TArray<FCompiled> Materials;
};

/** Drops the other platforms' cached configs, so the next read sees ini lines written since (the engine does so after its own settings edits). */
void RereadPlatformConfigs();

/** The device profiles of a platform (DeviceType), by name. */
TArray<FString> DeviceProfilesOf(const FString& Platform);

/** The console variables a device profile of the platform runs with, as the engine emulates them (empty profile: the platform's base one, named after it). False: no such profile of the platform. */
bool ProfileSettings(const FString& Platform, FString& InOutProfile, TMap<FString, FString>& OutCVars);

/** A renderer setting as the device profile runs it, else the platform's config hierarchy has it, else the variable's engine default (its value now on an engine that keeps no default); OutSource says which (deviceProfile, config, default, current). */
FString PlatformSetting(const FString& Platform, const TCHAR* Variable, const TMap<FString, FString>* Profile = nullptr, FString* OutSource = nullptr);

/** The platform's shader platforms and whether the project targets each (the editor's target platform, else its preview platforms' switches). Empty: no such platform. */
TArray<FShaderTarget> ShaderTargets(const FString& Platform, bool& bOutTargetPlatform);

/** Everything but the materials: targets, settings (through the device profile), the level's Nanite meshes. bFound false: no such platform. */
FFacts ReadFacts(const FString& Platform, const FString& DeviceProfile, bool& bFound);

TSharedPtr<FJsonObject> Verify(const FFacts& Facts);

bool HandleVerifyPlatform(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPlatform
