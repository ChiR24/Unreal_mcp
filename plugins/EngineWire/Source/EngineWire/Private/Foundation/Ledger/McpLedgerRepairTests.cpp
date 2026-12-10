// Copyright (c) 2025 EngineWire Contributors
//
// A log left by a write the disk cut short before the ledger took such writes back off: a load took the torn bytes
// into the tree as an entry, and the next entry was appended to them with no newline between. The first check puts the
// newline back (FMcpReceiptLedger::SplitTornLinesLocked) and the log reads intact, the torn entry listed as torn. The
// split writes the log in place, so a file another editor opened on it before reads the split log.
//
// And a write the disk cuts short now, whose part written cannot be taken back off either: the next append, in the same
// editor, moves those bytes aside before it writes, so its line is a line of its own.

#if WITH_DEV_AUTOMATION_TESTS

#include "MCP/Ledger/McpReceiptLedger.h"
#include "Foundation/Ledger/McpMerkle.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FMcpLedgerHead AppendSpawn(FMcpReceiptLedger& Ledger, int32 I)
{
    FMcpLedgerEntryInput Input;
    Input.CapabilityId = TEXT("control_actor.spawn");
    Input.Principal = TEXT("test");
    Input.Status = TEXT("ok");
    Input.Params = MakeShared<FJsonObject>();
    Input.Params->SetStringField(TEXT("actorName"), FString::Printf(TEXT("Cube%d"), I));
    return Ledger.Append(Input);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReceiptLedgerSplitTest, "EngineWire.Foundation.Ledger.TornLineSplit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReceiptLedgerSplitTest::RunTest(const FString&)
{
    AddExpectedError(TEXT("held an entry the disk cut short"), EAutomationExpectedErrorFlags::Contains, 1);
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("LedgerTest"), FGuid::NewGuid().ToString());
    FMcpReceiptLedger& Ledger = FMcpReceiptLedger::Get();
    Ledger.SetDirectoryForTests(Dir);
    ON_SCOPE_EXIT
    {
        Ledger.SetDirectoryForTests(FString());
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    };
    const auto Spawn = [&Ledger](int32 I) { return AppendSpawn(Ledger, I); };
    for (int32 I = 0; I < 4; ++I)
    {
        Spawn(I);
    }
    // Entry 2 as the disk cut it: its leaf hash and the start of its entry, then entry 3 with no newline between. The
    // tree holds the bytes that reached the disk for entry 2, as a load read them, and head.json says so.
    const FString LogFile = FPaths::Combine(Dir, TEXT("receipts.log"));
    FString Text;
    FFileHelper::LoadFileToString(Text, *LogFile);
    TArray<FString> Lines;
    Text.ParseIntoArray(Lines, TEXT("\n"), true);
    TestEqual(TEXT("four lines written"), Lines.Num(), 4);
    const FString TornJson = Lines[2].Mid(65, 30);
    McpMerkle::FFrontier Tree;
    for (int32 I = 0; I < 4; ++I)
    {
        const FString Json = I == 2 ? TornJson : Lines[I].Mid(65);
        const FTCHARToUTF8 Utf8(*Json);
        Tree.Append(McpMerkle::LeafHash(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
    }
    Lines[2] = Lines[2].Left(65) + TornJson + Lines[3];
    Lines.RemoveAt(3);
    FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *LogFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    TSharedPtr<FJsonObject> Head = MakeShared<FJsonObject>();
    Head->SetNumberField(TEXT("size"), 4);
    Head->SetStringField(TEXT("root"), McpMerkle::ToHex(Tree.Root()));
    Head->SetNumberField(TEXT("bytes"), static_cast<double>(IFileManager::Get().FileSize(*LogFile)));
    TArray<TSharedPtr<FJsonValue>> Peaks;
    for (const FBlake3Hash& Peak : Tree.GetPeaks())
    {
        Peaks.Add(MakeShared<FJsonValueString>(McpMerkle::ToHex(Peak)));
    }
    Head->SetArrayField(TEXT("peaks"), Peaks);
    FString HeadText;
    FJsonSerializer::Serialize(Head.ToSharedRef(), TJsonWriterFactory<>::Create(&HeadText));
    FFileHelper::SaveStringToFile(HeadText, *FPaths::Combine(Dir, TEXT("head.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Ledger.SetDirectoryForTests(Dir);
    // Another editor of the project that opened the log before the split, to append to it once it may, holds that file:
    // the split writes the log in place, so that file is the log, not one moved away.
    TUniquePtr<IFileHandle> Earlier(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*LogFile, /*bAllowWrite=*/true));
    TArray<uint8> BeforeSplit;
    FFileHelper::LoadFileToArray(BeforeSplit, *LogFile);

    FMcpLedgerCheck Check = Ledger.Check();
    TestTrue(TEXT("after the split the log reads intact"), Check.bValid);
    // A read handle keeps the size the file had when it opened (Unix), so it is compared with that much of the log: the
    // same file, it reads the newline the split put back; a file moved over the log left it reading the old bytes.
    TArray<uint8> OnDisk, ThroughEarlier;
    FFileHelper::LoadFileToArray(OnDisk, *LogFile);
    const int32 Seen = Earlier ? static_cast<int32>(FMath::Min3<int64>(Earlier->Size(), OnDisk.Num(), BeforeSplit.Num())) : 0;
    TestTrue(TEXT("the split changed bytes that file had seen"), Seen > 0 && FMemory::Memcmp(BeforeSplit.GetData(), OnDisk.GetData(), Seen) != 0);
    ThroughEarlier.SetNumUninitialized(Seen);
    TestTrue(TEXT("a file opened on the log before the split reads the split log"),
             Earlier && Seen > 0 && Earlier->Seek(0) && Earlier->Read(ThroughEarlier.GetData(), Seen) &&
                 FMemory::Memcmp(ThroughEarlier.GetData(), OnDisk.GetData(), Seen) == 0);
    Earlier.Reset();
    TestFalse(TEXT("and nothing is left beside the log"), IFileManager::Get().FileExists(*(LogFile + TEXT(".split"))));
    TestEqual(TEXT("four entries again"), Check.Size, static_cast<int64>(4));
    TestEqual(TEXT("with the root head.json holds"), Check.Root, McpMerkle::ToHex(Tree.Root()));
    TestTrue(TEXT("the torn entry is listed as torn"), Check.Torn.Num() == 1 && Check.Torn[0] == 2);
    TestTrue(TEXT("the entry after it reads whole"), Check.Json(3).Contains(TEXT("\"index\":3")));

    // A restart carries the tree on from the rewritten head, and appends join it.
    Ledger.SetDirectoryForTests(Dir);
    const FMcpLedgerHead Last = Spawn(4);
    Check = Ledger.Check();
    TestTrue(TEXT("after a restart and an append it still reads intact"), Check.bValid && Check.Size == 5 && Check.Root == Last.Root);
    TestTrue(TEXT("and still says which entry is torn"), Check.Torn.Num() == 1 && Check.Torn[0] == 2);

    // A torn entry is not a free pass: its bytes are in the root like every other entry's.
    FFileHelper::LoadFileToString(Text, *LogFile);
    FFileHelper::SaveStringToFile(Text.Replace(*(TEXT("\t") + TornJson + TEXT("\n")), *(TEXT("\t") + TornJson.Replace(TEXT("capability"), TEXT("capabilitx")) + TEXT("\n"))), *LogFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Check = Ledger.Check();
    TestFalse(TEXT("an edit of the torn entry is caught"), Check.bValid);
    TestTrue(TEXT("the edit was made"), Text.Contains(TEXT("\t") + TornJson + TEXT("\n")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReceiptLedgerFailedTakeBackTest, "EngineWire.Foundation.Ledger.FailedTakeBack",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReceiptLedgerFailedTakeBackTest::RunTest(const FString&)
{
    AddExpectedError(TEXT("could not be taken back off"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("a line that was never finished"), EAutomationExpectedErrorFlags::Contains, 1);
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("LedgerTest"), FGuid::NewGuid().ToString());
    FMcpReceiptLedger& Ledger = FMcpReceiptLedger::Get();
    Ledger.SetDirectoryForTests(Dir);
    ON_SCOPE_EXIT
    {
        Ledger.FailNextAppendForTests(INDEX_NONE);
        Ledger.SetDirectoryForTests(FString());
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    };
    AppendSpawn(Ledger, 0);
    // The disk fills 100 bytes into entry 1 (past its leaf hash, inside its JSON), and the cut cannot be undone.
    Ledger.FailNextAppendForTests(100);
    TestEqual(TEXT("the cut-short append reports no entry"), AppendSpawn(Ledger, 1).Index, static_cast<int64>(-1));
    const FMcpLedgerHead Next = AppendSpawn(Ledger, 2);
    TestEqual(TEXT("the next append, in the same editor, takes entry 1"), Next.Index, static_cast<int64>(1));
    FMcpLedgerCheck Check = Ledger.Check();
    TestTrue(TEXT("and the log reads intact"), Check.bValid);
    TestTrue(TEXT("with two entries and the root handed out"), Check.Size == 2 && Check.Root == Next.Root);
    TestTrue(TEXT("its line is a line of its own"), Check.Size == 2 && Check.Json(1).StartsWith(TEXT("{")) && Check.Json(1).Contains(TEXT("\"index\":1")));
    TArray<FString> TornFiles;
    IFileManager::Get().FindFiles(TornFiles, *FPaths::Combine(Dir, TEXT("receipts.torn-*.log")), true, false);
    TestEqual(TEXT("the unfinished bytes are kept beside the log"), TornFiles.Num(), 1);
    TestEqual(TEXT("all 100 of them"), TornFiles.Num() == 1 ? IFileManager::Get().FileSize(*FPaths::Combine(Dir, TornFiles[0])) : -1, static_cast<int64>(100));

    // A restart reads the same head.
    Ledger.SetDirectoryForTests(Dir);
    Check = Ledger.Check();
    TestTrue(TEXT("after a restart it still reads intact"), Check.bValid && Check.Size == 2 && Check.Root == Next.Root);
    return true;
}

#endif
