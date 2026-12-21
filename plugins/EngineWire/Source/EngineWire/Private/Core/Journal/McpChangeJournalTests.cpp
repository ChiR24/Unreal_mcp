#include "Core/Journal/McpChangeJournal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournalState.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalTest, "EngineWire.Core.ChangeJournal.Attribution",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Who a change is by, with nothing in the level touched: the test runs inside the request that started it, so that
// request's place in the journal is set aside first and put back after. The transactions change nothing, so the buffer
// drops each as it closes and the undo history stays as it was.
bool FMcpChangeJournalTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    State.Action.Reset();

    TestEqual(TEXT("with no request and no transaction, a change is the editor's"), int32(CurrentBy()), int32(JournalByEditor));
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp journal test")));
        TestEqual(TEXT("inside a transaction no request opened, it is the user's"), int32(CurrentBy()), int32(JournalByUser));
    }
    BeginRequest(TEXT("journal-test"), TEXT("inspect journal_test"));
    TestEqual(TEXT("inside a request, it is this server's"), int32(CurrentBy()), int32(JournalByMcp));
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp journal test")));
        TestEqual(TEXT("a request's own transaction is this server's too"), int32(CurrentBy()), int32(JournalByMcp));
    }
    BeginRequest(TEXT("journal-nested"), TEXT("inspect nested"));
    EndRequest();
    TestEqual(TEXT("a nested request ending leaves the outer one open"), State.RequestId, FString(TEXT("journal-test")));
    EndRequest();
    TestEqual(TEXT("after the request, it is the editor's again"), int32(CurrentBy()), int32(JournalByEditor));
    EndRequest();
    TestEqual(TEXT("an unmatched end changes nothing"), State.RequestDepth, 0);

    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalValuesTest, "EngineWire.Core.ChangeJournal.Values",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A property's value before an edit announced the way the Details panel announces it (PreEditChange with its chain) and
