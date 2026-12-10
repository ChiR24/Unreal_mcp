// Copyright (c) 2025 EngineWire Contributors
//
// FMcpReceiptLedger::Check (McpReceiptLedger.h): the log re-read from disk and judged line by line, then as a tree
// against the head this editor holds, with the lines the project's other editors appended folded in first. The bytes an
// earlier Check judged sound are hashed whole and, while they read the same, keep their leaves: only the lines after
// them are hashed and parsed again.

#include "MCP/Ledger/McpReceiptLedger.h"
#include "MCP/Ledger/McpReceiptLedgerLines.h"

#include "Containers/StringConv.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

FString FMcpLedgerCheck::Json(int32 Index) const
{
    const FSpan& Span = Entries[Index];
    const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Span.Begin), static_cast<int32>(Span.End - Span.Begin));
    return FString(Text.Length(), Text.Get());
}

FMcpLedgerCheck FMcpReceiptLedger::Check()
{
    FScopeLock Lock(&Mutex);
    LoadLocked();
    // Held while read, and while a line is split, so no other editor appends meanwhile and the log ends at a line this
    // editor has folded in.
    const TUniquePtr<IFileHandle> Held = McpLedgerLines::OpenToAppend(FPaths::Combine(DirectoryLocked(), McpLedgerLines::LogName));
    CatchUpLocked(Held.Get());
    FMcpLedgerCheck Out = CheckLocked();
    // A line that holds a torn entry and the whole one written after it is split once, and the log judged again.
    if (!Out.SplitAt.IsEmpty() && SplitTornLinesLocked(Out, Held.Get()))
    {
        Out = CheckLocked();
    }
    return Out;
}

FMcpLedgerCheck FMcpReceiptLedger::CheckLocked()
{
    FMcpLedgerCheck Out;
    const FString Dir = DirectoryLocked();
    Out.Path = FPaths::Combine(Dir, McpLedgerLines::LogName);
    Out.LiveSize = Frontier.Num();
    Out.LiveRoot = McpMerkle::ToHex(Frontier.Root());
    FFileHelper::LoadFileToArray(Out.Bytes, *Out.Path, FILEREAD_Silent | FILEREAD_AllowWrite);
    // Whole lines only: bytes after the last are an append not finished, never an entry, moved aside by the next load.
    int32 Whole = Out.Bytes.Num();
    while (Whole > 0 && Out.Bytes[Whole - 1] != '\n')
    {
        --Whole;
    }
    Out.Bytes.SetNum(Whole);
    const uint8* Data = Out.Bytes.GetData();
    auto Fail = [&Out](int64 Index, const FString& Problem)
    {
        if (Out.bValid)
        {
            Out.bValid = false;
            Out.FirstBadIndex = Index;
            Out.Problem = Problem;
        }
    };
    // An edit anywhere in the bytes judged before shows here, and they are then judged line by line again.
    const bool bJudged = VerifiedDigest && VerifiedBytes > 0 && Out.Bytes.Num() >= VerifiedBytes &&
                         FBlake3::HashBuffer(Data, VerifiedBytes) == VerifiedDigest->Finalize();
    bool bLinesSound = true;
    McpLedgerLines::ForEachLine(Data, Out.Bytes.Num(), 0, [&](const McpLedgerLines::FLine& Line)
    {
        const int32 I = Out.Leaves.Num();
        Out.Entries.Add({Line.Json, Line.End});
        if (bJudged && Line.End < VerifiedBytes && VerifiedLeaves.IsValidIndex(I))
        {
            Out.Leaves.Add(VerifiedLeaves[I]);
            return;
        }
        const FBlake3Hash Leaf = Line.Leaf(Data);
        Out.Leaves.Add(Leaf);
        TSharedPtr<FJsonObject> Parsed;
        double Index = -1;
        if (!Line.Names(Data, Leaf))
        {
            // A torn entry names the leaf of the entry it was to be, but the tree took in the bytes that reached the
            // disk (a load read them as its last line): kept, and judged by the root like every other entry.
            const int64 Whole = McpLedgerLines::WholeEntryAfterTorn(Data, Line, I + 1);
            if (Whole > 0)
            {
                Out.SplitAt.Add(Whole);
            }
            else if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Out.Json(I)), Parsed) || !Parsed.IsValid())
            {
                Out.Torn.Add(I);
                return;
            }
            bLinesSound = false;
            Fail(I, FString::Printf(TEXT("entry %d does not match its leaf hash: it was edited"), I));
        }
        else if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Out.Json(I)), Parsed) || !Parsed.IsValid() ||
                 !Parsed->TryGetNumberField(TEXT("index"), Index) || static_cast<int64>(Index) != I)
        {
            bLinesSound = false;
            Fail(I, FString::Printf(TEXT("entry %d names another position: entries were removed or reordered"), I));
        }
    });
    if (bLinesSound)
    {
        if (!bJudged)
        {
            VerifiedDigest = MakeUnique<FBlake3>();
            VerifiedBytes = 0;
        }
        if (Out.Bytes.Num() > VerifiedBytes)
        {
            VerifiedDigest->Update(Data + VerifiedBytes, Out.Bytes.Num() - VerifiedBytes);
        }
        VerifiedBytes = Out.Bytes.Num();
        VerifiedLeaves = Out.Leaves;
    }
    Out.Size = Out.Leaves.Num();
    Out.Root = McpMerkle::ToHex(McpMerkle::Root(Out.Leaves));
    if (Out.Size < Out.LiveSize)
    {
        Fail(Out.Size, FString::Printf(TEXT("this editor appended %lld entries but the log holds %lld: its tail was cut"), Out.LiveSize, Out.Size));
    }
    else if (McpMerkle::ToHex(McpMerkle::Root(TConstArrayView<FBlake3Hash>(Out.Leaves.GetData(), static_cast<int32>(Out.LiveSize)))) != Out.LiveRoot)
    {
        Fail(-1, TEXT("the log no longer gives the root this editor holds: entries were rewritten"));
    }
    else if (Out.Size > Out.LiveSize && bLinesSound)
    {
        // Appended by another editor of the project after this one read the log: judged line by line above, as every
        // entry is, and taken into the tree.
        for (int64 I = Out.LiveSize; I < Out.Size; ++I)
        {
            Frontier.Append(Out.Leaves[I]);
        }
        LogBytes = Out.Bytes.Num();
        Out.LiveSize = Frontier.Num();
        Out.LiveRoot = McpMerkle::ToHex(Frontier.Root());
    }
    if (Out.bValid && !Problems.IsEmpty())
    {
        Fail(-1, FString::Join(Problems, TEXT("; ")));
    }
    return Out;
}
