// Copyright (c) 2025 EngineWire Contributors
//
// The change journal's reaches (McpChangeJournalReach.h): made on first use, given the rows that changed once a frame and
// before a read (NoteReaches), and the rows a full journal drops (NoteDropped). A cursor is sealed under a key of this
// editor run and the reach with four Feistel rounds over SHA-1: a 64-bit permutation only the editor can open, so a held
// caller hands its cursor back but can neither read how far every caller's changes have gone nor forge another number.

#include "Core/Journal/Reach/McpChangeJournalReach.h"

#include "Algo/AnyOf.h"
#include "Containers/Ticker.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace McpChangeJournal
{
namespace
{
// A sealed cursor holds the change number in its low bits; the rest must open as zero, or it is not one this run made.
constexpr int32 SealedSeqBits = 40;
constexpr uint32 SealRounds = 4;
const TCHAR* const SealedMark = TEXT("h");

FCriticalSection GReachLock;
TMap<FString, FJournalReach> GReaches;
TArray<uint8> GRunSecret;
std::atomic<uint64> GJournalDropped{0};
// Game thread: the rows changed after this have not been given to the reaches yet.
uint64 GNotedThrough = 0;
FTSTicker::FDelegateHandle GReachTicker;

uint32 Round(const FJournalReach& Reach, uint32 Index, uint32 Half)
{
    uint8 Block[FSHA1::DigestSize + 8];
    FMemory::Memcpy(Block, Reach.Key, FSHA1::DigestSize);
    FMemory::Memcpy(Block + FSHA1::DigestSize, &Index, 4);
    FMemory::Memcpy(Block + FSHA1::DigestSize + 4, &Half, 4);
    uint8 Digest[FSHA1::DigestSize];
    FSHA1::HashBuffer(Block, sizeof(Block), Digest);
    uint32 Out = 0;
    FMemory::Memcpy(&Out, Digest, 4);
    return Out;
}

uint64 Seal(const FJournalReach& Reach, uint64 Value)
{
    uint32 Left = static_cast<uint32>(Value >> 32);
    uint32 Right = static_cast<uint32>(Value);
    for (uint32 Index = 0; Index < SealRounds; ++Index)
    {
        const uint32 Next = Left ^ Round(Reach, Index, Right);
        Left = Right;
        Right = Next;
    }
    return (static_cast<uint64>(Left) << 32) | Right;
}

uint64 Unseal(const FJournalReach& Reach, uint64 Value)
{
    uint32 Left = static_cast<uint32>(Value >> 32);
    uint32 Right = static_cast<uint32>(Value);
    for (uint32 Index = SealRounds; Index-- > 0;)
    {
        const uint32 Previous = Right ^ Round(Reach, Index, Left);
        Right = Left;
        Left = Previous;
    }
    return (static_cast<uint64>(Left) << 32) | Right;
}

bool ParseSealed(const FString& Text, uint64& Out)
{
    if (Text.Len() != 17 || !Text.StartsWith(SealedMark, ESearchCase::CaseSensitive))
    {
        return false;
    }
    Out = 0;
    for (int32 At = 1; At < Text.Len(); ++At)
    {
        if (!FChar::IsHexDigit(Text[At]))
        {
            return false;
        }
        Out = (Out << 4) | static_cast<uint64>(FParse::HexDigit(Text[At]));
    }
    return true;
}

// Moves a reach to Seq (a row of its own changed then) and counts the move once.
void Advance(FJournalReach& Reach, uint64 Seq, bool& bMoved)
{
    if (Seq > Reach.Latest)
    {
        Reach.Latest = Seq;
        bMoved = true;
    }
}

// Gives Reach the rows changed after Through (all of them, the first time), on the game thread; true when it moved.
bool Scan(FJournalReach& Reach, uint64 Through)
{
    bool bMoved = false;
    for (const FJournalEntry& Entry : JournalState().Entries)
    {
        if ((!Reach.bScanned || Entry.LastSeq > Through) && Entry.LastSeq > Reach.Latest && WithinPrefixes(Entry, Reach.Prefixes))
        {
            Advance(Reach, Entry.LastSeq, bMoved);
        }
    }
    Reach.bScanned = true;
    return bMoved;
}
} // namespace

FCriticalSection& ReachLock()
{
    return GReachLock;
}

bool ReachesRun()
{
    return !GRunSecret.IsEmpty();
}

// Nothing dropped before a reach existed can be told apart from its own rows, so it starts at the latest change dropped.
FJournalReach& ReachOf(const TArray<FString>& Prefixes)
{
    const FString Key = McpCapabilityPrincipal::PrefixSetKey(Prefixes);
    if (FJournalReach* Found = GReaches.Find(Key))
    {
        return *Found;
    }
    FJournalReach& Made = GReaches.Add(Key);
    Made.Prefixes = Prefixes;
    TArray<uint8> Material = GRunSecret;
    const FTCHARToUTF8 KeyText(*Key);
    Material.Append(reinterpret_cast<const uint8*>(KeyText.Get()), KeyText.Length());
    FSHA1::HashBuffer(Material.GetData(), Material.Num(), Made.Key);
    Made.Latest = Made.Dropped = GJournalDropped.load();
    // Its rows so far are where it starts, read now on the game thread (no move: it had none to hear of).
    if (IsInGameThread())
    {
        Scan(Made, GNotedThrough);
    }
    return Made;
}

FString SealedCursor(const FString& Session, const FJournalReach& Reach, uint64 Seq)
{
    return Session + TEXT(".") + SealedMark + FString::Printf(TEXT("%016llx"), static_cast<unsigned long long>(Seal(Reach, Seq)));
}

bool OpenSealed(const FJournalReach& Reach, const FString& Text, uint64& OutSeq)
{
    uint64 Sealed = 0;
    if (!ParseSealed(Text, Sealed))
    {
        return false;
    }
    OutSeq = Unseal(Reach, Sealed);
    return (OutSeq >> SealedSeqBits) == 0;
}

void StartReaches()
{
    FScopeLock Lock(&GReachLock);
    GReaches.Reset();
    if (!McpRemoteCrypto::RandomBytes(GRunSecret, 32))
    {
        // No CSPRNG: two fresh GUIDs still give each run a key no caller saw.
        const FGuid First = FGuid::NewGuid(), Second = FGuid::NewGuid();
        GRunSecret.Reset();
        GRunSecret.Append(reinterpret_cast<const uint8*>(&First), sizeof(FGuid));
        GRunSecret.Append(reinterpret_cast<const uint8*>(&Second), sizeof(FGuid));
    }
    GJournalDropped = 0;
    GNotedThrough = 0;
    GReachTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { NoteReaches(); return true; }));
}

