// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Locks/McpLocks.h"

// manage_asset preflight_submit: a change judged before it is submitted, by rule set Resources/Rules/submit.dl on the
// incremental Datalog engine. The reader (McpPreflightRead.cpp) takes the change from the editor's source control
// provider (every file under the content roots marked for add or delete, checked out or changed here, or the packages
// named), each file's state classed as the locks are (McpLocks.h), the asset registry's references of every package
// here, the map each one-file-per-actor package belongs to, and the packages changed in the editor and not saved. For a
// package whose head is not the copy here (changed here, or behind the server), the server's head revision is fetched
// and its import table and soft package references read (McpPreflightHead.cpp), so the rules see the head as the
// server has it. The rules (submit.dl) build the head after the submit and report what it would break that was whole
// before, the change's files others hold or changed, and the blast radius.
namespace McpPreflight
{
/** One package as the rules see it. */
struct FPackage
{
	FString Package;
	McpLocks::FFile File;
	FString Op; // add, edit, delete; empty: not in the change
	bool bLocal = false, bOnServer = false, bModified = false, bDiffers = false, bUnsaved = false;
	TArray<FString> Deps;     // the copy here's references
	TArray<FString> HeadDeps; // the head revision's, when it differs
	bool bHeadRead = false;
	FString HeadWhy;          // why the head was not read
	FString Map;              // the map of a one-file-per-actor package
};

struct FRead
{
	TArray<FString> Roots;
	FString Provider;
	TArray<FPackage> Packages;
	TArray<FString> Unchanged; // named packages with nothing to submit
};

/** The change and everything around it under Roots (content paths), from the provider and the registry. Named: the
 *  packages to judge as the change (empty: every pending file). False with OutCode when the provider is off
 *  (SOURCE_CONTROL_DISABLED) or gives a state for none of the files (SOURCE_CONTROL_UNAVAILABLE), or a named package
 *  has no file under Roots (ASSET_NOT_FOUND). */
bool ReadChange(const TArray<FString>& Roots, const TArray<FString>& Named, FRead& Out, FString& OutWhy, FString& OutCode);

/** For each package that differs, its head revision's package references from the server. */
void ReadHeads(FRead& Read);

/** The package references in a package file: its imported packages and soft package references. False: not a package. */
bool PackageReferences(const FString& Filename, TArray<FString>& Out, FString& OutWhy);

/** The map a one-file-per-actor (or external object) package belongs to: the longest package path Known says exists. */
FString MapOfExternal(const FString& Package, TFunctionRef<bool(const FString&)> Known);

bool HandlePreflightSubmit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPreflight
