// Copyright (c) 2025 EngineWire Contributors
//
// The restart notice's record (McpChangeJournalRestart.cpp): what each client of an editor process last did and left
// unsaved, and how a run reads the records the project's earlier processes left (McpChangeJournalRestartRecord.cpp).

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"

namespace McpChangeJournal
{
namespace RestartParts
{
constexpr int32 MaxPlacesKept = 20;
constexpr int32 MaxPlacesNamed = 8;
constexpr double RefreshSeconds = 10.0;

// A client as a run left it: its latest call, when that run started, and the packages it had left unsaved.
struct FClientWork
{
    FString LastCallUtc;
    FString RunStartUtc;
    TArray<FString> Unsaved;
    int32 UnsavedCount = 0;
};

struct FRunRecord
{
    FString Path;
    TArray<FString> Taken;               // gone processes' records this run took: removed once its own record holds their clients
    FString StartUtc;
    TMap<FString, FClientWork> Previous; // what earlier runs left, by client identity
    TMap<FString, FString> Seen;         // this run's clients, by identity: their latest call
    TMap<FString, FString> Pending;      // a client told of nothing yet: the request whose reply tells it
    TSet<FString> Told;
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
/** Reads the records in the folder: this process's own (the run goes on), those gone processes left (taken by a rename
 *  that one editor alone wins; their clients are to be told), and live editors' (left alone). */
void LoadFolder(FRunRecord& Run, const FString& Dir);
} // namespace RestartParts
} // namespace McpChangeJournal
