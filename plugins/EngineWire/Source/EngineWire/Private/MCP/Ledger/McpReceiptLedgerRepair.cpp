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

bool FMcpReceiptLedger::SplitTornLinesLocked(const FMcpLedgerCheck& Check)
{
    const TArray<uint8>& Bytes = Check.Bytes;
    TArray<uint8> Rewritten;
    Rewritten.Reserve(Bytes.Num() + Check.SplitAt.Num());
    int64 Copied = 0;
    for (const int64 At : Check.SplitAt)
    {
        if (At <= Copied || At >= Bytes.Num())
        {
            return false;
        }
        Rewritten.Append(Bytes.GetData() + Copied, static_cast<int32>(At - Copied));
        Rewritten.Add('\n');
        Copied = At;
    }
    Rewritten.Append(Bytes.GetData() + Copied, static_cast<int32>(Bytes.Num() - Copied));

    // Written aside and moved over, so a failure leaves the log as it was.
    const FString Dir = DirectoryLocked();
    const FString LedgerLogPath = FPaths::Combine(Dir, McpLedgerLines::LogName);
    const FString Temp = LedgerLogPath + TEXT(".split");
    if (!FFileHelper::SaveArrayToFile(Rewritten, *Temp) || !IFileManager::Get().Move(*LedgerLogPath, *Temp, /*Replace=*/true))
    {
        IFileManager::Get().Delete(*Temp, false, false, true);
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: %d line(s) holding a torn entry and the next one could not be split"), Check.SplitAt.Num());
        return false;
    }
    LogBytes = Rewritten.Num();
    VerifiedDigest.Reset();
    VerifiedBytes = 0;
    VerifiedLeaves.Reset();
    WriteHeadLocked();
    UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Receipt ledger: %d line(s) held an entry the disk cut short and the next one; the newline between them was put back"),
           Check.SplitAt.Num());
    return true;
}
