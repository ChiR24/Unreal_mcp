// Copyright (c) 2025 EngineWire Contributors
//
// The change journal's reaches (what a caller held to content paths is told of where the journal stands, and why, is in
// McpChangeJournalVisibility.cpp). A reach is one set of prefixes: the change number of the latest row inside them, how
// often that moved, and the latest of those rows a full journal dropped. McpChangeJournalReach.cpp keeps them up to date
// on the game thread and seals their cursors; every thread reads them under ReachLock.
#pragma once

#include "CoreMinimal.h"
#include "Misc/SecureHash.h"

namespace McpChangeJournal
{
struct FJournalReach
{
    TArray<FString> Prefixes;
    /** This run's key for the reach: SHA-1 of the run's secret and the prefixes. */
    uint8 Key[FSHA1::DigestSize] = {};
    uint64 Latest = 0;
    int64 Moves = 0;
    uint64 Dropped = 0;
    /** Whether the rows the journal held when it was made have been read (game thread). */
    bool bScanned = false;
};

/** Held while a reach is read or changed, on any thread. */
FCriticalSection& ReachLock();
/** Whether this run has reaches (the journal runs). ReachLock held. */
bool ReachesRun();
/** The reach of Prefixes, made on first use: it starts at the latest change the journal dropped, and its rows are read
 *  on the game thread's next turn (NoteReaches). ReachLock held. */
FJournalReach& ReachOf(const TArray<FString>& Prefixes);
/** Seq as a cursor sealed for Reach: Session, a dot, then the sealed number (h and 16 hex digits). */
FString SealedCursor(const FString& Session, const FJournalReach& Reach, uint64 Seq);
/** The change number Text (the part after the session's dot) seals for Reach; false when Text is not a sealed number, or
 *  opens as one no cursor of this run holds. */
bool OpenSealed(const FJournalReach& Reach, const FString& Text, uint64& OutSeq);
} // namespace McpChangeJournal
