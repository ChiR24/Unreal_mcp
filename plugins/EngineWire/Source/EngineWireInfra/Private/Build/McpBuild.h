// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Build distribution: where code builds and shader compiles run. UnrealBuildTool runs compile actions through the
// Unreal Build Accelerator (UBA), locally or on remote helpers a Horde server lends, or through XGE, FASTBuild or SN-DBS;
// the editor sends shader compiles to the best supported distributed build controller (UBA, then XGE, then any other).
// Both read the same UBA/Horde settings: BuildConfiguration.xml files (engine, ProgramData, AppData, LocalAppData,
// Documents, later ones winning), then the Engine ini ([UbaController] Providers naming a [Uba.Provider.Horde...]
// section), then the command line. These are read again here each call, with where each value came from, the way the
// engine resolves them once at start; the Horde server named is asked for its info to see it answers.
// Facts reads the engine and files; the judge is pure.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpBuild
{
// A value and where it came from: the file (XML), INI, CMD, or empty for the default.
struct FSetting
{
	FString Value, Source;
};

struct FController
{
	FString Name;
	bool bSupported = false;
};

struct FFacts
{
	// The BuildConfiguration.xml files looked at, and those that exist and parse.
	TArray<FString> XmlLooked, XmlRead;
	// UnrealBuildTool's executor settings from those files (BuildConfiguration and UnrealBuildAccelerator sections).
	TMap<FString, FSetting> Ubt;
	// The editor's UBA/Horde resolution: Provider, Enabled, Server, Pool, Cluster, ConnectionMode, Encryption, MaxCores, MaxWorkers.
	TMap<FString, FSetting> Horde;
	bool bHordeEnabled = false, bTokenSet = false, bBuildMachine = false;
	bool bUbaPlugin = false, bAllowDistributedShaders = true;
	TArray<FController> Controllers;
	// The controller the shader compiler picks (empty: shaders compile on this machine only).
	FString ShaderController;
	// The Horde server probe.
	bool bProbed = false, bReachable = false;
	int32 HttpStatus = 0;
	FString ServerVersion, ProbeError;
};

/** The settings of one BuildConfiguration.xml text into Facts (later calls override), with Source naming the file; bEditor: the
 *  editor reads this file too (the project's file is UnrealBuildTool's only). False: not a <Configuration> file. */
bool ReadXml(const FString& Text, const FString& Source, bool bEditor, FFacts& Facts);

/** Whether an Enabled value turns a Horde provider on (True, or BuildMachineOnly on a build machine). */
bool EnabledValue(const FString& Value, bool bBuildMachine);

/** Everything but the probe. */
FFacts ReadFacts();

TSharedPtr<FJsonObject> Verify(const FFacts& Facts);

bool HandleVerifyBuildDistribution(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpBuild
