// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FJsonObject;
class FProperty;
class UObject;
class UPackage;
class UWorld;

// The journal's state, shared by its recorder (McpChangeJournal.cpp) and its reader (McpChangeJournalRead.cpp).
namespace McpChangeJournal
{
enum EJournalEvent : uint8
{
    JournalAdded = 1 << 0,
    JournalModified = 1 << 1,
    JournalDeleted = 1 << 2,
    JournalSaved = 1 << 3,
    JournalRenamed = 1 << 4,
    JournalRemoved = 1 << 5,
    JournalOpened = 1 << 6,
};

enum EJournalBy : uint8
{
    JournalByMcp = 1 << 0,
    JournalByUser = 1 << 1,
    JournalByEditor = 1 << 2,
};

/** A property's value as exported text: before the first change the journal saw, and after the latest one. */
struct FJournalValue
{
    FName Property;
    FString From;
    FString To;
    bool bFrom = false;
    bool bTo = false;
};

/** A client whose calls through this server changed an object: its principal's identity, and its latest change. */
struct FJournalClient
{
    FString Identity;
    FString LastAction;
    uint64 LastSeq = 0;
};

/** One changed object: a level actor, or an asset or level package by name. Every change to it merges here. */
struct FJournalEntry
{
    TWeakObjectPtr<AActor> Actor;
    bool bActor = false;
    bool bLevel = false;
    FString Path;
    /** A deleted actor's label, kept as it went; a live actor's name is read when the entry is listed. */
    FString Label;
    FString OldPath;
    uint8 Events = 0;
    uint8 By = 0;
    TArray<FName> Properties;
    TArray<FJournalValue> Values;
    /** Properties changed past the values kept per entry: named, their values not kept (the reply says so). */
    TArray<FName> ValuesOmitted;
    TArray<FString> Actions;
    /** An actor's transform when the journal first saw it, compared with where it is when the entry is listed. */
    FTransform Start;
    bool bStart = false;
    uint64 LastSeq = 0;
    uint64 LastUserSeq = 0;
    /** When the journal last heard it added, and last heard it removed or deleted (0: never). */
    uint64 AddedSeq = 0;
    uint64 RemovedSeq = 0;
    /** When a Modify() inside a request last told of a change to it that the open undo step held, and of one no open step
     *  did (0: never): NoteHeld. */
    uint64 HeldSeq = 0;
    uint64 UnheldSeq = 0;
    /** The clients whose calls changed it (at most 8, the oldest given up), each with its latest change. */
    TArray<FJournalClient> Clients;
    /** An actor's package when the journal first saw it (a World Partition actor's own): a deleted actor's stays known. */
    FName Package;
};

/** Whether Entry holds no edit: a save or an open leaves what is read of it as it was; an opened level has new actors. */
inline bool IsOnlySaved(const FJournalEntry& Entry)
{
    return (Entry.Events & ~(JournalSaved | JournalOpened)) == 0 && !(Entry.bLevel && (Entry.Events & JournalOpened));
}

/** One row a request touched, kept apart from Entries: a full journal drops its oldest entries, a request's rows stay. */
struct FRequestRow
{
    TWeakObjectPtr<AActor> Actor;
    bool bActor = false;
    uint8 Events = 0;
};

struct FJournalState
{
    FString Session;
    uint64 Seq = 0;
    /** Cursors below this lost changes when the oldest entries were dropped. */
    uint64 DroppedThrough = 0;
    /** The packages whose edits were among the entries dropped, each with its latest: a held caller's audit still follows
     *  another team's dropped change to what its own content uses (McpReprove::ChangesSince). */
    TMap<FName, uint64> DroppedPackages;
    TArray<FJournalEntry> Entries;
    /** Level actors, and every package already judged (INDEX_NONE: not journalled), by object. */
    TMap<FObjectKey, int32> ByObject;
    TMap<FName, int32> ByPackage;
    /** The change each package was last saved or opened (as a level) at: what changed in it after that is unsaved. */
    TMap<FName, uint64> CleanByPackage;
    int32 RequestDepth = 0;
    FString RequestId;
    FString Action;
    /** The user's changes a reply has not warned of: after WarnedThrough, up to WarnUntil (when the request began). */
    uint64 WarnedThrough = 0;
    uint64 WarnUntil = 0;
    /** What each request did to each row it touched, by request id, then the row's path. Kept across the request's
     *  brackets (a reply sent later, inside RunLatentReply, opens new ones) until its reply (ForgetTouches). */
    TMap<FString, TMap<FString, FRequestRow>> RequestEvents;
    /** The undo step that was open when an asset was last marked dirty inside a request (not valid: none was). */
    FGuid MarkedInStep;
    /** The files saved since the asset registry was last brought up to date (LetRegistryReadSaves). */
    TArray<FString> SavedFiles;
};

FJournalState& JournalState();
/** The indexes after entries were removed; each package's verdict is judged again. */
void Reindex(FJournalState& State);

/** Who a change made now is by: mcp inside a request, user inside a transaction no request opened, else editor. */
uint8 CurrentBy();
/** The entry of the package Name (an asset or a level), made on first use. */
int32 PackageEntry(FName PackageName);
/** Merges one change into the entry at Index, marked by who made it; the reference holds until the next new entry. */
FJournalEntry& Touch(int32 Index, uint8 Event);
/** True for a package the running request itself made and renamed away (McpChangeJournalRequest.cpp): no change of its. */
bool MadeAndGone(const FJournalEntry& Made);
/** Inside a request, a Modify() of an asset's object: whether undo takes its change back, noted in the asset's entry
 *  (McpChangeJournalRequest.cpp). False, nothing noted, for a level actor or its component. */
bool NoteHeld(const UObject* Object);

/** Object's asset is as the running step found it, which put it back by hand (a refused write of a Blueprint's code): undo has
 *  nothing of it to miss. */
void NotePutBack(const UObject& Object);
/** The assets the running request changed after change After that no undo takes back (McpChangeJournalRequest.cpp): a new,
 *  renamed or deleted one, one only saved, and one changed with no undo step open that held the change. */
TArray<FString> ChangedOutsideUndo(uint64 After);
/**
 * Whether the calling request may be told of this row (McpChangeJournalVisibility.cpp): a path-restricted caller is not
 * told what changed outside its prefixes.
 */
bool CallerMaySee(const FJournalEntry& Entry);
/**
 * A change by a call through this server (McpChangeJournalClients.cpp): Action among the entry's actions, and the active
 * request's client with this change as its latest.
 */
void NoteCaller(FJournalEntry& Entry, const FString& Action);
/** Package was saved, or opened as a level, just now: nothing changed in it so far is unsaved. */
void NoteClean(FName Package);
/** The change Package was last saved or opened at (0: neither since the editor started). */
uint64 CleanSeqOf(FName Package);
/** A renamed asset's unsaved changes move with it: From's clients and user change after After join Into. */
void CarryClients(FJournalEntry& Into, const FJournalEntry& From, uint64 After);
/** A changes_since row's clients (identities of those that changed it after After) and byYou (whether the asking client is one). */
void AddClientFields(const TSharedPtr<FJsonObject>& Row, const FJournalEntry& Entry, uint64 After);
/** Content a caller can name: not the engine's, a script, a temporary or an in-memory package, nor one actor's package. */
bool IsJournalledPackage(const FString& Name);
/** Drops the rows of World's actors: every one of them was made by the level opening. */
void ForgetActorsOf(const UWorld* World);
/** Package is the untitled level a template just opened as: dirty with nobody's work in it (IsPristineTemplate), until
 *  anything marks it dirty again. Null: the open level is none (McpChangeJournalEvents.cpp). */
void RememberTemplate(UPackage* Package);
/** Hands Seq to the transports' threads (LatestSeq); the journal itself stays game-thread state. */
void PublishSeq(uint64 Seq);
/** The run's session as LatestCursor gives it (empty while stopped), on any thread. */
FString PublishedSession();
/**
 * Each caller held to paths sees the journal through its reach (McpChangeJournalVisibility.cpp): the rows inside its
 * prefixes (WithinPrefixes), the latest change among them, how often that moved, and the latest of them a full journal
 * dropped. StartReaches makes this run's key; NoteReaches gives the reaches the rows changed since it last ran (game
 * thread, every frame and before a read); NoteDropped the rows Trim is about to drop.
 */
bool WithinPrefixes(const FJournalEntry& Entry, const TArray<FString>& Prefixes);
void StartReaches();
void StopReaches();
void NoteReaches();
void NoteDropped(TArrayView<const FJournalEntry> Dropped);
/** A cursor at change Seq for the running request's caller: sealed for one held to paths (game thread). */
FString CallerCursor(uint64 Seq);
/** The change number in Since, a cursor CallerCursor gave this caller: false with the refusal's code and message for one
 *  it cannot answer (not a cursor, another run's, or past what the journal kept of the caller's rows). */
bool OpenCallerCursor(const FString& Since, uint64& OutSeq, FString& OutCode, FString& OutMessage);
/** The latest change the running request's caller may see (every caller's latest for one not held). */
uint64 CallerLatest();
/** For a caller held to Prefixes, the latest change of its rows the journal dropped (0: none); for none, DroppedThrough. */
uint64 DroppedFor(const TArray<FString>& Prefixes);
/** A place a client left unsaved (a package, an actor's named by its level) and the file its change is in. */
struct FUnsavedPlace
{
    FString Place;
    FString File;
    bool operator==(const FUnsavedPlace& Other) const { return Place == Other.Place && File == Other.File; }
};
/** Each client's unsaved changes now (McpChangeJournalUnsaved.cpp): the packages, by name, that a call of theirs changed
 *  since the package was last saved, an actor's named by its level, each with the file whose save takes it back. */
TMap<FString, TArray<FUnsavedPlace>> UnsavedByClient();
/**
 * What each client left unsaved, kept on disk for the next editor run (McpChangeJournalRestart.cpp), one record per
 * editor process: Start takes the records of processes that are gone (Folder, for tests: another folder), writes this
 * process's own at once when it holds their clients, and keeps it up to date from then on; Stop writes it a last time when bWrite. A request's client is noted as it begins, and a change of a client's or a save marks the record stale.
 */
void StartRunRecord(const FString& Folder = FString());
void StopRunRecord(bool bWrite);
void NoteRequestClient(const FString& RequestId);
void MarkRunRecordDirty();
/** The object and level-actor events (McpChangeJournal.cpp); Start and Stop add the package events around them. */
void BindObjectEvents();
void UnbindObjectEvents();
/** The entry an edit of Object belongs to (its actor's or its package's), made on first use; INDEX_NONE if none is kept. */
int32 EditedEntry(UObject* Object);
/**
 * Keeps Member's value on Object, before (bBefore) or after a change, in the entry at Index (McpChangeJournalValues.cpp);
 * ChangeType is the change event's EPropertyChangeType flags (an interactive change is skipped).
 */
void NoteValue(int32 Index, UObject* Object, const FProperty* Member, bool bBefore, uint32 ChangeType);
/** The event announcing a property about to change (McpChangeJournalValues.cpp), bound beside the object events. */
void BindValueEvents();
void UnbindValueEvents();
/** Entry's changed values (values: property, from, to) and the properties it kept no value for (valuesOmitted), written
 *  into its journal row (McpChangeJournalValues.cpp). */
void AddValueFields(FJsonObject& Row, const FJournalEntry& Entry);
} // namespace McpChangeJournal
