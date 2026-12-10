// Copyright (c) 2025 EngineWire Contributors
//
// FMcpReceiptLedger::SplitTornLinesLocked (McpReceiptLedger.h). Before the ledger took a cut-short write back off the
// log, a write the disk cut short stayed in it with no newline, and the next load read its bytes as the log's last line
// and took them into the tree. The next entry was then appended to it: one line holding two entries, which read as one
// edited entry for good. The newline between them is put back. No byte and no leaf changes, so the root and every head
// handed out before stay provable; the torn entry is judged by the root and listed as torn by every check.

#include "MCP/Ledger/McpReceiptLedger.h"
#include "MCP/Ledger/McpReceiptLedgerLines.h"

#include "EngineWireLog.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

bool FMcpReceiptLedger::SplitTornLinesLocked(const FMcpLedgerCheck& Check, IFileHandle* Held)
{
    // Only the bytes from the first split on change: read through the held log, any unfinished append after its last
    // line included, so that stays where it is for the next load to move aside.
    const int64 First = Check.SplitAt.IsEmpty() ? 0 : Check.SplitAt[0];
    TArray<uint8> Was;
    if (!Held || First <= 0 || !McpLedgerLines::ReadFrom(Held, First, Was) || First + Was.Num() < Check.Bytes.Num())
    {
        return false;
    }
    TArray<uint8> Rewritten;
    Rewritten.Reserve(Was.Num() + Check.SplitAt.Num());
    int64 Copied = First;
    for (int32 I = 0; I < Check.SplitAt.Num(); ++I)
    {
        const int64 At = Check.SplitAt[I];
        if ((I > 0 && At <= Copied) || At >= Check.Bytes.Num())
        {
            return false;
        }
        Rewritten.Append(Was.GetData() + (Copied - First), static_cast<int32>(At - Copied));
        Rewritten.Add('\n');
        Copied = At;
    }
    Rewritten.Append(Was.GetData() + (Copied - First), static_cast<int32>(Was.Num() - (Copied - First)));

    // Written in place through the held log, not as a new file moved over it: another editor of the project waiting to
    // append holds the file it opened, and a line it appended to a file moved away would reach no log. The bytes from the
    // first split on are kept beside the log first, so a write cut short is put back, or, failing that, they are kept.
    const FString LedgerLogPath = FPaths::Combine(DirectoryLocked(), McpLedgerLines::LogName);
    const FString Aside = LedgerLogPath + TEXT(".split");
    if (!FFileHelper::SaveArrayToFile(Was, *Aside))
    {
        IFileManager::Get().Delete(*Aside, false, false, true);
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: %d line(s) holding a torn entry and the next one could not be split"), Check.SplitAt.Num());
        return false;
    }
    if (!Held->Seek(First) || !Held->Write(Rewritten.GetData(), Rewritten.Num()) || !Held->Flush())
    {
        const bool bPutBack = Held->Seek(First) && Held->Write(Was.GetData(), Was.Num()) && Held->Truncate(First + Was.Num()) && Held->Flush();
        if (bPutBack)
        {
            IFileManager::Get().Delete(*Aside, false, false, true);
        }
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: %d line(s) holding a torn entry and the next one could not be split%s"), Check.SplitAt.Num(),
               bPutBack ? TEXT("") : *FString::Printf(TEXT(", and the log from byte %lld could not be put back: those bytes are kept in %s"), First, *Aside));
        bLoaded = bLoaded && bPutBack;
        return false;
    }
    IFileManager::Get().Delete(*Aside, false, false, true);
    LogBytes = Check.Bytes.Num() + Check.SplitAt.Num();
    VerifiedDigest.Reset();
    VerifiedBytes = 0;
    VerifiedLeaves.Reset();
    WriteHeadLocked();
    UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: %d line(s) held an entry the disk cut short and the next one; the newline between them was put back"),
           Check.SplitAt.Num());
    return true;
}
