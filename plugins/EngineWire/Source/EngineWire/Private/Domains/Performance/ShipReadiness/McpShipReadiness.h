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
struct FProjectDescriptor;

// system_control audit_ship_readiness: whether the project ships on mobile (Android and iOS), console, XR and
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
    TArray<FString> Levels; // each level a package leaves out, as the sentence that says so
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

/** One of Project Settings > Packaging's lists of maps or folders (MapsToCook, DirectoriesToAlwaysCook), read by
 *  reflection: the settings class lives in a module this plugin does not link. */
TArray<FString> PackagingList(const TCHAR* ListName);

/** A level the game goes to by its name alone, which the cook leaves out, and the packages that name it. */
struct FLevelLeftOut
{
    FString Level;
    TArray<FString> NamedIn;
};
/** Those levels of a package told to take Maps, or without any the project's own Maps to cook (McpShipLevels.cpp). */
TArray<FLevelLeftOut> LevelsLeftOut(const TArray<FString>& Maps = TArray<FString>());
/** What to tell of one: where it is named, what the packaged game does, and the fix. */
FString Describe(const FLevelLeftOut& Level);
/** The plugins a game of this project has: those on by default, the project's own, and what these ask for (McpShipPlugins.cpp).
 *  EngineWire asks for its own in the editor alone. What a plugin that is on by default asks for in games counts as default
 *  too, though the engine's own game program, which a project without code gets, has none of it: that game ended at its start.
 *  With one of them turned on in the project itself, the editor's Package menu saw no difference and had no program built. */
TSet<FString> InTheGame(const FProjectDescriptor& Project);
/** The plugins the project's content uses although nothing but EngineWire turns them on: each as the sentence that says what
 *  uses it, that a packaged game goes without it, and the fix. */
TArray<FString> PluginsLeftOut();
/** That sentence for something RequestId saved, for a plugin not Told of yet (it is then); empty when there is none. */
FString SavedForLeftOut(const FString& RequestId, TSet<FString>& Told);
/** The levels LevelsLeftOut finds for the project's own list. */
void ReadLevels(FShipRead& Read);

/** The texts that name one of some levels: its short name, or the part of it before its number, which a graph puts the
 *  number behind. A name that is a plain word (Arena) counts only in a file that opens or streams levels. */
class FLevelTexts
{
public:
    explicit FLevelTexts(const TArray<FName>& Levels);
    /** Adds the levels File, a saved package's bytes, holds a text of: the name whole, or a path that ends in it. */
    void Find(const TArray<uint8>& File, TSet<FName>& OutLevels) const;

private:
    TMap<FString, TArray<FName>> Names;
    TMap<FString, TArray<FName>> Words;
};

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
