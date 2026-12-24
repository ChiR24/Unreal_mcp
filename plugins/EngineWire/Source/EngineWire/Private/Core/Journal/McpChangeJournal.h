// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/WeakObjectPtr.h"

class AActor;

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UPackage;

// What changed in the editor since a cursor: level actors added, deleted or modified (with the properties edited) and
// assets created, removed, renamed, modified or saved, each marked by who changed it. An agent listed the level again
// every turn to learn what had moved, and never heard what the user did in the editor between two of its calls.
//
// Who: mcp inside a request through this server; user inside an editor transaction no request opened (every edit made
// in the editor's UI opens one, and so does its undo and redo); editor for the rest. What the engine does to actors and
// objects on its own (opening a level, compiling, derived data) is not kept. Assets and levels created, removed, renamed,
// saved or opened are, by whoever: saving, importing or opening a level is no transaction, so it reads as editor.
namespace McpChangeJournal
{
/** Binds the engine's change events (subsystem Initialize). */
void Start();
/** Unbinds them (subsystem Deinitialize). */
void Stop();

/** Whether a request through this server is running now (game thread): what changes now is this server's doing. */
bool InRequest();

/** The request through this server running now (game thread), the outermost when one runs inside another; empty
 *  between requests. */
FString CurrentRequest();

/** A request through this server starts (game thread, before its handler); Action names it in the rows it changes. */
void BeginRequest(const FString& RequestId, const FString& Action);
/** The request ended: what changes from now is not its doing. */
void EndRequest();

/** Has the asset registry read what was saved since the last time, before a request or a script's step begins. It learns what
 *  an asset needs, and so who uses what, from the file, which the editor reads on a later tick: right after a material
 *  instance was made, the instance needed nothing and nobody used its material. */
void LetRegistryReadSaves();

/** One warning in Result when the user changed something in the editor since the previous request (once per change). */
void AddUserChangeWarning(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);

/**
 * On a client's first successful reply after the editor restarted (once per client and run): one warning saying so, when
 * its previous call was, and which packages it had left unsaved then, each back at its last save or gone if never saved.
 */
void AddRestartNotice(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);
/** The same for a reply sent after its request's handler returned (a ticker's, a delegate's): Result itself when no notice
 *  is due, else a copy of it (or a result of its own) that carries one. */
TSharedPtr<FJsonObject> WithRestartNotice(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);
/** As RequestId's reply goes out (game thread): when it told its client of the restart, what to call with whether it
 *  reached the client. A client whose reply never did (its call cancelled or expired, its stream gone) is told on a later
 *  reply. Empty for a reply that told no one. */
TFunction<void(bool)> RestartNoticeOutcome(const FString& RequestId);
/** A reply as a later call replays it (the idempotency ledger's receipt, JSON): without the restart notice, which tells its
 *  client once, on the reply it rode; a client the notice never reached hears it on its next reply. */
FString WithoutRestartNotice(const FString& ReplyJson);
/** The same, in place, for a reply kept as its task's result once its call was answered with the task's id: its client reads
 *  it later or never, so the notice waits for that client's next live reply (the reply's RestartNoticeOutcome hears false). */
void DropRestartNotice(const TSharedPtr<FJsonObject>& Reply);
/** Whether a reply as it goes out (JSON) still carries the restart notice: one replaced on the way (a result too large for
 *  the reply's budget answers an error) never told its client. */
bool CarriesRestartNotice(const FString& ReplyJson);
/** The same for a reply as an object, as the WebSocket bridge sends it: a notice that confinement left out never told. */
bool CarriesRestartNotice(const TSharedPtr<FJsonObject>& Reply);

/** The asset packages the running request RequestId changed so far (made, edited, saved, renamed); none for another. */
void AssetsChangedBy(const FString& RequestId, TArray<FString>& OutPackages);
/** One row the running request touched and what that request alone did to it. */
struct FRequestTouch
{
    FString Path; // the asset or level package, or the actor's object path
    TWeakObjectPtr<AActor> Actor;
    bool bActor = false;
    bool bAdded = false;
    bool bModified = false;
    bool bDeleted = false;
    bool bSaved = false;
    bool bRenamed = false;
};
/** The rows request RequestId touched so far, in every bracket it opened, each once. */
void TouchedBy(const FString& RequestId, TArray<FRequestTouch>& OutTouches);
/** Drops what RequestId touched: its reply went out. */
void ForgetTouches(const FString& RequestId);
/** Those packages as Result's changedPackages (none: no field), which the receipt adds to its changes and the reply
 *  leaves out: a reply names its asset under fields the receipt cannot all know (sequencePath, attributeSetPath). */
void AddChangedPackages(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);

/** inspect changes_since: what changed after the cursor in since (or the latest changes kept), and the next cursor. */
bool HandleChangesSince(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket);

/**
 * Who made the unsaved changes of each of the first Max packages (game thread): one row per package, in order, with
 * whether it is the open level or an actor package of it, the clients whose calls changed it since it was last saved,
 * byYou for the asking client, byUser for an edit in the editor, and the latest call; journalled false when no change
 * since its last save was kept (the engine's own doing, or one made before the editor started).
 */
TArray<TSharedPtr<FJsonValue>> UnsavedBy(const TArray<UPackage*>& Packages, int32 Max);

/** The latest change's number, on any thread: it moves whenever a change is kept (0 before the first). */
uint64 LatestSeq();
/** The cursor changes_since would return now, on any thread, and its number; empty while the journal is stopped. */
FString LatestCursor(uint64* OutSeq = nullptr);

/**
 * The same for a caller held to Prefixes (none: LatestCursor, its number as OutMoves), on any thread. The change number
 * counts every caller's changes, so a held caller is never given it: its cursor is the number of the latest change it may
 * see, sealed under a key of this editor run and its prefixes (it hands the cursor back and cannot read or forge one),
 * and OutMoves moves only when a change it may see is kept (ue://changes' revision, the updates it hears).
 */
FString LatestCursorFor(const TArray<FString>& Prefixes, int64* OutMoves = nullptr);
/** OutMoves of LatestCursorFor alone. */
int64 MovesFor(const TArray<FString>& Prefixes);
} // namespace McpChangeJournal
