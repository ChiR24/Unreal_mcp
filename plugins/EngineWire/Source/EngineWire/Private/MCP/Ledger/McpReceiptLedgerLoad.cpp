// Copyright (c) 2025 EngineWire Contributors
//
// Loading the receipt ledger (McpReceiptLedger.h): the tree head carried on from head.json's frontier without reading
// the log, but for lines written after it; the log read whole only when head.json gives no frontier (a first run, or a
// head.json from before the frontier was kept). Problems found are kept once each, with those head.json carried.

#include "MCP/Ledger/McpReceiptLedger.h"
#include "MCP/Ledger/McpReceiptLedgerLines.h"

#include "EngineWireLog.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
struct FHeadFile
{
    int64 Size = 0;
    FString Root;
    int64 Bytes = -1; // -1: a head.json written before the frontier was kept
    TArray<FBlake3Hash> Peaks;
    TArray<FString> Problems;
};

bool ReadHeadFile(const FString& Path, FHeadFile& Out)
{
    FString Text;
    TSharedPtr<FJsonObject> Head;
    if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Head) || !Head.IsValid())
    {
        return false;
    }
    double Number = 0;
    Head->TryGetNumberField(TEXT("size"), Number);
    Out.Size = static_cast<int64>(Number);
    Head->TryGetStringField(TEXT("root"), Out.Root);
    Out.Bytes = Head->TryGetNumberField(TEXT("bytes"), Number) ? static_cast<int64>(Number) : -1;
    TArray<FString> Peaks;
    Head->TryGetStringArrayField(TEXT("peaks"), Peaks);
    for (const FString& Hex : Peaks)
    {
        FBlake3Hash Peak;
        if (!McpMerkle::FromHex(Hex, Peak))
        {
            Out.Bytes = -1;
            break;
        }
        Out.Peaks.Add(Peak);
    }
    Head->TryGetStringArrayField(TEXT("problems"), Out.Problems);
    return true;
}

// A last line with no newline is an append that never finished: the editor stopped, or the disk filled, in the middle
// of writing it. It was never an entry (head.json is written only after a whole line), and an entry appended after it
// would be joined to it and read as an edited one. Its bytes are moved to a file of their own beside the log, and the
// log ends at its last whole line again. Only bytes past head.json's last line are ever moved: a log cut shorter than
// that is a cut tail, reported as one.
void CutTornTail(const FString& Dir, const FString& ReceiptLogFile, int64 HeadBytes, int64& InOutLogBytes)
{
    const int64 From = FMath::Max<int64>(0, HeadBytes - 1);
    TArray<uint8> Tail;
    if (InOutLogBytes <= From || !McpLedgerLines::ReadFrom(ReceiptLogFile, From, Tail) || Tail.IsEmpty() || Tail.Last() == '\n')
    {
        return;
    }
    int32 LastNewline = Tail.Num() - 1;
    while (LastNewline >= 0 && Tail[LastNewline] != '\n')
    {
        --LastNewline;
    }
    if (LastNewline < 0 && From > 0)
    {
        return; // head.json's last line does not end where it says: the load reports the log as rewritten
    }
    const int64 Whole = From + LastNewline + 1;
    const TArray<uint8> Torn(Tail.GetData() + LastNewline + 1, Tail.Num() - LastNewline - 1);
    const FString TornPath = FPaths::Combine(Dir, FString::Printf(TEXT("receipts.torn-%s.log"), *FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))));
    TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*ReceiptLogFile, /*bAppend=*/true, /*bAllowRead=*/true));
    if (!FFileHelper::SaveArrayToFile(Torn, *TornPath) || !File || !File->Truncate(Whole) || !File->Flush())
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: the log ends in %d bytes of an unfinished line that could not be cut back"), Torn.Num());
        return;
    }
    InOutLogBytes = Whole;
    UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: the log ended in %d bytes of a line that was never finished; they were moved to %s"), Torn.Num(), *TornPath);
}
}