// after it, on an asset made in memory for the test: never saved, and its row dropped from the journal again.
bool FMcpChangeJournalValuesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    static const TCHAR* const Path = TEXT("/Game/_McpScratch/McpJournalValueTest");
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    State.Action.Reset();

    UPackage* Package = CreatePackage(Path);
    UPhysicalMaterial* Material = NewObject<UPhysicalMaterial>(Package, TEXT("McpJournalValueTest"), RF_Public);
    FProperty* Friction = FindFProperty<FProperty>(UPhysicalMaterial::StaticClass(), TEXT("Friction"));
    BeginRequest(TEXT("journal-values-test"), TEXT("inspect journal_values_test"));
    FEditPropertyChain Chain;
    Chain.AddHead(Friction);
    Chain.SetActivePropertyNode(Friction);
    Chain.SetActiveMemberPropertyNode(Friction);
    Material->PreEditChange(Chain);
    Material->Friction = 0.25f;
    FPropertyChangedEvent Event(Friction);
    Material->PostEditChangeProperty(Event);

    const FName FrictionName = Friction->GetFName();
    const auto Kept = [&State, &FrictionName]() -> const FJournalValue* {
        const FJournalEntry* Entry = State.Entries.FindByPredicate([](const FJournalEntry& Row) { return Row.Path == Path; });
        return Entry ? Entry->Values.FindByPredicate([&FrictionName](const FJournalValue& Row) { return Row.Property == FrictionName; }) : nullptr;
    };
    const FJournalValue* Value = Kept();
    TestTrue(TEXT("the edit is kept with the value it changed"), Value != nullptr);
    if (Value)
    {
        TestTrue(TEXT("from is the value before the edit"), Value->bFrom && FMath::IsNearlyEqual(FCString::Atof(*Value->From), 0.7f, 1e-4f));
        TestTrue(TEXT("to is the value after it"), Value->bTo && FMath::IsNearlyEqual(FCString::Atof(*Value->To), 0.25f, 1e-4f));
    }
    // A value equal to zeroed memory was exported as an empty string.
    Material->PreEditChange(Chain);
    Material->Friction = 0.0f;
    Material->PostEditChangeProperty(Event);
    Value = Kept();
    TestTrue(TEXT("a zero is written out, not left empty"), Value && !Value->To.IsEmpty() && FCString::Atof(*Value->To) == 0.0f);
    // An undo names no property: what is kept for the object is read again.
    Material->Friction = 0.5f;
    Material->PostEditChange();
    Value = Kept();
    TestTrue(TEXT("a change naming no property reads the kept values again"), Value && FMath::IsNearlyEqual(FCString::Atof(*Value->To), 0.5f, 1e-4f));
    TestTrue(TEXT("and keeps the first old value"), Value && FMath::IsNearlyEqual(FCString::Atof(*Value->From), 0.7f, 1e-4f));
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalClientsTest, "EngineWire.Core.ChangeJournal.Clients",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Two clients change one asset made in memory for the test (never saved, its row dropped again): its unsaved changes
// name both, the asking one sees which are its own, and after a save only what changed later is unsaved.
bool FMcpChangeJournalClientsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    static const TCHAR* const Path = TEXT("/Game/_McpScratch/McpJournalClientsTest");
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    State.RequestDepth = 0;
    State.RequestId.Reset();
    State.Action.Reset();

    UPackage* Package = CreatePackage(Path);
    UPhysicalMaterial* Material = NewObject<UPhysicalMaterial>(Package, TEXT("McpJournalClientsTest"), RF_Public);
    FMcpCapabilityPrincipal AppA;
    AppA.Identity = TEXT("scoped:journal-a");
    FMcpCapabilityPrincipal AppB;
    AppB.Identity = TEXT("scoped:journal-b");
    FProperty* Friction = FindFProperty<FProperty>(UPhysicalMaterial::StaticClass(), TEXT("Friction"));
    const auto Edit = [Material, Friction](const FMcpCapabilityPrincipal& Who, const TCHAR* Call)
    {
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Who);
        BeginRequest(TEXT("journal-clients-test"), Call);
        FPropertyChangedEvent Event(Friction);
        Material->PostEditChangeProperty(Event);
        EndRequest();
    };
    const auto Unsaved = [Package](const FMcpCapabilityPrincipal& Asking) -> TSharedPtr<FJsonObject>
    {
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Asking);
        const TArray<TSharedPtr<FJsonValue>> Rows = UnsavedBy({Package}, 1);
        return Rows.Num() == 1 ? Rows[0]->AsObject() : MakeShared<FJsonObject>();
    };
    Edit(AppA, TEXT("physics set_friction"));
    Edit(AppB, TEXT("physics set_restitution"));
    TSharedPtr<FJsonObject> Row = Unsaved(AppA);
    TestEqual(TEXT("both clients changed it"), Row->GetArrayField(TEXT("clients")).Num(), 2);
    TestTrue(TEXT("the asking client is one of them"), Row->GetBoolField(TEXT("byYou")));
    TestEqual(TEXT("the latest change is the second client's"), Row->GetStringField(TEXT("lastClient")), FString(TEXT("scoped:journal-b")));
    TestEqual(TEXT("with its call"), Row->GetStringField(TEXT("lastAction")), FString(TEXT("physics set_restitution")));
    TestEqual(TEXT("an asset"), Row->GetStringField(TEXT("kind")), FString(TEXT("asset")));

    NoteClean(Package->GetFName());
    Row = Unsaved(AppB);
    TestFalse(TEXT("after a save nothing kept is unsaved"), Row->GetBoolField(TEXT("journalled")));
    const uint64 Cursor = State.Seq;
    Edit(AppA, TEXT("physics set_density"));
    Row = Unsaved(AppB);
    TestEqual(TEXT("a change after the save names only its client"), Row->GetArrayField(TEXT("clients")).Num(), 1);
    TestFalse(TEXT("which is not the asking one"), Row->GetBoolField(TEXT("byYou")));
    TestEqual(TEXT("and is the latest"), Row->GetStringField(TEXT("lastClient")), FString(TEXT("scoped:journal-a")));
    // changes_since: read after a cursor, a row names the clients that changed it since; read without one, all of them.
    if (const int32* Index = State.ByPackage.Find(Package->GetFName()))
    {
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&AppB);
        TSharedPtr<FJsonObject> Since = MakeShared<FJsonObject>();
        AddClientFields(Since, State.Entries[*Index], Cursor);
        TestEqual(TEXT("after the cursor only one client changed it"), Since->GetArrayField(TEXT("clients")).Num(), 1);
        TestFalse(TEXT("not the asking one, though it changed it before"), Since->GetBoolField(TEXT("byYou")));
        AddClientFields(Since, State.Entries[*Index], 0);
        TestEqual(TEXT("without a cursor both"), Since->GetArrayField(TEXT("clients")).Num(), 2);
        TestTrue(TEXT("the asking one among them"), Since->GetBoolField(TEXT("byYou")));
    }

    State.Entries.RemoveAll([](const FJournalEntry& Kept) { return Kept.Path == Path; });
    Reindex(State);
    State.CleanByPackage.Remove(Package->GetFName());
    Package->SetDirtyFlag(false);
    Material->MarkAsGarbage();
    Package->MarkAsGarbage();
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalRequestRowsTest, "EngineWire.Core.ChangeJournal.RequestRows",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A request's touched rows outlive the entry they were recorded from (a full journal drops its oldest half) until the
// request's reply forgets them.
bool FMcpChangeJournalRequestRowsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    const FString Id = TEXT("journal-rows-test");
    const FString Path = TEXT("/Game/McpJournalRowsTest/Asset");
    State.RequestDepth = 1;
    State.RequestId = Id;
    State.Action = TEXT("inspect journal_rows_test");

    const int32 Index = State.Entries.AddDefaulted();
    State.Entries[Index].Path = Path;
    Touch(Index, JournalModified);
    State.Entries.RemoveAll([&Path](const FJournalEntry& Kept) { return Kept.Path == Path; });
    Reindex(State);
    TArray<FRequestTouch> Touches;
    TouchedBy(Id, Touches);
    TestEqual(TEXT("the row stays after its entry is dropped"), Touches.Num(), 1);
    TestTrue(TEXT("with what the request did to it"), Touches.Num() == 1 && Touches[0].Path == Path && Touches[0].bModified);
    ForgetTouches(Id);
    Touches.Reset();
    TouchedBy(Id, Touches);
    TestEqual(TEXT("and goes with the reply"), Touches.Num(), 0);

    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeJournalMadeAndGoneTest, "EngineWire.Core.ChangeJournal.MadeAndGone",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A package a request made and renamed away is not among the packages it changed. The package it was renamed to, one
