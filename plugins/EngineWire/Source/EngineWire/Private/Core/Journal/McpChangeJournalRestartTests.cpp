// Copyright (c) 2025 EngineWire Contributors
//
// The restart notice from the records earlier editor processes left: the client that had unsaved work hears once what
// it lost, a client with none hears of the restart alone, a client two gone processes both left hears what each took, a
// client new to this run hears nothing, this process's own record carries a client not heard from yet and replaces the
// gone processes' records at once, a record an earlier process with this pid left or one a stopped editor had taken is
// told too, and a reply sent after its handler returned tells as well. The same process starting the journal again (the
// subsystem made anew) tells no client twice and still tells one whose replies failed, keeps what its clients left
// unsaved until it is saved, tells a record it took that its own record does not hold yet and drops one it holds, and
// takes a record whose taker's pid another program runs now. Which program runs at a record's pid is matched by name,
// so an editor's command-line variant is another program.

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
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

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
    if (const TFunction<void(bool)> Sent = RestartNoticeOutcome(RequestId)) // the reply reached the client
    {
        Sent(true);
    }
    TArray<FString> Warnings;
    Result->TryGetStringArrayField(TEXT("warnings"), Warnings);
    return Warnings;
}

// One request by Identity that failed: its reply carried nothing.
void Fail(const FString& Identity, const FString& RequestId)
{
    FMcpCapabilityPrincipal Principal;
    Principal.Identity = Identity;
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
    McpChangeJournal::BeginRequest(RequestId, TEXT("inspect get_editor_state"));
    McpChangeJournal::EndRequest();
}

// A change by Identity's call to the package Package.
void Change(const FString& Identity, FName Package)
{
    using namespace McpChangeJournal;
    FMcpCapabilityPrincipal Principal;
    Principal.Identity = Identity;
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
    BeginRequest(TEXT("restart-notice-change"), TEXT("manage_asset set_metadata"));
    Touch(PackageEntry(Package), JournalModified);
    EndRequest();
}

