#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalDirtyTest, "EngineWire.Core.ChangeJournal.MarkedDirty",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A handler that edits an asset without Modify() still marks its package dirty. Inside a request that is the call's own
// change, named among the assets it changed; outside one it is nobody's and makes no row.
bool FMcpChangeJournalDirtyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    static const TCHAR* const Path = TEXT("/Game/_McpScratch/McpJournalDirtyTest");
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    State.Action.Reset();

    UPackage* Package = CreatePackage(Path);
    UPhysicalMaterial* Material = NewObject<UPhysicalMaterial>(Package, TEXT("McpJournalDirtyTest"), RF_Public);
    const auto HasRow = [&State]() { return State.Entries.ContainsByPredicate([](const FJournalEntry& Row) { return Row.Path == Path; }); };
    Package->SetDirtyFlag(false);
    Material->MarkPackageDirty();
    TestFalse(TEXT("marked dirty outside a request it is no row"), HasRow());
    Package->SetDirtyFlag(false);
    BeginRequest(TEXT("journal-dirty-test"), TEXT("inspect journal_dirty_test"));
    Material->MarkPackageDirty();
    TArray<FString> Changed;
    AssetsChangedBy(TEXT("journal-dirty-test"), Changed);
    TestTrue(TEXT("marked dirty inside a request it is an asset the call changed"), Changed.Contains(Path));
    EndRequest();

    State.Entries.RemoveAll([](const FJournalEntry& Kept) { return Kept.Path == Path; });
    Reindex(State);
    Package->SetDirtyFlag(false);
    Material->MarkAsGarbage();
    Package->MarkAsGarbage();
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}

#endif
