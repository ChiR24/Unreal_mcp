// Copyright (c) 2025 EngineWire Contributors
//
// The restart notice from a record an earlier editor run left: the client that had unsaved work hears once what it
// lost, a client with none hears of the restart alone, a client new to this run hears nothing, the record carries a
// client not heard from yet, and the same process starting the journal again tells no one.

#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalRestartNoticeTest, "EngineWire.Core.ChangeJournal.RestartNotice",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpRestartNoticeTest
{
// One request by Identity, outermost, answered at once: the warnings its reply gained.
TArray<FString> Call(const FString& Identity, const FString& RequestId)
{
    using namespace McpChangeJournal;
    FMcpCapabilityPrincipal Principal;
    Principal.Identity = Identity;
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
    BeginRequest(RequestId, TEXT("inspect get_editor_state"));
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    AddRestartNotice(RequestId, Result);
    EndRequest();
    TArray<FString> Warnings;
    Result->TryGetStringArrayField(TEXT("warnings"), Warnings);
    return Warnings;
}

FString Row(const TCHAR* Identity, const TCHAR* Unsaved, int32 Count)
{
    return FString::Printf(TEXT("{\"identity\":\"%s\",\"lastCallUtc\":\"2026-01-01T09:30:00.000Z\",\"runStartUtc\":"
        "\"2026-01-01T09:00:00.000Z\",\"unsaved\":[%s],\"unsavedCount\":%d}"), Identity, Unsaved, Count);
}
} // namespace McpRestartNoticeTest

bool FMcpChangeJournalRestartNoticeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    using McpRestartNoticeTest::Call;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    StopRunRecord(true); // the editor's own record is written now and read back at the end

    const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Tests"),
        FString::Printf(TEXT("restart-notice-%s.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    // An earlier editor process (not this one) left three clients: one with unsaved work, one with none, one silent.
    const FString Earlier = FString::Printf(TEXT("{\"pid\":%u,\"runStartUtc\":\"2026-01-01T09:00:00.000Z\",\"clients\":[%s,%s,%s]}"),
        FPlatformProcess::GetCurrentProcessId() + 1,
        *McpRestartNoticeTest::Row(TEXT("scoped:restart-a"), TEXT("\"/Game/_McpScratch/McpRestartNeverSaved\",\"/Engine/BasicShapes/Cube\""), 3),
        *McpRestartNoticeTest::Row(TEXT("scoped:restart-b"), TEXT(""), 0),
        *McpRestartNoticeTest::Row(TEXT("scoped:restart-d"), TEXT("\"/Game/_McpScratch/McpRestartLater\""), 1));
    TestTrue(TEXT("the earlier run's record is written"), FFileHelper::SaveStringToFile(Earlier, *Path));
    StartRunRecord(Path);

    const TArray<FString> First = Call(TEXT("scoped:restart-a"), TEXT("restart-notice-a1"));
    const FString Notice = First.Num() == 1 ? First[0] : FString();
    TestEqual(TEXT("its first reply carries one notice"), First.Num(), 1);
    TestTrue(TEXT("it says the editor restarted since the client's previous call"),
        Notice.Contains(TEXT("restarted since your previous call")) && Notice.Contains(TEXT("2026-01-01T09:30:00.000Z")));
    TestTrue(TEXT("a package never saved is gone"), Notice.Contains(TEXT("/Game/_McpScratch/McpRestartNeverSaved (never saved: gone)")));
    TestTrue(TEXT("a saved one is back at its last save"), Notice.Contains(TEXT("/Engine/BasicShapes/Cube (back to its last save)")));
    TestTrue(TEXT("what the record could not list is counted"), Notice.Contains(TEXT("and 1 more")));
    TestEqual(TEXT("its second reply carries none"), Call(TEXT("scoped:restart-a"), TEXT("restart-notice-a2")).Num(), 0);
    const TArray<FString> Clean = Call(TEXT("scoped:restart-b"), TEXT("restart-notice-b1"));
    TestTrue(TEXT("a client that left nothing unsaved hears of the restart alone"),
        Clean.Num() == 1 && Clean[0].Contains(TEXT("You had left nothing unsaved then.")));
    TestEqual(TEXT("a client new to this run hears nothing"), Call(TEXT("scoped:restart-c"), TEXT("restart-notice-c1")).Num(), 0);

    // Written: this run's three clients, and the silent one as the earlier run left it, for the run after this one.
    StopRunRecord(true);
    FString Written;
    FFileHelper::LoadFileToString(Written, *Path);
    TestTrue(TEXT("the record names this run's clients"), Written.Contains(TEXT("scoped:restart-a")) && Written.Contains(TEXT("scoped:restart-c")));
    TestTrue(TEXT("and carries the client not heard from yet"), Written.Contains(TEXT("/Game/_McpScratch/McpRestartLater")));
    TestTrue(TEXT("with what it lost then, not what this run told"), !Written.Contains(TEXT("McpRestartNeverSaved")));

    // This process starting the journal again goes on with the same run: its clients hear nothing, the silent one still will.
    StartRunRecord(Path);
    TestEqual(TEXT("the same process starting again tells its own clients nothing"), Call(TEXT("scoped:restart-a"), TEXT("restart-notice-a3")).Num(), 0);
    const TArray<FString> Later = Call(TEXT("scoped:restart-d"), TEXT("restart-notice-d1"));
    TestTrue(TEXT("the client not told yet still is"), Later.Num() == 1 && Later[0].Contains(TEXT("McpRestartLater (never saved: gone)")));

    StopRunRecord(false);
    IFileManager::Get().Delete(*Path);
    StartRunRecord();
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}
#endif
