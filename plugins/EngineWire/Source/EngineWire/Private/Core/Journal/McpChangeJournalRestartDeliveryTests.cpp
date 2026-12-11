// Copyright (c) 2025 EngineWire Contributors
//
// Which reply tells a client of an editor restart, and which records tell it. Any call of the client may be the one whose
// reply tells it (a call answered later than a second one, which failed, still does), a reply that never reached the
// client (its call cancelled or expired) leaves it to tell on a later reply, and one that did leaves none to tell. A record
// that an editor took and that its own record holds is told from that record alone, even where that editor stopped before
// it could remove it and its own record lies taken too: a client that editor told hears nothing again, and what the record
// could not list is counted once. The record keeps what a client lost until the reply that told it is known to have
// reached it, so a run that stops before then tells it again.

#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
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

// A record of a process that is gone (no process has a pid this high), under Name, naming Taken as records it holds.
FString Record(const FString& Dir, const FString& Name, uint32 Pid, const FString& Rows, const FString& Taken = FString())
{
    const FString File = FPaths::Combine(Dir, Name);
    FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"pid\":%u,\"instanceId\":\"0\",\"program\":\"UnrealEditor\","
        "\"runStartUtc\":\"2026-01-01T09:00:00.000Z\",\"clients\":[%s],\"taken\":[%s]}"), Pid, *Rows,
        Taken.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("\"%s\""), *Taken)), *File);
    return File;
}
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
    StopRunRecord(true); // the editor's own record is written now and read back at the end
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

    StopRunRecord(true);
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    State = MoveTemp(Live);
    PublishSeq(State.Seq);
    StartRunRecord();
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}
#endif
