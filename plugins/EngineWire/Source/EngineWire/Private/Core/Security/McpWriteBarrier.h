#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The last of path confinement: what a path-restricted caller's request changed, whatever named it or named nothing. A
// value it sends is held to its paths before anything runs (the pre-queue gate, McpResolvedPaths, the resolvers), but a
// handler also writes where no value points: the level open in the editor (a spawn, a placed brush, a world setting),
// what an edit spreads to, a default folder. So while such a request runs, every package it marks dirty is judged (an
// actor's by its level's map, wherever its own file is), and its reply waits until its handler has returned
// (McpUndoLedger::HoldUntilReturn). If it changed content outside the caller's paths, the undo steps it left are undone
// as its reply goes, and the reply becomes a refusal that says so. What such a request was not given (the level open in
// the editor when it lies outside the caller's paths, or the editor's windows: McpHandlerUtils::HeldWorld) is noted in
// the same watch, and its reply says why (ExplainWithheld). An unrestricted caller is not watched.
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
	uint32 WithheldBefore = 0;
};

// The refusal a reply becomes: its message, its result (what was undone) and its error code.
using FRefuse = TFunctionRef<void(const FString& Message, const TSharedPtr<FJsonObject>& Result, const FString& Code)>;

// True when RequestId changed content outside its caller's paths: the steps it left are undone (newest first, down to
// the first step it did not make), and Refuse is called with the refusal its reply becomes. Called as its reply is
// sent, once no transaction is open; the record is taken, so a second call answers false.
bool Rollback(const FString& RequestId, FRefuse Refuse);

// True when RequestId was not given the level open in the editor or the editor's windows. A failure says why after the
// handler's own words, and one for want of a world, a level viewport or a Play session (NO_WORLD, NO_VIEWPORT,
// NO_ACTIVE_SESSION and their kin) becomes a PATH_NOT_PERMITTED refusal; any other keeps its code (one the handler
// already refused so is left as it is). A success says it in Result's warnings. Called as its reply is sent; the record
// is taken.
bool ExplainWithheld(const FString& RequestId, bool bSuccess, FString& Message, FString& Code, const TSharedPtr<FJsonObject>& Result);
} // namespace McpWriteBarrier
