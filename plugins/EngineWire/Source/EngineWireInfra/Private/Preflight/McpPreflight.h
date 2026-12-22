// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/McpDatalog.h"
#include "ISourceControlProvider.h"
#include "Locks/McpLocks.h"
#include "Misc/DateTime.h"
#include "UObject/WeakObjectPtrTemplates.h"

// manage_asset preflight_submit: a change judged before it is submitted, by rule set Resources/Rules/submit.dl on the
// incremental Datalog engine. The reader (McpPreflightRead.cpp) takes the change from the editor's source control
// provider (every file under the content roots marked for add or delete, checked out or changed here, or the packages
// named), each file's state classed as the locks are (McpLocks.h), the asset registry's references of every package
// here, the map each one-file-per-actor package belongs to, and the packages changed in the editor and not saved. For a
// package whose head is not the copy here (changed here, or behind the server), the server's head revision is fetched
// and its import table and soft package references read (McpPreflightFetch.cpp, McpPreflightHead.cpp), so the rules
// see the head as the server has it. The rules (submit.dl) build the head after the submit and report what it would
// break that was whole before, the change's files others hold or changed, and the blast radius.
//
// Nothing of it holds the game thread for long: the provider's status and history updates run asynchronously (their
// completion comes back on the game thread), the walk of the roots' folders runs on a worker thread, every head
// revision is downloaded on a worker thread (McpPreflightFetchWorker.h: svn exports, and the provider's revision fetches
// made as a caller off the game thread), and the call answers later, as its latent reply. Head revisions are fetched
// until one deadline (budgetSeconds from the call) and at most MaxHeads of them; a head not fetched is unread, and when
// it can hide a conflict (a file outside the change, while the change deletes a package) the verdict is never clean.
namespace McpPreflight
{
/** The most head revisions one call fetches. */
constexpr int32 MaxHeads = 200;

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
	FString HeadWhy;          // why the head was not read (empty: not tried yet)
	FString Map;              // the map of a one-file-per-actor package

	/** Whether the rules need its head revision: it differs, and the change does not delete it (a file the submit
	 *  removes is in no head after it, so what its head refers to breaks nothing and adds nothing to the blast radius). */
	bool NeedsHead() const { return bDiffers && Op != TEXT("delete"); }
};

struct FRead
{
	TArray<FString> Roots;
	FString Provider;
	TArray<FPackage> Packages;
	TArray<FString> Unchanged; // named packages with nothing to submit
};

/** One call in flight: what its stages share, from the handler to its latent reply. */
struct FCall
{
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TArray<FString> Named;   // the packages named as the change
	TArray<FString> Dirs;    // the roots' folders (RootFolders), on disk or gone from it
	TArray<FString> Files;   // the package files there: on disk, and those the provider reports gone from disk
	TSet<FString> OnDisk;    // the package files on disk under Dirs (the walk)
	FDateTime Asked;         // when the status pass was asked for
	double Start = 0.0;      // FPlatformTime::Seconds() when the call came
	double Budget = 0.0;     // budgetSeconds: head revisions are fetched until Start + Budget
	int32 Waiting = 0;       // what the states still wait for (the walk, the status pass)
	bool bRootsSent = false; // the caller named the roots (not its own prefixes, nor /Game by default)
	FString Unanswered;      // why the provider could not read the states, where the cached ones do not show it (Git)
	FRead Read;
	bool bDone = false;      // answered (or refused)
};

/** The package files on disk under Dirs. Plain file system work: a worker thread may call it. */
TSet<FString> PackageFilesUnder(const TArray<FString>& Dirs);

/** Reads the states (one asynchronous status pass of the roots' folders, then only of the files it left unreported)
 *  and the change, then fetches the heads and answers: every step comes back on the game thread. */
void Begin(const TSharedRef<FCall>& Call);

/** The change and everything around it under the roots, from Call.Files and the provider's states (read already), the
 *  registry and the editor; only what the active caller may see. False with OutCode when the provider is gone
 *  (SOURCE_CONTROL_UNAVAILABLE, also when it gave a state for none of the files, or could not read them now), a root the
 *  caller named is an asset or nothing at all rather than a folder (INVALID_ARGUMENT), or a named package has no file
 *  under the roots (ASSET_NOT_FOUND). */
bool ReadChange(FCall& Call, FString& OutWhy, FString& OutCode);

/** The packages whose head revisions the rules need, in the order they are fetched (those that can change the verdict
 *  first: the files outside the change when it deletes a package, else the change's own) and at most Cap of them; each
 *  one past the cap is given that as its reason. */
TArray<int32> HeadsToFetch(FRead& Read, int32 Cap);

/** Every head the rules need that was neither read nor given a reason gets Why (the deadline came first). */
void MarkUnfetched(FRead& Read, const FString& Why);

