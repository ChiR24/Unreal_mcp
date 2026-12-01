// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UTexture;
class UTextureLODSettings;
class UWorld;

// system_control audit_ship_readiness (T008): whether the project ships on mobile (Android and iOS), console, XR and
// WebGPU. The readers export the project's configuration per platform, its plugins, what the loaded level draws and
// how its input maps, as facts; rule set ship_readiness (Resources/Rules/ship_readiness.dl) judges them against each
// platform's requirements. This engine has no WebGPU RHI: WebGPU is judged against the W3C WebGPU default limits.
namespace McpShipReadiness
{
/** What the readers found, as facts, and what the findings name: the textures, materials, meshes and actions by index. */
struct FShipRead
{
    McpDatalog::FFactSet Facts;
    TArray<FString> Textures;
    TMap<FString, TArray<int32>> TextureSides; // per platform, as it cooks there
    TArray<FString> Materials;
    TArray<int32> MaterialTextures;
    TArray<FString> Meshes;
    TArray<int64> MeshBytes;
    TArray<FString> Actions;
    TMap<FString, FString> Settings; // scope.key: the value read, for the sentences
};

/** The platforms the audit judges, in this order. */
extern const TCHAR* const Platforms[4];

/** Each platform's configuration (Android and iOS settings, the Android renderer, the default renderer, packaging,
 *  the project) and the plugins it needs (McpShipReadinessRead.cpp). */
void ReadSettings(FShipRead& Read);
/** The input actions the project's mapping contexts map, each with whether a gamepad key maps it. */
void ReadInput(FShipRead& Read);
/** What World draws: each texture's side as mobile and WebGPU cook it, each material's textures, each mesh's largest buffer, the Nanite
 *  meshes (McpShipReadinessContent.cpp). */
void ReadContent(UWorld* World, FShipRead& Read);

/** The longest side Texture cooks to under Settings, a platform's device profile's texture LOD settings: its source
 *  held to its maximum texture size, less the mips the cook strips. Null Settings strips none. */
int32 CookedSide(const UTexture& Texture, const UTextureLODSettings* Settings);

/** The engine's own texture LOD groups, which a platform with no profile of its own (WebGPU) cooks with: the
 *  GlobalDefaults device profile's, else (an engine with no such profile) the TextureLODSettings defaults it reads. */
const UTextureLODSettings* EngineTextureSettings();

/** The audit of World for the platforms Asked; null with OutError when the rule set does not run. */
TSharedPtr<FJsonObject> Audit(UWorld* World, const TArray<FString>& Asked, FString& OutMessage, FString& OutError);

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpShipReadiness
