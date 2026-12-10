// Copyright (c) 2025 EngineWire Contributors
//
// The journal's client records at their edges: a ninth client on one object, a rename that carries the unsaved changes
// of other clients, a save that changes nothing, and a package's save mark once its entry is gone.

#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalClientLimitsTest, "EngineWire.Core.ChangeJournal.ClientLimits",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpChangeJournalClientLimitsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    const auto App = [](int32 Number)
    {
        FMcpCapabilityPrincipal Principal;
        Principal.Identity = FString::Printf(TEXT("scoped:journal-%d"), Number);
        return Principal;
    };

    // Nine clients change one object: the ninth is recorded, and the one whose latest change is oldest gives way.
    FJournalEntry Shared;
    for (int32 Number = 1; Number <= 9; ++Number)
    {
        const FMcpCapabilityPrincipal Principal = App(Number);
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
        Shared.LastSeq = Number;
        NoteCaller(Shared, TEXT("control_actor set_transform"));
    }
    const auto Has = [](const FJournalEntry& Entry, int32 Number)
    {
        const FString Identity = FString::Printf(TEXT("scoped:journal-%d"), Number);
        return Entry.Clients.ContainsByPredicate([&Identity](const FJournalClient& Client) { return Client.Identity == Identity; });
    };
    TestEqual(TEXT("eight clients kept"), Shared.Clients.Num(), 8);
    TestTrue(TEXT("the ninth client is recorded"), Has(Shared, 9));
    TestFalse(TEXT("the oldest gave way"), Has(Shared, 1));

    // A rename carries what other clients changed since the old package's save, and the user's change, not what was saved.
    FJournalEntry Old;
    Old.Clients = {FJournalClient{TEXT("scoped:journal-1"), TEXT("asset edit"), 5}, FJournalClient{TEXT("scoped:journal-2"), TEXT("asset edit"), 15}};
    Old.LastUserSeq = 12;
    FJournalEntry Renamed;
    Renamed.Clients = {FJournalClient{TEXT("scoped:journal-3"), TEXT("manage_asset rename"), 20}};
    CarryClients(Renamed, Old, 10);
    TestEqual(TEXT("the renamer and the unsaved client"), Renamed.Clients.Num(), 2);
    TestTrue(TEXT("the client whose change is unsaved goes with the asset"), Has(Renamed, 2));
    TestFalse(TEXT("the client whose change was saved does not"), Has(Renamed, 1));
    TestEqual(TEXT("the user's unsaved change goes too"), Renamed.LastUserSeq, uint64(12));

    // A save inside a request is no change of the saving client's; an edit is.
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    static const TCHAR* const Path = TEXT("/Game/_McpScratch/McpJournalClientLimitsTest");
    const FName Package(Path);
    const FMcpCapabilityPrincipal Saver = App(7);
    {
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Saver);
        BeginRequest(TEXT("journal-client-limits-test"), TEXT("control_editor save_all"));
        const FJournalEntry& Saved = Touch(PackageEntry(Package), JournalSaved);
        TestEqual(TEXT("a save names no client"), Saved.Clients.Num(), 0);
        TestEqual(TEXT("nor its call as a change"), Saved.Actions.Num(), 0);
        TestEqual(TEXT("an edit names its client"), Touch(PackageEntry(Package), JournalModified).Clients.Num(), 1);
        EndRequest();
    }

    // The save mark is the package's, not its entry's: dropping the entry (a full journal's trim) keeps it.
    NoteClean(Package);
    const uint64 Mark = State.Seq;
    State.Entries.RemoveAll([](const FJournalEntry& Kept) { return Kept.Path == Path; });
    Reindex(State);
    TestEqual(TEXT("the mark outlives the entry"), CleanSeqOf(Package), Mark);
    State.CleanByPackage.Remove(Package);
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}
#endif
