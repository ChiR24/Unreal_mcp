// Copyright (c) 2025 EngineWire Contributors
//
// The restart notice from the records earlier editor processes left: the client that had unsaved work hears once what
// it lost, a client with none hears of the restart alone, a client two gone processes both left hears what each took, a
// client new to this run hears nothing, this process's own record carries a client not heard from yet and replaces the
// gone processes' records at once, a record an earlier process with this pid left or one a stopped editor had taken is
// told too, one this run took already is not told twice, and the same process starting the journal again tells no one.
// Which program runs at a record's pid is matched by name, so an editor's command-line variant is another program.

#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalRestartRecord.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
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

FString Row(const TCHAR* Identity, const TCHAR* Unsaved, int32 Count, const TCHAR* LastCall = TEXT("2026-01-01T09:30:00.000Z"))
{
    return FString::Printf(TEXT("{\"identity\":\"%s\",\"lastCallUtc\":\"%s\",\"runStartUtc\":"
        "\"2026-01-01T09:00:00.000Z\",\"unsaved\":[%s],\"unsavedCount\":%d}"), Identity, LastCall, Unsaved, Count);
}

// A record a process that is gone left, under Name (by default <pid>.json): no process has a pid this high.
FString GoneRun(const FString& Dir, uint32 Pid, const FString& Rows, const FString& Instance = TEXT("0"), const FString& Name = FString())
{
    const FString File = FPaths::Combine(Dir, Name.IsEmpty() ? FString::Printf(TEXT("%u.json"), Pid) : Name);
    FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"pid\":%u,\"instanceId\":\"%s\",\"program\":\"UnrealEditor\","
        "\"runStartUtc\":\"2026-01-01T09:00:00.000Z\",\"clients\":[%s]}"), Pid, *Instance, *Rows), *File);
    return File;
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

    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Tests"),
        FString::Printf(TEXT("restart-notice-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    const FString Own = FPaths::Combine(Dir, FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
    // An earlier editor process left three clients: one with unsaved work, one with none, one silent. Another gone
    // process left a fourth client that the first one also had.
    using McpRestartNoticeTest::Row;
    const FString Gone = McpRestartNoticeTest::GoneRun(Dir, 2147483646u, FString::Join(TArray<FString>{
        Row(TEXT("scoped:restart-a"), TEXT("\"/Game/_McpScratch/McpRestartNeverSaved\",\"/Engine/BasicShapes/Cube\""), 3),
        Row(TEXT("scoped:restart-b"), TEXT(""), 0),
        Row(TEXT("scoped:restart-d"), TEXT("\"/Game/_McpScratch/McpRestartLater\""), 1),
        Row(TEXT("scoped:restart-e"), TEXT("\"/Game/_McpScratch/McpRestartFirst\""), 1) }, TEXT(",")));
    const FString Gone2 = McpRestartNoticeTest::GoneRun(Dir, 2147483645u,
        Row(TEXT("scoped:restart-e"), TEXT("\"/Game/_McpScratch/McpRestartSecond\""), 1, TEXT("2026-01-01T09:45:00.000Z")));
    // An earlier process that had this pid; a record a stopped editor had taken; one this run has taken already.
    const uint32 Pid = FPlatformProcess::GetCurrentProcessId();
    const FString Mine = FApp::GetInstanceId().ToString(EGuidFormats::Digits);
    McpRestartNoticeTest::GoneRun(Dir, Pid, Row(TEXT("scoped:restart-f"), TEXT("\"/Game/_McpScratch/McpRestartSamePid\""), 1));
    const FString Stopped = McpRestartNoticeTest::GoneRun(Dir, 2147483644u, Row(TEXT("scoped:restart-g"), TEXT("\"/Game/_McpScratch/McpRestartTaken\""), 1),
        TEXT("0"), TEXT("2147483644.json.taken-2147483643-0"));
    const FString Ours = McpRestartNoticeTest::GoneRun(Dir, 2147483642u, Row(TEXT("scoped:restart-h"), TEXT(""), 0),
        TEXT("0"), FString::Printf(TEXT("2147483642.json.taken-%u-%s"), Pid, *Mine));
    TestTrue(TEXT("the gone processes' records are written"), FPaths::FileExists(Gone) && FPaths::FileExists(Gone2) && FPaths::FileExists(Stopped));
    StartRunRecord(Dir);
    TestTrue(TEXT("the gone records are taken at once: this run's own record holds their clients"),
        !FPaths::FileExists(Gone) && !FPaths::FileExists(Gone2) && !FPaths::FileExists(Stopped) && !FPaths::FileExists(Ours) && FPaths::FileExists(Own));
    TArray<FString> Left;
    IFileManager::Get().FindFiles(Left, *FPaths::Combine(Dir, TEXT("*")), true, false);
    TestEqual(TEXT("and nothing else is left in the folder"), Left.Num(), 1);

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
    const TArray<FString> Both = Call(TEXT("scoped:restart-e"), TEXT("restart-notice-e1"));
    TestTrue(TEXT("a client two gone processes left hears once what each took, as of its later call"), Both.Num() == 1
        && Both[0].Contains(TEXT("McpRestartFirst (never saved: gone)")) && Both[0].Contains(TEXT("McpRestartSecond (never saved: gone)"))
        && Both[0].Contains(TEXT("2026-01-01T09:45:00.000Z")));
    const TArray<FString> SamePid = Call(TEXT("scoped:restart-f"), TEXT("restart-notice-f1"));
    TestTrue(TEXT("a client of an earlier process that had this pid is told"), SamePid.Num() == 1 && SamePid[0].Contains(TEXT("McpRestartSamePid")));
    const TArray<FString> Taken = Call(TEXT("scoped:restart-g"), TEXT("restart-notice-g1"));
    TestTrue(TEXT("a client of a record a stopped editor had taken is told"), Taken.Num() == 1 && Taken[0].Contains(TEXT("McpRestartTaken")));
    TestEqual(TEXT("a client of a record this run took already is not told again"), Call(TEXT("scoped:restart-h"), TEXT("restart-notice-h1")).Num(), 0);

    // The program at a record's pid: matched by name, folder, extension and case aside; a name the system would not
    // give counts as the same program.
    using RestartParts::SameProgram;
    TestTrue(TEXT("an editor's own program"), SameProgram(TEXT("C:\\UE\\Engine\\Binaries\\Win64\\UNREALEDITOR.EXE"), TEXT("UnrealEditor")));
    TestTrue(TEXT("its command-line variant is its own program too"), SameProgram(TEXT("/opt/UE/Engine/Binaries/Linux/UnrealEditor-Cmd"), TEXT("UnrealEditor-Cmd")));
    TestFalse(TEXT("an editor and its command-line variant are two programs"), SameProgram(TEXT("/opt/UE/UnrealEditor-Cmd"), TEXT("UnrealEditor")));
    TestFalse(TEXT("a pid given to another program"), SameProgram(TEXT("/usr/bin/sleep"), TEXT("UnrealEditor")));
    TestTrue(TEXT("a program the system would not name"), SameProgram(FString(), TEXT("UnrealEditor")));

    // Written: this run's clients, and the silent one as the earlier run left it, for the run after this one; the gone
    // processes' records are this one's now.
    StopRunRecord(true);
    FString Written;
    FFileHelper::LoadFileToString(Written, *Own);
    TestTrue(TEXT("this process writes a record of its own, and the gone ones' are removed"),
        !Written.IsEmpty() && !FPaths::FileExists(Gone) && !FPaths::FileExists(Gone2));
    TestTrue(TEXT("the record names this run's clients"), Written.Contains(TEXT("scoped:restart-a")) && Written.Contains(TEXT("scoped:restart-c")));
    TestTrue(TEXT("and carries the client not heard from yet"), Written.Contains(TEXT("/Game/_McpScratch/McpRestartLater")));
    TestTrue(TEXT("with what it lost then, not what this run told"), !Written.Contains(TEXT("McpRestartNeverSaved")));

    // This process starting the journal again goes on with the same run: its clients hear nothing, the silent one still will.
    StartRunRecord(Dir);
    TestEqual(TEXT("the same process starting again tells its own clients nothing"), Call(TEXT("scoped:restart-a"), TEXT("restart-notice-a3")).Num(), 0);
    const TArray<FString> Later = Call(TEXT("scoped:restart-d"), TEXT("restart-notice-d1"));
    TestTrue(TEXT("the client not told yet still is"), Later.Num() == 1 && Later[0].Contains(TEXT("McpRestartLater (never saved: gone)")));

    StopRunRecord(false);
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    StartRunRecord();
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}
#endif
