// Copyright (c) 2025 EngineWire Contributors
//
// Two editors of one project share its receipt ledger: here two ledgers pointed at one folder, each loaded before the
// other appends, as two editor processes are. Each folds in what the other appended before it appends, checks or
// reports its head, so every entry names the position it takes and both read the log intact, with one root. A line the
// other editor never finished (it stopped mid-write) is moved aside by the next append, not joined to it.

#if WITH_DEV_AUTOMATION_TESTS

#include "MCP/Ledger/McpReceiptLedger.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace
{
FMcpLedgerHead AppendFind(FMcpReceiptLedger& Ledger, const TCHAR* Editor, int32 I)
{
    FMcpLedgerEntryInput Input;
    Input.CapabilityId = TEXT("control_actor.find");
    Input.Principal = Editor;
    Input.Status = TEXT("ok");
    Input.Params = MakeShared<FJsonObject>();
    Input.Params->SetStringField(TEXT("name"), FString::Printf(TEXT("Lamp%d"), I));
    return Ledger.Append(Input);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReceiptLedgerSharedTest, "EngineWire.Foundation.Ledger.SharedByEditors",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReceiptLedgerSharedTest::RunTest(const FString&)
{
    AddExpectedError(TEXT("a line that was never finished"), EAutomationExpectedErrorFlags::Contains, 1);
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("LedgerTest"), FGuid::NewGuid().ToString());
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    };
    FMcpReceiptLedger First;
    FMcpReceiptLedger Second;
    First.SetDirectoryForTests(Dir);
    Second.SetDirectoryForTests(Dir);
    TestEqual(TEXT("the second editor starts on an empty log"), Second.Head().Size, static_cast<int64>(0));

    for (int32 I = 0; I < 3; ++I)
    {
        AppendFind(First, TEXT("first"), I);
    }
    const FMcpLedgerHead SecondsFirst = AppendFind(Second, TEXT("second"), 3);
    TestEqual(TEXT("the second editor's entry takes the position after the first's three"), SecondsFirst.Index, static_cast<int64>(3));
    AppendFind(Second, TEXT("second"), 4);
    const FMcpLedgerHead Last = AppendFind(First, TEXT("first"), 5);
    TestEqual(TEXT("and the first editor's next one the position after those"), Last.Index, static_cast<int64>(5));
    TestEqual(TEXT("the second editor's head takes in the first's last entry"), Second.Head().Root, Last.Root);

    for (FMcpReceiptLedger* Editor : {&First, &Second})
    {
        const FMcpLedgerCheck Check = Editor->Check();
        TestTrue(*FString::Printf(TEXT("each editor reads the log intact (%s)"), *Check.Problem), Check.bValid);
        TestTrue(TEXT("six entries with the root the last receipt was given"), Check.Size == 6 && Check.Root == Last.Root && Check.LiveRoot == Last.Root);
        for (int32 I = 0; I < Check.Size; ++I)
        {
            TestTrue(*FString::Printf(TEXT("entry %d names its own position"), I), Check.Json(I).Contains(FString::Printf(TEXT("\"index\":%d,"), I)));
        }
    }

    // The second editor stops in the middle of a line: it is not an entry while unfinished, and the first editor's next
    // append moves its bytes aside before it writes.
    const FString LogFile = FPaths::Combine(Dir, TEXT("receipts.log"));
    FFileHelper::SaveStringToFile(TEXT("0123456789abcdef\t{\"action\":\"fi"), *LogFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                                  &IFileManager::Get(), FILEWRITE_Append);
    TestEqual(TEXT("an unfinished line is no entry"), First.Head().Size, static_cast<int64>(6));
    const FMcpLedgerHead After = AppendFind(First, TEXT("first"), 6);
    TestEqual(TEXT("the next append takes position 6"), After.Index, static_cast<int64>(6));
    FMcpReceiptLedger Restarted;
    Restarted.SetDirectoryForTests(Dir);
    const FMcpLedgerCheck Check = Restarted.Check();
    TestTrue(*FString::Printf(TEXT("an editor started afterwards reads the log intact (%s)"), *Check.Problem), Check.bValid && Check.Size == 7 && Check.Root == After.Root);
    return true;
}

#endif
