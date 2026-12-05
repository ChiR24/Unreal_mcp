// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Ledger/McpMerkle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "MCP/Ledger/McpReceiptLedger.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMerkleTest, "EngineWire.Foundation.Ledger.Merkle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMerkleTest::RunTest(const FString&)
{
    // The engine's FBlake3 is BLAKE3: its published hash of no input.
    TestEqual(TEXT("BLAKE3 of empty input"), McpMerkle::ToHex(FBlake3::HashBuffer(nullptr, 0)),
              FString(TEXT("af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262")));

    TArray<FBlake3Hash> Leaves;
    McpMerkle::FFrontier Frontier;
    for (int32 N = 1; N <= 37; ++N)
    {
        const FString Data = FString::Printf(TEXT("entry %d"), N - 1);
        const FTCHARToUTF8 Utf8(*Data);
        Leaves.Add(McpMerkle::LeafHash(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
        Frontier.Append(Leaves.Last());
        const FBlake3Hash Root = McpMerkle::Root(Leaves);
        TestTrue(FString::Printf(TEXT("frontier root equals the full root at %d"), N), Frontier.Root() == Root);
        McpMerkle::FFrontier Carried;
        TestTrue(FString::Printf(TEXT("a frontier of %d carries on from its peaks"), N), Carried.Restore(N, Frontier.GetPeaks()) && Carried.Root() == Root);
        TestFalse(FString::Printf(TEXT("peaks of %d do not fit %d"), N, N + 1), N % 2 == 0 && Carried.Restore(N + 1, Frontier.GetPeaks()));
        for (int32 I = 0; I < N; ++I)
        {
            const TArray<FBlake3Hash> Proof = McpMerkle::InclusionProof(Leaves, I);
            if (!McpMerkle::VerifyInclusion(Leaves[I], I, N, Proof, Root))
            {
                AddError(FString::Printf(TEXT("inclusion of %d in %d does not verify"), I, N));
            }
            if (N > 1 && McpMerkle::VerifyInclusion(Leaves[(I + 1) % N], I, N, Proof, Root))
            {
                AddError(FString::Printf(TEXT("another leaf passed as %d in %d"), I, N));
            }
        }
        for (int32 M = 1; M <= N; ++M)
        {
            const FBlake3Hash Old = McpMerkle::Root(TConstArrayView<FBlake3Hash>(Leaves.GetData(), M));
            const TArray<FBlake3Hash> Proof = McpMerkle::ConsistencyProof(Leaves, M);
            if (!McpMerkle::VerifyConsistency(M, N, Old, Root, Proof))
            {
                AddError(FString::Printf(TEXT("consistency %d -> %d does not verify"), M, N));
            }
            // A history where entry 0 differed is not a prefix.
            if (M < N && McpMerkle::VerifyConsistency(M, N, McpMerkle::NodeHash(Old, Old), Root, Proof))
            {
                AddError(FString::Printf(TEXT("a forged old root passed consistency %d -> %d"), M, N));
            }
        }
    }
    // Proofs stay logarithmic: 37 leaves need at most 6 hashes.
    TestTrue(TEXT("inclusion proof length is log2"), McpMerkle::InclusionProof(Leaves, 17).Num() <= 6);
    FBlake3Hash Round;
    TestTrue(TEXT("hex round trip"), McpMerkle::FromHex(McpMerkle::ToHex(Leaves[3]), Round) && Round == Leaves[3]);
    TestFalse(TEXT("short hex refused"), McpMerkle::FromHex(TEXT("abc"), Round));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReceiptLedgerTest, "EngineWire.Foundation.Ledger.ReceiptLog",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReceiptLedgerTest::RunTest(const FString&)
{
    AddExpectedError(TEXT("its tail was cut"), EAutomationExpectedErrorFlags::Contains, 0); // the cut log this test makes is reported
    AddExpectedError(TEXT("a line that was never finished"), EAutomationExpectedErrorFlags::Contains, 1); // the torn append below
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("LedgerTest"), FGuid::NewGuid().ToString());
    FMcpReceiptLedger& Ledger = FMcpReceiptLedger::Get();
    Ledger.SetDirectoryForTests(Dir);
    ON_SCOPE_EXIT
    {
        Ledger.SetDirectoryForTests(FString());
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    };
    TArray<FMcpLedgerHead> Heads;
    const auto Spawn = [&Ledger](int32 I)
    {
        FMcpLedgerEntryInput Input;
        Input.CapabilityId = TEXT("control_actor.spawn");
        Input.Principal = TEXT("test");
        Input.Status = I == 3 ? TEXT("error") : TEXT("ok");
        Input.Params = MakeShared<FJsonObject>();
        Input.Params->SetStringField(TEXT("actorName"), FString::Printf(TEXT("Cube%d"), I));
        return Ledger.Append(Input);
    };
    for (int32 I = 0; I < 5; ++I)
    {
        Heads.Add(Spawn(I));
    }
    TestEqual(TEXT("indexes run in order"), Heads.Last().Index, static_cast<int64>(4));
    FMcpLedgerCheck Check = Ledger.Check();
    TestTrue(TEXT("an untouched log reads intact"), Check.bValid);
    TestEqual(TEXT("5 entries"), Check.Size, static_cast<int64>(5));
    TestEqual(TEXT("disk root is the live root"), Check.Root, Heads.Last().Root);
    TestFalse(TEXT("no raw parameter value is written"), Check.Json(0).Contains(TEXT("Cube0")));

    // The params digest is a commitment: the caller's nonce opens it, and without the nonce the value cannot be tried.
    TSharedPtr<FJsonObject> First;
    FString Committed;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Check.Json(0)), First);
    TSharedPtr<FJsonObject> Sent = MakeShared<FJsonObject>();
    Sent->SetStringField(TEXT("actorName"), TEXT("Cube0"));
    TestTrue(TEXT("an entry records its params digest"), First.IsValid() && First->TryGetStringField(TEXT("params"), Committed));
    TestEqual(TEXT("the receipt's nonce and the params give the digest"), Committed, FMcpReceiptLedger::ParamsDigest(Sent, Heads[0].ParamsNonce));
    TestNotEqual(TEXT("the params alone do not"), Committed, FMcpReceiptLedger::ParamsDigest(Sent, FString()));
    TestNotEqual(TEXT("each call has its own nonce"), Heads[0].ParamsNonce, Heads[1].ParamsNonce);

    // A restart carries the tree on from head.json's frontier, and a line written after head.json last was (an editor
    // stopped between the two writes) still joins it.
    const FString HeadFile = FPaths::Combine(Dir, TEXT("head.json"));
    FString HeadBefore;
    FFileHelper::LoadFileToString(HeadBefore, *HeadFile);
    Heads.Add(Spawn(5));
    FFileHelper::SaveStringToFile(HeadBefore, *HeadFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Ledger.SetDirectoryForTests(Dir);
    TestEqual(TEXT("the head after a restart is the head before it"), Ledger.Head().Root, Heads.Last().Root);
    Check = Ledger.Check();
    TestTrue(TEXT("and the log reads intact against it"), Check.bValid && Check.LiveSize == 6);

    // Lines judged before are not judged again while their bytes read the same; an edit among them still shows.
    Heads.Add(Spawn(6));
    Check = Ledger.Check();
    TestTrue(TEXT("a line appended after a check reads intact"), Check.bValid && Check.Size == 7 && Check.Root == Heads.Last().Root);

    // The head a client kept after entry 2 is a prefix of the head now.
    FBlake3Hash Old, New;
    McpMerkle::FromHex(Heads[2].Root, Old);
    McpMerkle::FromHex(Check.Root, New);
    TestTrue(TEXT("an earlier receipt's root is consistent with now"),
             McpMerkle::VerifyConsistency(3, 7, Old, New, McpMerkle::ConsistencyProof(Check.Leaves, 3)));

    // An append the disk cut short (no newline, no head.json after it): the next start moves its bytes aside, so the
    // entry written after it is a line of its own and the log still reads intact.
    const FString ReceiptLogFile = FPaths::Combine(Dir, TEXT("receipts.log"));
    {
        TUniquePtr<IFileHandle> Torn(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*ReceiptLogFile, /*bAppend=*/true));
        const char Partial[] = "0123abcd\t{\"action\":\"package_project\",\"effect\":\"wri";
        TestTrue(TEXT("a torn append is made"), Torn && Torn->Write(reinterpret_cast<const uint8*>(Partial), sizeof(Partial) - 1));
    }
    Ledger.SetDirectoryForTests(Dir);
    Heads.Add(Spawn(7));
    Check = Ledger.Check();
    TestTrue(TEXT("after a torn append and a restart the log reads intact"), Check.bValid && Check.Size == 8 && Check.Root == Heads.Last().Root);
    TArray<FString> TornFiles;
    IFileManager::Get().FindFiles(TornFiles, *FPaths::Combine(Dir, TEXT("receipts.torn-*.log")), true, false);
    TestEqual(TEXT("the unfinished bytes are kept beside the log"), TornFiles.Num(), 1);

    // Edit one entry on disk: its leaf no longer matches, and the root changes.
    const FString LogFile = FPaths::Combine(Dir, TEXT("receipts.log"));
    FString Text;
    FFileHelper::LoadFileToString(Text, *LogFile);
    FFileHelper::SaveStringToFile(Text.Replace(TEXT("\"status\":\"error\""), TEXT("\"status\":\"ok\"")), *LogFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Check = Ledger.Check();
    TestFalse(TEXT("an edited entry is caught"), Check.bValid);
    TestEqual(TEXT("at the entry edited"), Check.FirstBadIndex, static_cast<int64>(3));

    // Drop the last line: the tail cut shows against the live head.
    TArray<FString> Lines;
    Text.ParseIntoArray(Lines, TEXT("\n"), true);
    Lines.Pop();
    FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *LogFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    Check = Ledger.Check();
    TestFalse(TEXT("a cut tail is caught"), Check.bValid);
    TestTrue(TEXT("it says the tail was cut"), Check.Problem.Contains(TEXT("tail was cut")));

    // A restart that finds head.json ahead of the log remembers it too, once however many restarts follow.
    Ledger.SetDirectoryForTests(Dir);
    Check = Ledger.Check();
    TestFalse(TEXT("after a reload the cut is still reported"), Check.bValid);
    for (int32 Restart = 0; Restart < 3; ++Restart)
    {
        Spawn(10 + Restart);
        Ledger.SetDirectoryForTests(Dir);
    }
    TSharedPtr<FJsonObject> Kept;
    FString KeptText;
    FFileHelper::LoadFileToString(KeptText, *HeadFile);
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(KeptText), Kept);
    TArray<FString> Problems;
    TestTrue(TEXT("head.json keeps its problems"), Kept.IsValid() && Kept->TryGetStringArrayField(TEXT("problems"), Problems));
    TestEqual(TEXT("each once, however many restarts"), Problems.Num(), 1);
    TestTrue(TEXT("the cut is the one"), Problems.Num() == 1 && Problems[0].Contains(TEXT("tail was cut")));
    return true;
}
#endif