// it made and left, one that was there before and that it deleted, and one it removed, made again and renamed away
// (it was there before the request) all are.
bool FMcpChangeJournalMadeAndGoneTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpChangeJournal;
    FJournalState& State = JournalState();
    const int32 Depth = State.RequestDepth;
    const FString RequestId = State.RequestId;
    const FString Action = State.Action;
    const uint64 WarnUntil = State.WarnUntil;
    const FString Id = TEXT("journal-gone-test");
    const FString Folder = TEXT("/Game/McpJournalGoneTest/");
    const auto Row = [&Folder](const TCHAR* Name) { return PackageEntry(FName(*(Folder + Name))); };
    State.RequestDepth = 1;
    State.RequestId = Id;
    State.Action = TEXT("inspect journal_gone_test");
    State.WarnUntil = State.Seq; // the request begins here
    Touch(Row(TEXT("Passing")), JournalAdded);
    Touch(Row(TEXT("Kept")), JournalAdded);
    Touch(Row(TEXT("Kept")), JournalRenamed).OldPath = Folder + TEXT("Passing.Passing");
    Touch(Row(TEXT("Made")), JournalAdded);
    Touch(Row(TEXT("Deleted")), JournalRemoved);
    Touch(Row(TEXT("Swapped")), JournalRemoved);
    Touch(Row(TEXT("Swapped")), JournalAdded);
    Touch(Row(TEXT("Moved")), JournalRenamed).OldPath = Folder + TEXT("Swapped.Swapped");
    // The reply forgets the request's touch records before it lists what the request changed: so does the test.
    ForgetTouches(Id);
    TArray<FString> Packages;
    AssetsChangedBy(Id, Packages);
    TestFalse(TEXT("made and renamed away within the request: no change of its"), Packages.Contains(Folder + TEXT("Passing")));
    TestTrue(TEXT("where it was renamed to: a change"), Packages.Contains(Folder + TEXT("Kept")));
    TestTrue(TEXT("made and never renamed: a change"), Packages.Contains(Folder + TEXT("Made")));
    TestTrue(TEXT("there before and deleted: a change"), Packages.Contains(Folder + TEXT("Deleted")));
    TestTrue(TEXT("there before, made again and renamed away: a change"), Packages.Contains(Folder + TEXT("Swapped")));
    State.Entries.RemoveAll([&Folder](const FJournalEntry& Kept) { return Kept.Path.StartsWith(Folder); });
    Reindex(State);
    State.RequestDepth = Depth;
    State.RequestId = RequestId;
    State.Action = Action;
    State.WarnUntil = WarnUntil;
    return true;
}
#endif
