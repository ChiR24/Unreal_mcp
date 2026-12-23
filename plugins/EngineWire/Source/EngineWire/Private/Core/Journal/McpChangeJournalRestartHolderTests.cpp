// Copyright (c) 2025 EngineWire Contributors
//
// A record an editor took is told from the record that holds it alone, also while one of them cannot be read for now
// (another program holds it; Linux and Mac, where a file's mode makes it so). One whose taker's record cannot be read
// stays as it is, its clients told nothing yet, until that record can be read and tells them. One that cannot be read
// as the record holding it is taken is held in turn by the record of the editor that took that one, so no later run
// tells its clients again. A client held to paths is told within them, and its reply's confinement keeps the notice whole.
// The editor's own record, its calls in flight with it, is as it was after.

#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalRestartRecord.h"
#include "Core/Journal/McpChangeJournalRestartTestRecords.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Security/McpReplyScope.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalRestartHolderTest, "EngineWire.Core.ChangeJournal.RestartHolder",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalRestartHeldTest, "EngineWire.Core.ChangeJournal.RestartHeldCaller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpChangeJournalRestartHolderTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
#if PLATFORM_LINUX || PLATFORM_MAC
    using namespace McpChangeJournal;
    using namespace McpRestartTestRecords;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    RestartParts::Record().Pending.Add(TEXT("holder-live"), TEXT("scoped:holder-live")); // a call of the editor's in flight
    RestartParts::FRunRecord LiveRun = RestartParts::SetAside(); // written, and put back whole at the end
    // A journal of its own, as a subsystem made anew would have: the editor's is put back at the end.
    FJournalState Live = MoveTemp(State);
    State = FJournalState();
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Tests"),
        FString::Printf(TEXT("restart-holder-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));

    // A record an editor took, which that editor's own record holds; that record cannot be read for now.
    const FString Unsure = FPaths::Combine(Dir, TEXT("unsure"));
    const FString Claim = Record(Unsure, TEXT("2147483640.json.taken-2147483641-0-UnrealEditor"), 2147483640u,
        Row(TEXT("scoped:holder-a"), TEXT("\"/Game/_McpScratch/McpHolderTaken\""), 1));
    const FString Holder = Record(Unsure, TEXT("2147483641.json"), 2147483641u,
        Row(TEXT("scoped:holder-a"), TEXT("\"/Game/_McpScratch/McpHolderHeld\""), 1), FPaths::GetCleanFilename(Claim));
    SetReadable(Holder, false);
    StartRunRecord(Unsure);
    Start(TEXT("scoped:holder-a"), TEXT("holder-a1"));
    TestTrue(TEXT("a taken record whose taker's record cannot be read for now stays as it is, its client told nothing yet"),
        FPaths::FileExists(Claim) && Notice(TEXT("holder-a1")).IsEmpty());
    // Once that record can be read (this process starting the journal again), it alone tells the client.
    SetReadable(Holder, true);
    StopRunRecord(true);
    StartRunRecord(Unsure);
    Start(TEXT("scoped:holder-a"), TEXT("holder-a2"));
    const FString Told = Notice(TEXT("holder-a2"));
    TestTrue(TEXT("and once it can be read, that record alone tells the client"),
        Told.Contains(TEXT("McpHolderHeld (never saved: gone)")) && !Told.Contains(TEXT("McpHolderTaken")) && !FPaths::FileExists(Claim));

    // A record an editor took, which that editor's own record holds; the taken record cannot be read as the folder is
    // read, and this editor takes the record that holds it.
    const FString Unread = FPaths::Combine(Dir, TEXT("unread"));
    const FString Locked = Record(Unread, TEXT("2147483642.json.taken-2147483643-0-UnrealEditor"), 2147483642u,
        Row(TEXT("scoped:holder-b"), TEXT("\"/Game/_McpScratch/McpHolderLocked\""), 1));
    Record(Unread, TEXT("2147483643.json"), 2147483643u,
        Row(TEXT("scoped:holder-b"), TEXT("\"/Game/_McpScratch/McpHolderHolds\""), 1), FPaths::GetCleanFilename(Locked));
    SetReadable(Locked, false);
    StartRunRecord(Unread);
    FString Written;
    FFileHelper::LoadFileToString(Written, *RestartParts::Record().Path);
    TestTrue(TEXT("one that cannot be read as the record holding it is taken is held by this editor's record in turn"),
        !FPaths::FileExists(Locked) || Written.Contains(FPaths::GetCleanFilename(Locked)));
    SetReadable(Locked, true);
    Start(TEXT("scoped:holder-b"), TEXT("holder-b1"));
    TestTrue(TEXT("its client is told from the record that holds it"),
        Notice(TEXT("holder-b1")).Contains(TEXT("McpHolderHolds (never saved: gone)")));
    if (const TFunction<void(bool)> Reached = RestartNoticeOutcome(TEXT("holder-b1")))
    {
        Reached(true);
    }
    // A later run (this process starting the journal again) tells that client nothing more.
    StopRunRecord(true);
    StartRunRecord(Unread);
    Start(TEXT("scoped:holder-b"), TEXT("holder-b2"));
    TestTrue(TEXT("and no later run tells it again"), Notice(TEXT("holder-b2")).IsEmpty());

    StopRunRecord(true);
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    State = MoveTemp(Live);
    PublishSeq(State.Seq);
    RestartParts::PutBack(MoveTemp(LiveRun));
    TestTrue(TEXT("the editor's own record is as it was, its calls in flight with it"),
        RestartParts::Record().Pending.Contains(TEXT("holder-live")) && !RestartParts::Record().Path.IsEmpty());
    RestartParts::Record().Pending.Remove(TEXT("holder-live"));
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
#endif
    return true;
}

bool FMcpChangeJournalRestartHeldTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    using namespace McpRestartTestRecords;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    RestartParts::FRunRecord LiveRun = RestartParts::SetAside(); // written, and put back whole at the end
    FJournalState Live = MoveTemp(State);
    State = FJournalState();
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Tests"),
        FString::Printf(TEXT("restart-held-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));

    // A client held to /Game/McpHeldTeam left a place there unsaved, and one outside it (its paths were wider then).
    Record(Dir, TEXT("2147483644.json"), 2147483644u, Row(TEXT("scoped:held-a"),
        TEXT("\"/Game/McpHeldTeam/M_HeldKept\",\"/Game/McpHeldOther/M_HeldOther\""), 2));
    StartRunRecord(Dir);
    Start(TEXT("scoped:held-a"), TEXT("held-a1"));
    FMcpCapabilityPrincipal Held;
    Held.Identity = TEXT("scoped:held-a");
    Held.AllowedPathPrefixes = {TEXT("/Game/McpHeldTeam")};
    FString Message = TEXT("done");
    TSharedPtr<FJsonObject> Reply;
    bool bConfined = false;
    {
        // As the reply funnel builds it (McpReplyScope::FHeldReply): the held caller is the active one.
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Held);
        Reply = WithRestartNotice(TEXT("held-a1"), MakeShared<FJsonObject>());
        bConfined = McpReplyScope::Confine(Held, TEXT("held-a1"), Message, Reply);
    }
    TArray<FString> Warnings;
    Reply->TryGetStringArrayField(TEXT("warnings"), Warnings);
    const FString Told = Warnings.Num() == 1 ? Warnings[0] : FString();
    TestTrue(TEXT("a client held to paths is told of the restart, and its reply's confinement leaves nothing out"),
        Told.StartsWith(RestartParts::NoticeOpening) && !bConfined);
    TestTrue(TEXT("the notice names its own place"), Told.Contains(TEXT("/Game/McpHeldTeam/M_HeldKept (never saved: gone)")));
    TestTrue(TEXT("and no place outside its paths"), !Told.Contains(TEXT("McpHeldOther")) && Told.Contains(McpReplyScope::Placeholder));
    const UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
    const bool bWithheld = Open &&
        !McpCapabilityAuthorization::IsPathWithinPrefix(Open->GetOutermost()->GetName(), Held.AllowedPathPrefixes[0]);
    TestEqual(TEXT("the open level is said to be outside its paths when it is, and only then"),
        Told.Contains(TEXT("The open level is now a level outside your paths")), bWithheld);
    // The reply as it goes out: what the WebSocket bridge judges reached by (a notice left out on the way never told).
    FString Sent;
    FJsonSerializer::Serialize(Reply.ToSharedRef(), TJsonWriterFactory<>::Create(&Sent));
    TestTrue(TEXT("the reply as sent carries the notice"), CarriesRestartNotice(Sent));
    if (const TFunction<void(bool)> Reached = RestartNoticeOutcome(TEXT("held-a1")))
    {
        Reached(CarriesRestartNotice(Sent));
    }
    Start(TEXT("scoped:held-a"), TEXT("held-a2"));
    TestTrue(TEXT("and it is told once"), Notice(TEXT("held-a2")).IsEmpty());

    StopRunRecord(true);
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
