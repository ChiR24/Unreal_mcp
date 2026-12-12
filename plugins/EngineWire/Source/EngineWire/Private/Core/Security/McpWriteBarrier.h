#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The last of path confinement: what a path-restricted caller's request changed, whatever named it or named nothing. A
// value it sends is held to its paths before anything runs (the pre-queue gate, McpResolvedPaths, the resolvers), but a
// handler also writes where no value points: the level open in the editor (a spawn, a placed brush, a world setting),
// what an edit spreads to, a default folder. So while such a request runs, every package it marks dirty is judged (an
// actor's by its level's map, wherever its own file is), and its reply waits until its handler has returned
// (McpUndoLedger::HoldUntilReturn). If it changed content outside the caller's paths, the undo steps it left are undone
// before anything else can be stacked on them: as its reply goes in the same bracket (Rollback), or else as that bracket
// ends (SettleBracket), and its reply, whenever it goes, becomes a refusal that says so. What such a request was not
// given (the level open in the editor when it lies outside the caller's paths, or the editor's windows:
// McpHandlerUtils::HeldWorld) is noted on its record (McpPrequeueGate::MarkRequestWithheld), and its reply says why
// (ExplainWithheld). An unrestricted caller is not watched. Everything here is the game thread's: off it, nothing is
// read or undone.
namespace McpWriteBarrier
{
// Watches the active request (McpCapabilityPrincipal::ActiveRequestPrincipal) while alive, when its caller is
// path-restricted: what it changes is kept under RequestId, whole. Game thread; open it after the caller's scope, inside
// the undo ledger's bracket.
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

// Called as each bracket of RequestId ends (a dispatch, RunLatentReply), right after its held reply went
// (McpUndoLedger::Flush). When the reply did not go and RequestId changed content outside its caller's paths, in this
// bracket or an earlier one, the steps it left in this bracket are undone now, while they are still on top, and what
// that did is kept for its reply.
void SettleBracket(const FString& RequestId);

// True when RequestId changed content outside its caller's paths and its reply has not gone yet: that reply is the
// refusal, so what the request would do next (a script's next step, a watch) is not done.
bool Breached(const FString& RequestId);

// True when RequestId changed content outside its caller's paths: the steps it left in the bracket open now are undone
// (newest first; never one undo cannot apply safely, McpStepRestoresEnum), and Refuse is called with the refusal its
// reply becomes. It names nothing outside the caller's paths and counts nothing there: only the request's own undo steps,
// and whether all of the change was undone. Called as its reply is sent, once no transaction is open; the record is
// taken, so a second call answers false.
bool Rollback(const FString& RequestId, FRefuse Refuse);

// The reply of a request that was not given the level open in the editor or the editor's windows
// (McpPrequeueGate::IsRequestWithheld, read before the funnel forgets the request) says why. A failure says it after the
// handler's own words, and one for want of a world, a level viewport or a Play session (NO_WORLD, NO_VIEWPORT,
// NO_ACTIVE_SESSION and their kin) becomes a PATH_NOT_PERMITTED refusal; any other keeps its code (one the handler
// already refused so is left as it is). A success says it in Result's warnings.
void ExplainWithheld(bool bSuccess, FString& Message, FString& Code, const TSharedPtr<FJsonObject>& Result);
} // namespace McpWriteBarrier