/** Fetches the heads Call.Read needs within its deadline and cap, then answers (Answer). */
void FetchHeads(const TSharedRef<FCall>& Call);

/** What the caller may not see taken out: its packages, and references to such packages (here and at head). Permits
 *  judges a path (the caller's: McpCapabilityPrincipal::ActiveRequestPermitsPath); each package is judged as JudgedAs
 *  judges it. */
void KeepPermitted(FRead& Read, TFunctionRef<bool(const FString&)> Permits);

/** The facts rule set submit.dl judges. */
McpDatalog::FFactSet Facts(const FRead& Read);

/** Judges Call.Read and sends the reply; as the request's latent reply, so its caller's paths hold. */
void Answer(const TSharedRef<FCall>& Call);

/** The package references in a package file: its imported packages and soft package references. False: not a package.
 *  Plain file reading: a worker thread may call it. */
bool PackageReferences(const FString& Filename, TArray<FString>& Out, FString& OutWhy);

/** The svn command line on the PATH as it is now (empty: none). A worker thread may call it. */
FString SvnCommandLine();

/** A free path in Folder to download a head revision of File to. Its name holds the time the download begins, which the
 *  file itself does not: svn export gives a file the time its revision was committed. A worker thread may call it. */
FString HeadFile(const FString& Folder, const FString& File, const FDateTime& Begins = FDateTime::UtcNow());

/** File's head revision at the server through `svn export -r HEAD` with Svn into a temporary file in Folder, in at
 *  most Seconds, and its references. False with OutWhy when it could not be read; false with OutWhy empty when the time
 *  ran out (or the editor began to quit) first. Blocks: a worker thread calls it. */
bool SvnHeadReferences(const FString& Svn, const FString& File, const FString& Folder, double Seconds, TArray<FString>& OutDeps, FString& OutWhy);

/** The folder fetched head revisions are written to (one temporary file each, deleted once read), made if missing. A
 *  download the editor's quit let go of (McpPreflightFetchWorker.h) leaves its file there: one begun over a day ago
 *  (HeadFile), longer than any call runs, is deleted here. */
FString HeadsFolder();

/** The map a one-file-per-actor (or external object) package belongs to: the longest package path Known says exists. */
FString MapOfExternal(const FString& Package, TFunctionRef<bool(const FString&)> Known);

/** The path Package is judged by, against the caller's paths and the roots: for a package kept in a file of its own
 *  beside a level (/<mount>/__ExternalActors__/<map>/<X>/<YY>/<id>, or __ExternalObjects__), the level's map, as the
 *  plugin's write barrier and reply judge count it (McpReplyJudge::AnswersTo); any other package itself. */
FString JudgedAs(const FString& Package);

/** Whether Package lies under Roots: itself, or as JudgedAs judges it (an actor's own file under its map's root). */
bool UnderRoots(const FString& Package, const TArray<FString>& Roots);

/** Whether the active request's caller may see Package, judged as JudgedAs judges it. */
bool CallerMaySee(const FString& Package);

/** The folders the packages under Roots are in: each root's own, and its __ExternalActors__ and __ExternalObjects__
 *  mirrors (<mount>/__ExternalActors__/<path under the mount>), where the maps under it keep their actors' and objects'
 *  own files; a mirror whether or not it is on disk (its files may all be deleted, and the folder with them), unless it
 *  lies under a root already. */
TArray<FString> RootFolders(const TArray<FString>& Roots);

/** What the reading of the change leans on that the editor's source control providers do differently. */
struct FProviderTraits
{
	bool bStatusesGoneFolders = false; // a status pass of a folder gone from disk reports the files deleted in it
	bool bStampsStates = true;         // a status pass stamps each state it leaves in the cache (GetTimeStamp)
	EConcurrency::Type FetchConcurrency = EConcurrency::Asynchronous; // what a worker thread passes to ISourceControlRevision::Get
};

/** The traits of the provider named Provider (ISourceControlProvider::GetName). Subversion and Perforce status a folder
 *  gone from disk (Perforce through its client view, as a path ending in a separator). Git stamps no state its status
 *  pass updates (so a pass Git failed at is told by Git's own error, FCall::Unanswered), and fetches a revision the
 *  same way whatever the concurrency but warns at any but Synchronous. */
FProviderTraits TraitsOf(const FString& Provider);

/** Whether a file gone from disk is in the change, from its cached state: the provider reported it in this call (its
 *  state is stamped at or after Asked, or the provider stamps none and was asked about it by name) and still holds it
 *  (controlled, or marked for add). Otherwise it is a stale entry: committed or reverted since. */
bool GoneFileCounts(const McpLocks::FState& State, const FDateTime& Stamp, const FDateTime& Asked, bool bStampsStates);

bool HandlePreflightSubmit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPreflight
