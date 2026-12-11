// Copyright (c) 2025 EngineWire Contributors
//
// Which reply tells a client of an editor restart, and which records tell it. Any call of the client may be the one whose
// reply tells it (a call answered later than a second one, which failed, still does), a reply that never reached the
// client (its call cancelled or expired) leaves it to tell on a later reply, and one that did leaves none to tell. A record
// that an editor took and that its own record holds is told from that record alone, even where that editor stopped before
// it could remove it and its own record lies taken too: a client that editor told hears nothing again, and what the record
// could not list is counted once. The record keeps what a client lost until the reply that told it is known to have
// reached it, so a run that stops before then tells it again. A record that cannot be read for now stays for a later run,
// and a taker's record that came to name a record only after the folder was first read still holds it, also while another
// editor takes that taker's record as it is looked up. A pid the system gave to another process of the same program after
// the editor that wrote a record stopped is no editor. A record at the editor's own name that cannot be read is set aside,
// never written over, and told once it can be read. A reply that a later call replays leaves the notice out. The editor's
// own record, its calls in flight with it, is as it was after.

#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Core/Journal/McpChangeJournalRestartRecord.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <atomic>
#if PLATFORM_LINUX || PLATFORM_MAC
#include <sys/stat.h>
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalRestartDeliveryTest, "EngineWire.Core.ChangeJournal.RestartDelivery",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpRestartDeliveryTest
{
// A call by Identity whose handler returned without a reply: its reply comes later, or never.
void Start(const FString& Identity, const FString& RequestId)
{
    FMcpCapabilityPrincipal Principal;
    Principal.Identity = Identity;
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
    McpChangeJournal::BeginRequest(RequestId, TEXT("inspect get_editor_state"));
    McpChangeJournal::EndRequest();
}

// The successful reply to RequestId, sent after its handler returned: the restart notice it carries, or nothing.
FString Notice(const FString& RequestId)
{
    const TSharedPtr<FJsonObject> Reply = McpChangeJournal::WithRestartNotice(RequestId, nullptr);
    TArray<FString> Warnings;
    return Reply.IsValid() && Reply->TryGetStringArrayField(TEXT("warnings"), Warnings) && Warnings.Num() == 1 ? Warnings[0] : FString();
}

FString Row(const FString& Identity, const FString& Unsaved, int32 Count)
{
    return FString::Printf(TEXT("{\"identity\":\"%s\",\"lastCallUtc\":\"2026-01-01T09:30:00.000Z\",\"runStartUtc\":"
        "\"2026-01-01T09:00:00.000Z\",\"unsaved\":[%s],\"unsavedCount\":%d}"), *Identity, *Unsaved, Count);
}

// A record of a process that is gone (no process has a pid this high, unless Writer names another), under Name, naming
// Taken as records it holds.
FString Record(const FString& Dir, const FString& Name, uint32 Pid, const FString& Rows, const FString& Taken = FString(),
    const FString& Writer = TEXT("\"instanceId\":\"0\",\"program\":\"UnrealEditor\""))
{
    const FString File = FPaths::Combine(Dir, Name);
    FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"pid\":%u,%s,\"runStartUtc\":\"2026-01-01T09:00:00.000Z\",\"clients\":[%s],"
        "\"taken\":[%s]}"), Pid, *Writer, *Rows, Taken.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("\"%s\""), *Taken)), *File);
    return File;
}

#if PLATFORM_LINUX || PLATFORM_MAC
void SetReadable(const FString& File, bool bReadable)
{
    chmod(TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(File)), bReadable ? 0644 : 0);
}

// A process of another program at a pid of its own (started now, so after any record of this test was written), and its
// program's name as a record gives it.
FProcHandle Other(uint32& Pid, FString& Program)
{
    FProcHandle Handle = FPlatformProcess::CreateProc(TEXT("/bin/sleep"), TEXT("120"), false, true, true, &Pid, 0, nullptr, nullptr);
    for (int32 Wait = 0; Wait < 200 && (Program.IsEmpty() || Program == McpChangeJournal::RestartParts::OwnProgram()); ++Wait)
    {
        Program = FPaths::GetBaseFilename(FPlatformProcess::GetApplicationName(Pid));
        FPlatformProcess::Sleep(0.01f);
    }
    return Handle;
}
#endif
} // namespace McpRestartDeliveryTest

bool FMcpChangeJournalRestartDeliveryTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    using namespace McpRestartDeliveryTest;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    RestartParts::Record().Pending.Add(TEXT("delivery-live"), TEXT("scoped:delivery-live")); // a call of the editor's in flight
    RestartParts::FRunRecord LiveRun = RestartParts::SetAside(); // written, and put back whole at the end
    // A journal of its own, as a subsystem made anew would have: the editor's is put back at the end.
    FJournalState Live = MoveTemp(State);
    State = FJournalState();
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Tests"),
        FString::Printf(TEXT("restart-delivery-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));

    // A gone run's clients, one per case.
    Record(Dir, TEXT("2147483622.json"), 2147483622u, FString::Join(TArray<FString>{
        Row(TEXT("scoped:delivery-z"), TEXT("\"/Game/_McpScratch/McpDeliveryInFlight\""), 1),
        Row(TEXT("scoped:delivery-w"), TEXT("\"/Game/_McpScratch/McpDeliveryCancelled\""), 1) }, TEXT(",")));
    // A record an editor took and holds in its own record, which another editor took in turn: both stopped before either
    // could remove the record it took. The first editor told one of its clients; the other had more unsaved places than
    // a record lists. The taken record's name comes first in the folder.
    TArray<FString> Places;
    for (int32 Index = 0; Index < 20; ++Index)
    {
        Places.Add(FString::Printf(TEXT("\"/Game/_McpScratch/McpDeliveryHeld%d\""), Index));
    }
    const FString Many = Row(TEXT("scoped:delivery-x"), FString::Join(Places, TEXT(",")), 21);
    const FString First = Record(Dir, TEXT("2147483620.json.taken-2147483631-0-UnrealEditor"), 2147483620u,
        Many + TEXT(",") + Row(TEXT("scoped:delivery-y"), TEXT("\"/Game/_McpScratch/McpDeliveryToldOnce\""), 1));
    Record(Dir, TEXT("2147483631.json.taken-2147483632-0-UnrealEditor"), 2147483631u, Many, FPaths::GetCleanFilename(First));
    // And one an editor took and holds in its own record, which no editor took yet.
    const FString Second = Record(Dir, TEXT("2147483621.json.taken-2147483633-0-UnrealEditor"), 2147483621u,
        Row(TEXT("scoped:delivery-u"), TEXT("\"/Game/_McpScratch/McpDeliveryHeldPlain\""), 1) + TEXT(",") +
        Row(TEXT("scoped:delivery-t"), TEXT("\"/Game/_McpScratch/McpDeliveryToldPlain\""), 1));
    Record(Dir, TEXT("2147483633.json"), 2147483633u,
        Row(TEXT("scoped:delivery-u"), TEXT("\"/Game/_McpScratch/McpDeliveryHeldPlain\""), 1), FPaths::GetCleanFilename(Second));
    // A record that cannot be read for now (another program holds it), and a file read whole that is no record.
    const FString Unreadable = Record(Dir, TEXT("2147483624.json"), 2147483624u,
        Row(TEXT("scoped:delivery-k"), TEXT("\"/Game/_McpScratch/McpDeliveryUnreadable\""), 1));
    const FString Broken = FPaths::Combine(Dir, TEXT("2147483625.json"));
    FFileHelper::SaveStringToFile(TEXT("{\"pid\":2147483625,\"clients\":["), *Broken);
#if PLATFORM_LINUX || PLATFORM_MAC
    SetReadable(Unreadable, false);
    // One at this editor's own name that cannot be read for now, left by a gone process the system gave this pid before.
    const uint32 OwnPid = FPlatformProcess::GetCurrentProcessId();
    const FString OwnName = Record(Dir, FString::Printf(TEXT("%u.json"), OwnPid), OwnPid, Row(TEXT("scoped:delivery-p"),
        TEXT("\"/Game/_McpScratch/McpDeliveryOwnName\""), 1), FString(), TEXT("\"instanceId\":\"6\",\"program\":\"UnrealEditor\""));
    const FString SetAside = FString::Printf(TEXT("%s.taken-%u-%s-%s"), *OwnName, OwnPid, *RestartParts::OwnInstance(), *RestartParts::OwnProgram());
    SetReadable(OwnName, false);
    // Pids gone editors had, given since to processes of their program started after them: one editor's own record (it
    // had taken another, and told one of its clients), one started when the writer did (that writer runs still), and one
    // whose record gives no start (the program alone decides).
    uint32 Reused = 0, Running = 0, Unknown = 0;
    FString Program, RunningProgram, UnknownProgram;
    TArray<FProcHandle> Others = { Other(Reused, Program), Other(Running, RunningProgram), Other(Unknown, UnknownProgram) };
    const FString Claim = FString::Printf(TEXT("2147483627.json.taken-%u-7-%s"), Reused, *Program);
    Record(Dir, Claim, 2147483627u, Row(TEXT("scoped:delivery-q"), TEXT("\"/Game/_McpScratch/McpDeliveryReused\""), 1) + TEXT(",") +
        Row(TEXT("scoped:delivery-s"), TEXT("\"/Game/_McpScratch/McpDeliveryReusedTold\""), 1));
    Record(Dir, FString::Printf(TEXT("%u.json"), Reused), Reused, Row(TEXT("scoped:delivery-q"),
        TEXT("\"/Game/_McpScratch/McpDeliveryReused\""), 1), Claim, FString::Printf(TEXT("\"instanceId\":\"7\",\"program\":\"%s\",\"processStart\":\"%llu\""),
        *Program, RestartParts::ProcessStart(Reused) + 1));
    const FString Alive = Record(Dir, FString::Printf(TEXT("%u.json"), Running), Running, Row(TEXT("scoped:delivery-l"),
        TEXT("\"/Game/_McpScratch/McpDeliveryRunning\""), 1), FString(), FString::Printf(TEXT("\"instanceId\":\"8\",\"program\":\"%s\",\"processStart\":\"%llu\""),
        *RunningProgram, RestartParts::ProcessStart(Running)));
    const FString Older = Record(Dir, FString::Printf(TEXT("%u.json"), Unknown), Unknown, Row(TEXT("scoped:delivery-o"),
        TEXT("\"/Game/_McpScratch/McpDeliveryNoStart\""), 1), FString(), FString::Printf(TEXT("\"instanceId\":\"9\",\"program\":\"%s\""), *UnknownProgram));
#endif
    StartRunRecord(Dir);

    // Two calls of one client in flight: the second fails, the first answers later and tells.
    Start(TEXT("scoped:delivery-z"), TEXT("delivery-z1"));
    Start(TEXT("scoped:delivery-z"), TEXT("delivery-z2"));
    TestTrue(TEXT("a call answered after a later one of the same client still tells it"),
        Notice(TEXT("delivery-z1")).Contains(TEXT("McpDeliveryInFlight (never saved: gone)")));

    // A taken record its taker's own record holds is told from that record alone.
    Start(TEXT("scoped:delivery-x"), TEXT("delivery-x1"));
    const FString Held = Notice(TEXT("delivery-x1"));
    TestTrue(TEXT("a client of a held record is told once"), Held.Contains(TEXT("McpDeliveryHeld0 (never saved: gone)")));
    TestTrue(TEXT("what the record could not list is counted once"), Held.Contains(TEXT(", and 13 more")));
    Start(TEXT("scoped:delivery-y"), TEXT("delivery-y1"));
    TestTrue(TEXT("a client the taker told hears nothing again"), Notice(TEXT("delivery-y1")).IsEmpty());
    Start(TEXT("scoped:delivery-u"), TEXT("delivery-u1"));
    TestTrue(TEXT("a client of a held record no editor took yet is told"), Notice(TEXT("delivery-u1")).Contains(TEXT("McpDeliveryHeldPlain")));
    Start(TEXT("scoped:delivery-t"), TEXT("delivery-t1"));
    TestTrue(TEXT("and one its taker told hears nothing again"), Notice(TEXT("delivery-t1")).IsEmpty());
    TestTrue(TEXT("and the held records go"), !FPaths::FileExists(First) && !FPaths::FileExists(Second));

    // A taken record whose taker's own record came to name it only after the folder was first read, its taker stopped
    // before it could remove it: told from that record alone.
    const FString LateDir = FPaths::Combine(Dir, TEXT("late"));
    const FString Late = Record(LateDir, TEXT("2147483628.json.taken-2147483635-0-UnrealEditor"), 2147483628u,
        Row(TEXT("scoped:delivery-v"), TEXT("\"/Game/_McpScratch/McpDeliveryLate\""), 1));
    Record(LateDir, TEXT("2147483635.json"), 2147483635u, Row(TEXT("scoped:delivery-v"), TEXT("\"/Game/_McpScratch/McpDeliveryLate\""), 1),
        FPaths::GetCleanFilename(Late));
    RestartParts::FRunRecord AsFirstRead; // no record named it yet
    RestartParts::Load(AsFirstRead, FPaths::Combine(LateDir, TEXT("2147483628.json")), Late, 2147483635u, TEXT("0"), TEXT("UnrealEditor"));
    TestTrue(TEXT("a taken record its gone taker's record names now is not read again, and goes"),
        !AsFirstRead.Previous.Contains(TEXT("scoped:delivery-v")) && AsFirstRead.Taken.Num() == 0 && !FPaths::FileExists(Late));
    // And while other editors take that taker's record (renames, one every half millisecond) as it is looked up.
    const FString Moving = Record(LateDir, TEXT("2147483636.json"), 2147483636u, FString(), TEXT("2147483629.json.taken-2147483636-7-UnrealEditor"),
        TEXT("\"instanceId\":\"7\",\"program\":\"UnrealEditor\""));
    const FString MovedTo = Moving + TEXT(".taken-2147483637-8-UnrealEditor");
    std::atomic<bool> bStop{false};
    std::atomic<int32> Renames{0};
    TFuture<void> Taking = Async(EAsyncExecution::Thread, [&bStop, &Renames, &Moving, &MovedTo]() {
        for (bool bThere = true; !bStop.load(); bThere = !bThere, Renames.fetch_add(1))
        {
            IFileManager::Get().Move(bThere ? *MovedTo : *Moving, bThere ? *Moving : *MovedTo, true, true, false, true);
            FPlatformProcess::SleepNoStats(0.0005f);
        }
    });
    int32 Lost = 0;
    while (Renames.load() < 400)
    {
        Lost += RestartParts::TakerRecord(LateDir, 2147483636u, TEXT("7")).IsValid() ? 0 : 1;
    }
    bStop = true;
    Taking.Wait();
    TestEqual(TEXT("a taker's record another editor takes as it is looked up is found every time"), Lost, 0);

    // A record that cannot be read for now stays, for a later run; a file read whole that is no record goes.
    TestFalse(TEXT("a file read whole that is no record goes"), FPaths::FileExists(Broken));
#if PLATFORM_LINUX || PLATFORM_MAC
    Start(TEXT("scoped:delivery-k"), TEXT("delivery-k1"));
    TestTrue(TEXT("a record that cannot be read for now stays, its client told nothing yet"),
        FPaths::FileExists(Unreadable) && Notice(TEXT("delivery-k1")).IsEmpty());
    SetReadable(Unreadable, true);

    // An editor's record at a pid the system gave since to a process of the same program, started later, is a gone
    // editor's: taken, with the record it holds, and its client told once. One started when its writer did, or one that
    // gives no start, is a live editor's.
    Start(TEXT("scoped:delivery-q"), TEXT("delivery-q1"));
    TestTrue(TEXT("a client of an editor whose pid runs another process of its program now is told"),
        Notice(TEXT("delivery-q1")).Contains(TEXT("McpDeliveryReused (never saved: gone)")));
    Start(TEXT("scoped:delivery-s"), TEXT("delivery-s1"));
    TestTrue(TEXT("and one that editor told hears nothing again"), Notice(TEXT("delivery-s1")).IsEmpty());
    TestFalse(TEXT("and the record it held goes"), FPaths::FileExists(FPaths::Combine(Dir, Claim)));
    Start(TEXT("scoped:delivery-l"), TEXT("delivery-l1"));
    Start(TEXT("scoped:delivery-o"), TEXT("delivery-o1"));
    TestTrue(TEXT("a record whose writer runs still, or that gives no start, is left to it"),
        Notice(TEXT("delivery-l1")).IsEmpty() && Notice(TEXT("delivery-o1")).IsEmpty() && FPaths::FileExists(Alive) && FPaths::FileExists(Older));
    for (FProcHandle& Handle : Others)
    {
        FPlatformProcess::TerminateProc(Handle, true);
        FPlatformProcess::CloseProc(Handle);
    }
#endif

    // A reply that never reached its client (its call cancelled) leaves it to tell; one that did leaves none.
    Start(TEXT("scoped:delivery-w"), TEXT("delivery-w1"));
    TestFalse(TEXT("the cancelled call's reply tells"), Notice(TEXT("delivery-w1")).IsEmpty());
    const TFunction<void(bool)> Cancelled = RestartNoticeOutcome(TEXT("delivery-w1"));
    TestTrue(TEXT("and asks whether it reached the client"), static_cast<bool>(Cancelled));
    if (Cancelled)
    {
        Cancelled(false);
    }
    Start(TEXT("scoped:delivery-w"), TEXT("delivery-w2"));
    TestTrue(TEXT("the client's next reply tells it"), Notice(TEXT("delivery-w2")).Contains(TEXT("McpDeliveryCancelled (never saved: gone)")));
    const TFunction<void(bool)> Reached = RestartNoticeOutcome(TEXT("delivery-w2"));
    TestTrue(TEXT("and asks too whether that reply reached the client"), static_cast<bool>(Reached));
    // The record written while that reply is on its way still holds what the client lost; once it arrived, no longer.
    const FString Own = FPaths::Combine(Dir, FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
    FString Written;
    RestartParts::Flush(true);
    FFileHelper::LoadFileToString(Written, *Own);
    TestTrue(TEXT("while the reply that told the client is on its way, the record still holds what it lost"),
        Written.Contains(TEXT("McpDeliveryCancelled")));
    if (Reached)
    {
        Reached(true);
    }
    Written.Reset();
    RestartParts::Flush(true);
    FFileHelper::LoadFileToString(Written, *Own);
    TestFalse(TEXT("and once that reply reached it, the record no longer does"), Written.Contains(TEXT("McpDeliveryCancelled")));
    Start(TEXT("scoped:delivery-w"), TEXT("delivery-w3"));
    TestTrue(TEXT("and once that reply reached it, no later one does"), Notice(TEXT("delivery-w3")).IsEmpty());
    TestFalse(TEXT("a reply that told no one asks nothing"), static_cast<bool>(RestartNoticeOutcome(TEXT("delivery-w3"))));

    // A reply a later call replays (a keyed call's receipt) repeats what the call did, never the notice.
    const FString Replayed = WithoutRestartNotice(FString::Printf(TEXT("{\"warnings\":[\"%s\",\"Crate is floating\"],\"receipt\":"
        "{\"warnings\":[\"%s\"]},\"data\":{\"steps\":[{\"warnings\":[\"%s\"]}],\"note\":\"%s\"}}"), *Held, *Held, *Held, *Held));
    TestTrue(TEXT("a replayed reply leaves the notice out of its warnings, and keeps the rest"),
        !Replayed.Contains(TEXT("\"warnings\":[\"The editor restarted")) && !Replayed.Contains(TEXT(",\"The editor restarted")) &&
        Replayed.Contains(TEXT("Crate is floating")) && Replayed.Contains(TEXT("\"note\":\"The editor restarted")));
    // So does a reply kept as its task's result (its call answered with the task's id): the client's next live reply tells it.
    TArray<TSharedPtr<FJsonValue>> TaskWarnings;
    TaskWarnings.Add(MakeShared<FJsonValueString>(Held));
    TaskWarnings.Add(MakeShared<FJsonValueString>(TEXT("Crate is floating")));
    TSharedPtr<FJsonObject> TaskResult = MakeShared<FJsonObject>();
    TaskResult->SetArrayField(TEXT("warnings"), TaskWarnings);
    DropRestartNotice(TaskResult);
    TestTrue(TEXT("a reply kept as a task's result leaves the notice out, and keeps the rest"),
        TaskResult->GetArrayField(TEXT("warnings")).Num() == 1 && TaskResult->GetArrayField(TEXT("warnings"))[0]->AsString() == TEXT("Crate is floating"));

#if PLATFORM_LINUX || PLATFORM_MAC
    // The record at this editor's own name that could not be read was set aside, not written over, and once it can be read
    // (this process starting the journal again) its client is told.
    TestTrue(TEXT("a record at the editor's own name that cannot be read is set aside, not written over"), FPaths::FileExists(SetAside));
    SetReadable(SetAside, true);
    StopRunRecord(true);
    StartRunRecord(Dir);
    Start(TEXT("scoped:delivery-p"), TEXT("delivery-p1"));
    TestTrue(TEXT("and once it can be read, its client is told"), Notice(TEXT("delivery-p1")).Contains(TEXT("McpDeliveryOwnName (never saved: gone)")));
#endif
    StopRunRecord(true);
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    State = MoveTemp(Live);
    PublishSeq(State.Seq);
    RestartParts::PutBack(MoveTemp(LiveRun));
    TestTrue(TEXT("the editor's own record is as it was, its calls in flight with it"),
        RestartParts::Record().Pending.Contains(TEXT("delivery-live")) && !RestartParts::Record().Path.IsEmpty());
    RestartParts::Record().Pending.Remove(TEXT("delivery-live"));
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}
#endif