// The record at File, with Taken named as records it holds.
void NameTaken(const FString& File, const FString& Taken)
{
    FString Text;
    TSharedPtr<FJsonObject> Json;
    if (FFileHelper::LoadFileToString(Text, *File) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) && Json.IsValid())
    {
        Json->SetArrayField(TEXT("taken"), {MakeShared<FJsonValueString>(Taken)});
        Text.Reset();
        FJsonSerializer::Serialize(Json.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
        FFileHelper::SaveStringToFile(Text, *File);
    }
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
    // The editor's own record is written now and set aside whole (its calls in flight with it), and put back at the end.
    RestartParts::FRunRecord LiveRun = RestartParts::SetAside();
    // The test runs on a journal of its own, as a subsystem made anew would: the editor's is put back at the end.
    FJournalState Live = MoveTemp(State);
    State = FJournalState();

    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Tests"),
        FString::Printf(TEXT("restart-notice-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    const FString Own = FPaths::Combine(Dir, FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
    // An earlier editor process left clients: one with unsaved work, one with none, one silent, one whose first reply
    // fails and one answered late. Another gone process left a client that the first one also had.
    using McpRestartNoticeTest::Row;
    const FString Gone = McpRestartNoticeTest::GoneRun(Dir, 2147483646u, FString::Join(TArray<FString>{
        Row(TEXT("scoped:restart-a"), TEXT("\"/Game/_McpScratch/McpRestartNeverSaved\",\"/Engine/BasicShapes/Cube\""), 3),
        Row(TEXT("scoped:restart-b"), TEXT(""), 0),
        Row(TEXT("scoped:restart-d"), TEXT("\"/Game/_McpScratch/McpRestartLater\""), 1),
        Row(TEXT("scoped:restart-e"), TEXT("\"/Game/_McpScratch/McpRestartFirst\""), 1),
        Row(TEXT("scoped:restart-k"), TEXT("\"/Game/_McpScratch/McpRestartFailed\""), 1),
        Row(TEXT("scoped:restart-m"), TEXT("\"/Game/_McpScratch/McpRestartLate\""), 1) }, TEXT(",")));
    const FString Gone2 = McpRestartNoticeTest::GoneRun(Dir, 2147483645u,
        Row(TEXT("scoped:restart-e"), TEXT("\"/Game/_McpScratch/McpRestartSecond\""), 1, TEXT("2026-01-01T09:45:00.000Z")));
    // An earlier process that had this pid; a record a stopped editor had taken; one this run has taken already, that its
    // own record does not hold yet.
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
    const TArray<FString> NotHeld = Call(TEXT("scoped:restart-h"), TEXT("restart-notice-h1"));
    TestTrue(TEXT("a client of a record this run took that its own record did not hold yet is told"),
        NotHeld.Num() == 1 && NotHeld[0].Contains(TEXT("You had left nothing unsaved then.")));

    // A reply sent after its handler returned (a ticker's) carries the notice, on a result of its own; the next does not.
    McpRestartNoticeTest::Fail(TEXT("scoped:restart-m"), TEXT("restart-notice-m1"));
    const TSharedPtr<FJsonObject> Sent = MakeShared<FJsonObject>();
    Sent->SetStringField(TEXT("stopped"), TEXT("seconds"));
    const TSharedPtr<FJsonObject> Late = WithRestartNotice(TEXT("restart-notice-m1"), Sent);
    TArray<FString> LateWarnings;
    TestTrue(TEXT("a reply sent later tells of the restart"), Late.IsValid() && Late->TryGetStringArrayField(TEXT("warnings"), LateWarnings) &&
        LateWarnings.Num() == 1 && LateWarnings[0].Contains(TEXT("McpRestartLate (never saved: gone)")) && Late->HasField(TEXT("stopped")));
    TestFalse(TEXT("on a copy: the handler's result is left as it was"), Sent->HasField(TEXT("warnings")));
    if (const TFunction<void(bool)> Reached = RestartNoticeOutcome(TEXT("restart-notice-m1")))
    {
        Reached(true);
    }
    McpRestartNoticeTest::Fail(TEXT("scoped:restart-m"), TEXT("restart-notice-m2"));
    TestTrue(TEXT("a later reply sent late carries none"), WithRestartNotice(TEXT("restart-notice-m2"), nullptr) == nullptr);

    // A client whose first reply failed, and one whose call left a package unsaved, before the journal starts again.
    McpRestartNoticeTest::Fail(TEXT("scoped:restart-k"), TEXT("restart-notice-k1"));
    UPackage* Kept = CreatePackage(*FString::Printf(TEXT("/Game/_McpScratch/McpRestartKept%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Kept->SetDirtyFlag(true);
    McpRestartNoticeTest::Change(TEXT("scoped:restart-a"), Kept->GetFName());
    // And a client that left many files unsaved: every one is kept, not the first ones alone.
    TArray<UPackage*> Many;
    for (int32 Index = 0; Index < 240; ++Index)
    {
        Many.Add(CreatePackage(*FString::Printf(TEXT("/Game/_McpScratch/McpRestartMany%s_%d"), *FGuid::NewGuid().ToString(EGuidFormats::Digits), Index)));
        Many.Last()->SetDirtyFlag(true);
        McpRestartNoticeTest::Change(TEXT("scoped:restart-n"), Many.Last()->GetFName());
    }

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
    TestTrue(TEXT("and the package this run's client left unsaved, with its file"), Written.Contains(TEXT("\"files\"")) && Written.Contains(Kept->GetName()));

    // This process starting the journal again (a journal of its own again) goes on with the same run: its clients hear
    // nothing, the silent one and the one whose reply failed still will. A record this run took that its own record
    // names is held there; a record taken by a pid another program runs now is no live editor's.
    State = FJournalState();
    const FString Held = McpRestartNoticeTest::GoneRun(Dir, 2147483641u, Row(TEXT("scoped:restart-i"), TEXT(""), 0),
        TEXT("0"), FString::Printf(TEXT("2147483641.json.taken-%u-%s-%s"), Pid, *Mine, *RestartParts::OwnProgram()));
    McpRestartNoticeTest::NameTaken(Own, FPaths::GetCleanFilename(Held));
#if PLATFORM_LINUX || PLATFORM_MAC
    uint32 OtherPid = 0;
    FProcHandle Other = FPlatformProcess::CreateProc(TEXT("/bin/sleep"), TEXT("60"), false, true, true, &OtherPid, 0, nullptr, nullptr);
    const FString Reused = McpRestartNoticeTest::GoneRun(Dir, 2147483640u, Row(TEXT("scoped:restart-j"), TEXT(""), 0),
        TEXT("0"), FString::Printf(TEXT("2147483640.json.taken-%u-0-UnrealEditor"), OtherPid));
    const FString Running = McpRestartNoticeTest::GoneRun(Dir, 2147483639u, Row(TEXT("scoped:restart-l"), TEXT(""), 0),
        TEXT("0"), FString::Printf(TEXT("2147483639.json.taken-%u-0-sleep"), OtherPid));
#endif
    StartRunRecord(Dir);
    TestEqual(TEXT("the same process starting again tells its own clients nothing"), Call(TEXT("scoped:restart-a"), TEXT("restart-notice-a3")).Num(), 0);
    const TArray<FString> Later = Call(TEXT("scoped:restart-d"), TEXT("restart-notice-d1"));
    TestTrue(TEXT("the client not told yet still is"), Later.Num() == 1 && Later[0].Contains(TEXT("McpRestartLater (never saved: gone)")));
    const TArray<FString> Failed = Call(TEXT("scoped:restart-k"), TEXT("restart-notice-k2"));
    TestTrue(TEXT("so is the one whose first reply failed"), Failed.Num() == 1 && Failed[0].Contains(TEXT("McpRestartFailed (never saved: gone)")));
    TestEqual(TEXT("a client of a record this run took and holds is not told again"), Call(TEXT("scoped:restart-i"), TEXT("restart-notice-i1")).Num(), 0);
    TestFalse(TEXT("and that record goes"), FPaths::FileExists(Held));
#if PLATFORM_LINUX || PLATFORM_MAC
    TestEqual(TEXT("a client of a record a live editor took is left to it"), Call(TEXT("scoped:restart-l"), TEXT("restart-notice-l1")).Num(), 0);
    TestTrue(TEXT("with its record"), FPaths::FileExists(Running));
    TestEqual(TEXT("a client of a record taken by a pid another program runs now is told"), Call(TEXT("scoped:restart-j"), TEXT("restart-notice-j1")).Num(), 1);
    TestFalse(TEXT("and that record is this run's"), FPaths::FileExists(Reused));
    FPlatformProcess::TerminateProc(Other);
    FPlatformProcess::WaitForProc(Other);
    FPlatformProcess::CloseProc(Other);
#endif

    // What this run's client left unsaved before the journal started again stays in the record until it is saved.
    StopRunRecord(true);
    Written.Reset();
    FFileHelper::LoadFileToString(Written, *Own);
    TestTrue(TEXT("the package left unsaved before the journal started again stays in the record"), Written.Contains(Kept->GetName()));
    TestTrue(TEXT("and every one of the many files another client left unsaved"),
        !Many.ContainsByPredicate([&Written](const UPackage* Each) { return !Written.Contains(Each->GetName()); }));
    for (UPackage* Each : Many)
    {
        if (Each != Many.Last())
        {
            Each->SetDirtyFlag(false); // saved, all but one
            NoteClean(Each->GetFName());
        }
    }
    StartRunRecord(Dir);
    Kept->SetDirtyFlag(false); // saved
    NoteClean(Kept->GetFName());
    StopRunRecord(true);
    Written.Reset();
    FFileHelper::LoadFileToString(Written, *Own);
    TestTrue(TEXT("and goes once it is saved"), !Written.IsEmpty() && !Written.Contains(Kept->GetName()));
    TestTrue(TEXT("the one of the many files not saved still is in the record, and the saved ones are not"),
        Written.Contains(Many.Last()->GetName()) && !Written.Contains(Many[0]->GetName()));
    Many.Last()->SetDirtyFlag(false);

    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    State = MoveTemp(Live);
    PublishSeq(State.Seq);
    RestartParts::PutBack(MoveTemp(LiveRun));
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}
#endif
