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
    TArray<FString> Taken;               // gone processes' records this run took: removed once its own record holds their clients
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
    double BuiltAt = 0.0;
    bool bDirty = false;
    FTSTicker::FDelegateHandle Ticker;
};

FRunRecord& Record();
FClientWork ReadWork(const TSharedPtr<FJsonObject>& Row);
TSharedRef<FJsonObject> WriteWork(const FString& Identity, const FClientWork& Work);
/** Whether the program now running at a record's pid (as the system names it) is the one the record names. Folder and
 *  extension aside, case ignored; a program the system would not name counts as the same, so no live editor's record is
 *  taken from it. */
bool SameProgram(const FString& Running, const FString& Recorded);
/** This process's program, as a record and a taken record's name give it. */
FString OwnProgram();
/** Reads the records in the folder: this process's own (the run goes on), those gone processes left (taken by a rename
 *  that one editor alone wins; their clients are to be told), and live editors' (left alone). */
void LoadFolder(FRunRecord& Run, const FString& Dir);
/** Writes the run's record now when it changed, or when forced (McpChangeJournalRestart.cpp). */
void Flush(bool bForce);
} // namespace RestartParts
} // namespace McpChangeJournal
