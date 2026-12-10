#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The last of path confinement: what a path-restricted caller's request changed, whatever named it or named nothing. A
// value it sends is held to its paths before anything runs (the pre-queue gate, McpResolvedPaths, the resolvers), but a
// handler also writes where no value points: the level open in the editor (a spawn, a placed brush, a world setting),
// what an edit spreads to, a default folder. So while such a request runs, every package it marks dirty is judged (an
// actor's by its level's map, wherever its own file is), and its reply waits until its handler has returned
// (McpUndoLedger::HoldUntilReturn). If it changed content outside the caller's paths, the undo steps it left are undone
// as its reply goes, and the reply becomes a refusal that says so. An unrestricted caller is not watched.
namespace McpWriteBarrier
{
// Watches the active request (McpCapabilityPrincipal::ActiveRequestPrincipal) while alive, when its caller is
// path-restricted. Game thread; open it after the caller's scope, inside the undo ledger's bracket.
struct FScope
{
	explicit FScope(const FString& RequestId);
	~FScope();
	FScope(const FScope&) = delete;
	FScope& operator=(const FScope&) = delete;

private:
	bool bWatching = false;
};

// The refusal a reply becomes: its message, its result (what was undone) and its error code.
using FRefuse = TFunctionRef<void(const FString& Message, const TSharedPtr<FJsonObject>& Result, const FString& Code)>;

// True when RequestId changed content outside its caller's paths: the steps it left are undone (newest first, down to
// the first step it did not make), and Refuse is called with the refusal its reply becomes. Called as its reply is
// sent, once no transaction is open; the record is taken, so a second call answers false.
bool Rollback(const FString& RequestId, FRefuse Refuse);
} // namespace McpWriteBarrier
