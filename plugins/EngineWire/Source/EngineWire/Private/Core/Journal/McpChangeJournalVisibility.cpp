// Copyright (c) 2025 EngineWire Contributors
//
// What a caller held to content paths is told of the journal. Its rows: changes_since and the reply's "user changed"
// warning leave out what lies outside its prefixes. And where the journal stands: the change number counts every
// caller's changes, so a cursor or revision made of it told a held caller how much other teams changed, and moved when
// only they did. Each set of prefixes is a reach, which keeps the latest change among its own rows (its cursor), how
// often that moved (its revision of ue://changes and the updates it hears), and the latest of its rows a full journal
// dropped (a cursor older than that can no longer be answered), in Reach/McpChangeJournalReach.cpp. Its cursor is
// sealed: the change number under a key of this editor run and the reach, which the caller hands back but cannot read
// or forge.

#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpChangeJournalState.h"

#include "Core/Journal/Reach/McpChangeJournalReach.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"

namespace McpChangeJournal
{
// A live actor by its level, a deleted one by the level its path names, an asset by its package, and a rename by both
// of its names: changes_since listed every row to every caller, so a caller held to /Game/TeamA read what TeamB changed.
bool WithinPrefixes(const FJournalEntry& Entry, const TArray<FString>& Prefixes)
{
    using McpCapabilityPrincipal::PathWithinAny;
    if (!Entry.OldPath.IsEmpty() && !PathWithinAny(Prefixes, FPackageName::ObjectPathToPackageName(Entry.OldPath)))
    {
        return false;
    }
    if (const AActor* Actor = Entry.Actor.Get())
    {
        return PathWithinAny(Prefixes, McpCapabilityPrincipal::PackageCountedFor(Actor));
    }
    return PathWithinAny(Prefixes, FPackageName::ObjectPathToPackageName(Entry.Path));
}

bool CallerMaySee(const FJournalEntry& Entry)
{
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    return !Caller || !Caller->IsPathRestricted() || WithinPrefixes(Entry, Caller->AllowedPathPrefixes);
}

FString LatestCursorFor(const TArray<FString>& Prefixes, int64* OutMoves)
{
    if (Prefixes.IsEmpty())
    {
        uint64 Seq = 0;
        const FString Cursor = LatestCursor(&Seq);
        if (OutMoves)
        {
            *OutMoves = static_cast<int64>(Seq);
        }
        return Cursor;
    }
    if (IsInGameThread())
    {
        NoteReaches();
    }
    const FString Session = PublishedSession();
    FScopeLock Lock(&ReachLock());
    if (Session.IsEmpty() || !ReachesRun())
    {
        if (OutMoves)
        {
            *OutMoves = 0;
        }
        return FString();
    }
    const FJournalReach& Reach = ReachOf(Prefixes);
    if (OutMoves)
    {
        *OutMoves = Reach.Moves;
    }
    return SealedCursor(Session, Reach, Reach.Latest);
}

int64 MovesFor(const TArray<FString>& Prefixes)
{
    if (Prefixes.IsEmpty())
    {
        return static_cast<int64>(LatestSeq());
    }
    if (IsInGameThread())
    {
        NoteReaches();
    }
    FScopeLock Lock(&ReachLock());
    return !ReachesRun() ? 0 : ReachOf(Prefixes).Moves;
}

FString CallerCursor(uint64 Seq)
{
    const FJournalState& State = JournalState();
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    if (!Caller || !Caller->IsPathRestricted())
    {
        return State.Session + TEXT(".") + LexToString(Seq);
    }
    FScopeLock Lock(&ReachLock());
    return SealedCursor(State.Session, ReachOf(Caller->AllowedPathPrefixes), Seq);
}

bool OpenCallerCursor(const FString& Since, uint64& OutSeq, FString& OutCode, FString& OutMessage)
{
    const FJournalState& State = JournalState();
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    const bool bHeld = Caller && Caller->IsPathRestricted();
    FString Session;
    FString SeqText;
    // A held caller's cursor is sealed: a plain number (another caller's cursor, or one it made up to probe how far the
    // journal has gone) is not a cursor it was given, nor is a sealed one that opens as no number of this run.
    // One of an earlier run, in either form (a plain one from before the caller was held), is a cursor that has expired.
    const bool bParts = Since.Split(TEXT("."), &Session, &SeqText);
    const bool bSealed = SeqText.StartsWith(TEXT("h"));
    const bool bEarlierRun = Session != State.Session;
    bool bCursor = bParts && (bSealed || SeqText.IsNumeric()) && (bEarlierRun || bSealed == bHeld);
    uint64 Dropped = State.DroppedThrough;
    OutSeq = 0;
    if (bCursor && bHeld && !bEarlierRun)
    {
        NoteReaches();
        FScopeLock Lock(&ReachLock());
        const FJournalReach& Reach = ReachOf(Caller->AllowedPathPrefixes);
        bCursor = OpenSealed(Reach, SeqText, OutSeq) && OutSeq <= State.Seq;
        Dropped = Reach.Dropped;
    }
    else if (bCursor && !bEarlierRun)
    {
        OutSeq = FCString::Strtoui64(*SeqText, nullptr, 10);
    }
    if (!bCursor)
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        OutMessage = FString::Printf(TEXT("since '%s' is not a cursor changes_since returned."), *Since);
        return false;
    }
    if (bEarlierRun || OutSeq > State.Seq || OutSeq < Dropped)
    {
        OutCode = TEXT("CHANGE_CURSOR_EXPIRED");
        OutMessage = bEarlierRun || OutSeq > State.Seq
            ? FString(TEXT("That cursor is from before the editor restarted: read what you need again, then use the cursor this reply gives."))
            : FString(TEXT("More objects changed since that cursor than the journal keeps (4096): read what you need again, then use the cursor this reply gives."));
        return false;
    }
    return true;
}

uint64 CallerLatest()
{
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    if (!Caller || !Caller->IsPathRestricted())
    {
        return JournalState().Seq;
    }
    NoteReaches();
    FScopeLock Lock(&ReachLock());
    return ReachOf(Caller->AllowedPathPrefixes).Latest;
}

uint64 DroppedFor(const TArray<FString>& Prefixes)
{
    if (Prefixes.IsEmpty())
    {
        return JournalState().DroppedThrough;
    }
    NoteReaches();
    FScopeLock Lock(&ReachLock());
    return ReachOf(Prefixes).Dropped;
}
} // namespace McpChangeJournal