void FMcpReceiptLedger::LoadLocked()
{
    if (bLoaded)
    {
        return;
    }
    bLoaded = true;
    Frontier.Reset();
    Problems.Reset();
    VerifiedLeaves.Reset();
    VerifiedBytes = 0;
    VerifiedDigest.Reset();
    const FString Dir = DirectoryLocked();
    const FString ReceiptLogPath = FPaths::Combine(Dir, McpLedgerLines::LogName);
    LogBytes = FMath::Max<int64>(0, IFileManager::Get().FileSize(*ReceiptLogPath));
    FHeadFile Head;
    const bool bHead = ReadHeadFile(FPaths::Combine(Dir, McpLedgerLines::HeadName), Head);
    for (const FString& Problem : Head.Problems)
    {
        Problems.AddUnique(Problem);
    }
    CutTornTail(Dir, ReceiptLogPath, bHead && Head.Bytes >= 0 ? Head.Bytes : 0, LogBytes);
    TArray<FString> Found;
    if (!bHead || Head.Bytes < 0 || !Frontier.Restore(Head.Size, Head.Peaks) || McpMerkle::ToHex(Frontier.Root()) != Head.Root)
    {
        RebuildLocked(Dir, bHead, Head.Size, Head.Root, Found);
    }
    else if (Head.Bytes > LogBytes)
    {
        Found.Add(FString::Printf(TEXT("head.json names %lld entries in %lld bytes but the log holds %lld bytes: its tail was cut"), Head.Size, Head.Bytes, LogBytes));
    }
    else if (Head.Bytes < LogBytes)
    {
        // Lines written after head.json last was (an editor stopped between the two writes) carry the tree on; they
        // must start where head.json says its last line ended.
        TArray<uint8> Tail;
        const int64 From = FMath::Max<int64>(0, Head.Bytes - 1);
        if (!McpLedgerLines::ReadFrom(ReceiptLogPath, From, Tail) || (Head.Bytes > 0 && (Tail.IsEmpty() || Tail[0] != '\n')))
        {
            Found.Add(FString::Printf(TEXT("the log does not end a line at byte %lld, where head.json says its entry %lld ends: the log was rewritten"), Head.Bytes, Head.Size));
        }
        else
        {
            McpLedgerLines::ForEachLine(Tail.GetData(), Tail.Num(), 0, [this, &Tail](const McpLedgerLines::FLine& Line) { Frontier.Append(Line.Leaf(Tail.GetData())); });
        }
    }
    for (const FString& Problem : Found)
    {
        Problems.AddUnique(Problem);
    }
    if (!Found.IsEmpty())
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger %s: %s"), *Dir, *FString::Join(Found, TEXT("; ")));
    }
}

void FMcpReceiptLedger::RebuildLocked(const FString& Dir, bool bHead, int64 HeadSize, const FString& HeadRoot, TArray<FString>& OutFound)
{
    Frontier.Reset();
    TArray<uint8> Bytes;
    FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(Dir, McpLedgerLines::LogName), FILEREAD_Silent);
    const uint8* Data = Bytes.GetData();
    TArray<FBlake3Hash> Leaves;
    bool bEdited = false;
    McpLedgerLines::ForEachLine(Data, Bytes.Num(), 0, [&](const McpLedgerLines::FLine& Line)
    {
        const FBlake3Hash Leaf = Line.Leaf(Data);
        if (!Line.Names(Data, Leaf) && !bEdited)
        {
            bEdited = true;
            OutFound.Add(FString::Printf(TEXT("entry %d does not match its leaf hash (edited) when the editor loaded the ledger"), Leaves.Num()));
        }
        Leaves.Add(Leaf);
        Frontier.Append(Leaf);
    });
    if (!bHead)
    {
        return;
    }
    if (HeadSize > Leaves.Num())
    {
        OutFound.Add(FString::Printf(TEXT("head.json names %lld entries but the log holds %d: its tail was cut"), HeadSize, Leaves.Num()));
    }
    else if (HeadSize > 0 && McpMerkle::ToHex(McpMerkle::Root(TConstArrayView<FBlake3Hash>(Leaves.GetData(), static_cast<int32>(HeadSize)))) != HeadRoot)
    {
        OutFound.Add(FString::Printf(TEXT("the first %lld entries no longer give head.json's root: the log was rewritten"), HeadSize));
    }
}