void StopReaches()
{
    FTSTicker::GetCoreTicker().RemoveTicker(GReachTicker);
    GReachTicker.Reset();
    FScopeLock Lock(&GReachLock);
    GReaches.Reset();
    GRunSecret.Reset();
}

void NoteReaches()
{
    const FJournalState& State = JournalState();
    FScopeLock Lock(&GReachLock);
    if (State.Seq == GNotedThrough && !Algo::AnyOf(GReaches, [](const TPair<FString, FJournalReach>& Each) { return !Each.Value.bScanned; }))
    {
        return;
    }
    for (TPair<FString, FJournalReach>& Each : GReaches)
    {
        Each.Value.Moves += Scan(Each.Value, GNotedThrough) ? 1 : 0;
    }
    GNotedThrough = State.Seq;
}

void NoteDropped(TArrayView<const FJournalEntry> Dropped)
{
    uint64 Last = GJournalDropped.load();
    for (const FJournalEntry& Entry : Dropped)
    {
        Last = FMath::Max(Last, Entry.LastSeq);
        if (!Entry.bActor && !IsOnlySaved(Entry))
        {
            uint64& Latest = JournalState().DroppedPackages.FindOrAdd(FName(*Entry.Path));
            Latest = FMath::Max(Latest, Entry.LastSeq);
        }
    }
    GJournalDropped = Last;
    FScopeLock Lock(&GReachLock);
    for (TPair<FString, FJournalReach>& Each : GReaches)
    {
        FJournalReach& Reach = Each.Value;
        bool bMoved = false;
        for (const FJournalEntry& Entry : Dropped)
        {
            if (Entry.LastSeq > Reach.Dropped && WithinPrefixes(Entry, Reach.Prefixes))
            {
                Reach.Dropped = Entry.LastSeq;
                // A row of its own that changed and went before the reaches were told of it still moved it.
                Advance(Reach, Entry.LastSeq, bMoved);
            }
        }
        Reach.Moves += bMoved ? 1 : 0;
    }
}
} // namespace McpChangeJournal
