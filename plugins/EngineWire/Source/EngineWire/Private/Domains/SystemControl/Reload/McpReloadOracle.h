// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/DateTime.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// system_control check_reload: what a code reload (Live Coding, hot reload) left wrong in the editor, and its recovery.
// A reload renames each changed class's old version (HOTRELOAD_, LIVECODING_ or, from a Blueprint compile, REINST_) and
// re-instances what used it; what it missed stays an instance of a class the game will never load. Read here: objects
// and level actors of such a stale class (each with the class that replaced it), Blueprints whose parent is stale (they
// compile against the old layout), and modules whose binary on disk was rebuilt after the editor loaded it (the editor
// runs the old code until a reload or a restart; Linux has no Live Coding, so there the reload is a hot reload, whose
// crash in the class registry is prevented by keeping each followed module's old library mapped, McpReloadOracleWatch).
// Every reload is followed as it completes and judged at once; recover re-instances the stale objects with their newer
// classes and re-parents and compiles the Blueprints, as one pass.
namespace McpReloadOracle
{
struct FFinding
{
	/** stale_actor, stale_object, stale_parent, module_rebuilt. */
	FString Kind;
	FString Object;
	FString Class;
	/** The class that replaced Class (empty: none found), or the rebuilt binary for module_rebuilt. */
	FString Newer;
	TWeakObjectPtr<UObject> Target;
	TWeakObjectPtr<UClass> Old;
	TWeakObjectPtr<UClass> New;
};

/** Follows reloads and keeps each loaded module's binary time (the module's startup). */
void Start();
void Stop();

/** True for a class a reload or a Blueprint compile left behind. */
bool IsStale(const UClass* Class);
/** The class that took Stale's place: same name without the reload's prefix, in the same package, not itself stale. */
UClass* NewerOf(const UClass* Stale);

/** Everything stale now. */
TArray<FFinding> Check(bool* OutTruncated = nullptr);
/** Modules whose binary changed on disk since the editor loaded them. */
void RebuiltModules(TArray<FFinding>& Out);
/** Re-instances stale objects and actors with their newer classes, re-parents and compiles Blueprints; what it did. */
int32 Recover(const TArray<FFinding>& Findings, TArray<FString>& OutNotes);

/** The reloads seen this session, newest last, each with what was stale right after it. */
TArray<TSharedPtr<FJsonValue>> Reloads();

/** One of them, as it is kept. */
struct FReload
{
	FDateTime At;
	FString Reason;
	TArray<FFinding> Stale;
	uint64 Frame = 0;
};
/** The row a reload goes in: Rows' last when it is the one already there (bSame), else a new one. The oldest past 32 go. */
FReload& BeginRow(TArray<FReload>& Rows, bool bSame);

TSharedPtr<FJsonObject> ToJson(const FFinding& Finding);

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpReloadOracle
