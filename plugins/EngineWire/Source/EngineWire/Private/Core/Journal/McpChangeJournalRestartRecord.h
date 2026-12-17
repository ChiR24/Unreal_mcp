// Copyright (c) 2025 EngineWire Contributors
//
// The restart notice's record (McpChangeJournalRestart.cpp): what each client of an editor process last did and left
// unsaved, and how a run reads the records the project's earlier processes left (McpChangeJournalRestartRecord.cpp).

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Dom/JsonObject.h"

namespace McpChangeJournal
{
namespace RestartParts
{
constexpr int32 MaxPlacesKept = 20;
constexpr int32 MaxPlacesNamed = 8;
constexpr double RefreshSeconds = 10.0;
/** How many times a taker's record is looked for while other editors keep taking it (TakerRecord). */
constexpr int32 MaxTakerListings = 8;
/** How every restart notice opens (AddRestartNotice), by which a replayed reply leaves it out. */
constexpr const TCHAR* NoticeOpening = TEXT("The editor restarted since your previous call through this server");

// A client as a run left it: its latest call, when that run started, and the packages it had left unsaved. This run's
// own rows also keep the file each place's change is in, every one (as many as the journal keeps rows for), for this
// process starting the journal again.
struct FClientWork
{
    FString LastCallUtc;
    FString RunStartUtc;
    TArray<FString> Unsaved;
    int32 UnsavedCount = 0;
    TArray<FUnsavedPlace> Files;
};

struct FRunRecord
{
    FString Path;
    TArray<FString> Taken;               // gone processes' records this run took, and those they held: removed once its
                                         // own record holds their clients
    TSet<FString> Held;                  // as the folder is read: the taken records its records name (each holds their clients)
    FString StartUtc;
    TMap<FString, FClientWork> Previous; // what earlier runs left, by client identity, until the client is told
    TMap<FString, FString> Seen;         // this run's clients, by identity: their latest call
    TMap<FString, TArray<FUnsavedPlace>> Kept; // what this run's clients left unsaved before the journal started again
    TMap<FString, FString> Pending;      // the calls of clients told of nothing yet, by request id: the client of each
    TSet<FString> Told;
    TMap<FString, FString> Telling;      // the replies that told their client, by request id, until they are on their way
    TSet<FString> Unconfirmed;           // clients told by a reply not known yet to have reached them: their row stays written
    FString Written;
    FString Unread;                      // a record at this run's own name that could be neither read nor set aside: read first
    double BuiltAt = 0.0;
    bool bDirty = false;
    FTSTicker::FDelegateHandle Ticker;
};

FRunRecord& Record();
FClientWork ReadWork(const TSharedPtr<FJsonObject>& Row);
TSharedRef<FJsonObject> WriteWork(const FString& Identity, const FClientWork& Work);
/** A client two gone runs both left: what both took, as of its later call (McpChangeJournalRestartRows.cpp). */
void Merge(TMap<FString, FClientWork>& Into, const FString& Identity, const FClientWork& Work);
/** Whether the program now running at a record's pid (as the system names it) is the one the record names. Folder and
 *  extension aside, case ignored; a program the system would not name counts as the same, so no live editor's record is
 *  taken from it. */
bool SameProgram(const FString& Running, const FString& Recorded);
/** This process's program, as a record and a taken record's name give it; its instance (McpChangeJournalRestartProcess.cpp). */
FString OwnProgram();
FString OwnInstance();
/** When the process with this pid started, as the system tells it (0 where it does not): with the pid, it names one
 *  process. This process's own as a record gives it (empty where the system does not tell), and a record's. */
uint64 ProcessStart(uint32 Pid);
FString OwnStart();
uint64 StartOf(const TSharedPtr<FJsonObject>& Record);
/** The process that wrote a record still runs it: another process, running, the program that wrote it (one the record
 *  does not name is this program) and, where both starts are known, started when the writer did. */
bool OwnerLives(uint32 Pid, const FString& Program, uint64 Start);
/** One record of the folder (LoadFolder): File, its own name; Taken, where a record already taken lies, with its taker. */
void Load(FRunRecord& Run, const FString& File, const FString& Taken, uint32 Taker, const FString& TakerInstance, const FString& TakerProgram);
/** The record of the editor Taker (pid, instance) in Dir, under its own name or taken by another editor; null when none.
 *  bUnsure, where given: whether a file that may be it could not be read, so that none was found tells nothing. */
TSharedPtr<FJsonObject> TakerRecord(const FString& Dir, uint32 Taker, const FString& Instance, bool* bUnsure = nullptr);
/** Reads the records in the folder: this process's own (the run goes on), those gone processes left (taken by a rename
 *  that one editor alone wins; their clients are to be told), and live editors' (left alone). */
void LoadFolder(FRunRecord& Run, const FString& Dir);
/** Writes the run's record now when it changed, or when forced (McpChangeJournalRestart.cpp). */
void Flush(bool bForce);
/** The level open in the editor as the active caller may be told of it (McpChangeJournalRestartReplay.cpp): its package,
 *  "an untitled level" for one never saved, "a level outside your paths" for one withheld from a caller held to paths
 *  (McpHandlerUtils::HeldWorld), "none" when no level is open. */
FString OpenLevelForCaller();
/** Notice as the active caller may read it: for a caller held to paths, each path outside them replaced as the reply
 *  funnel's confinement replaces it (McpReplyScope::Placeholder), so that confinement keeps the notice whole. */
FString AsCallerMayRead(const FString& Notice);
/** For tests: the editor's record set aside whole (written, its ticker stopped) while a test runs one of its own, and put
 *  back as it was, its calls in flight with it, with its ticker. */
FRunRecord SetAside();
void PutBack(FRunRecord&& Run);
} // namespace RestartParts
} // namespace McpChangeJournal
