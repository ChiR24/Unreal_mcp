// McpResultQueryBoundsTests.cpp — what query_result refuses before it reads a kept result (MCP/Execute/Results,
// Domains/SystemControl/Results): a query past the record's bounds, a caller no longer allowed the call that made the
// result, a rule that reaches the program's own relations, and a result too large to keep at all.

#include "Testing/McpIsolatedTest.h"
#include "MCP/Execute/Results/McpResultQuery.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/SystemControl/Results/McpQueryResultHandler.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// The code Parse refuses Json with, or "" when it reads.
FString BoundsTestCode(const FString& Json)
{
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Payload);
    McpResultQuery::FQuery Query;
    FString Error, Code;
    return Payload.IsValid() && McpResultQuery::Parse(Payload, Query, Error, &Code) ? FString() : Code;
}

FString BoundsTestList(const TCHAR* Field, int32 Count, const TCHAR* Item)
{
    TArray<FString> Items;
    Items.Init(Item, Count);
    return FString::Printf(TEXT("{\"%s\":[%s]}"), Field, *FString::Join(Items, TEXT(",")));
}

TArray<TSharedPtr<FJsonValue>> BoundsTestRows()
{
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("path"), TEXT("/Game/Secret/M_Hidden"));
    return {MakeShared<FJsonValueObject>(Row)};
}

// Keeps a table made by Capability with params {path: Path} for Caller, and asks it of Caller (with Rule, when given).
FMcpCapturedResponse BoundsTestAsk(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const TCHAR* Capability, const TCHAR* Path,
                                   const TCHAR* Rule = nullptr)
{
    const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("path"), Path);
    const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
    Call->SetObjectField(TEXT("params"), Params);
    McpResultTables::Keep(TEXT("bounds-test"), McpCapabilityPrincipal::CallOwner(Caller), Capability, TEXT("assets"), Call, BoundsTestRows(), 100);
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("handle"), TEXT("bounds-test"));
    if (Rule) Payload->SetStringField(TEXT("rule"), Rule);
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
    const FString Id = TEXT("result-query-bounds-test");
    return McpCaptureResponse(Id, [&]() { McpQueryResult::Handle(Subsystem, Id, Payload, nullptr); }, false);
}
} // namespace

// Every bound the record declares is refused past it, as the schema refuses it through /mcp (OUT_OF_RANGE), and a
// field of the wrong shape is refused (INVALID_QUERY) instead of being skipped or cut to fit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryBoundsTest, "EngineWire.Gateway.ResultQuery.Bounds",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryBoundsTest::RunTest(const FString& Parameters)
{
    const FString Out = TEXT("OUT_OF_RANGE"), Invalid = TEXT("INVALID_QUERY");
    TestEqual(TEXT("a query in bounds reads"), BoundsTestCode(TEXT(R"({"offset":10,"limit":500,"orderBy":["name"],"fields":["name"]})")), FString());
    TestEqual(TEXT("a negative offset"), BoundsTestCode(TEXT(R"({"offset":-1})")), Out);
    TestEqual(TEXT("an offset past int32"), BoundsTestCode(TEXT(R"({"offset":1e12})")), Out);
    TestEqual(TEXT("a fractional offset"), BoundsTestCode(TEXT(R"({"offset":1.5})")), Invalid);
    TestEqual(TEXT("a limit over 500"), BoundsTestCode(TEXT(R"({"limit":501})")), Out);
    TestEqual(TEXT("a limit that is no number"), BoundsTestCode(TEXT(R"({"limit":"all"})")), Invalid);
    TestEqual(TEXT("33 conditions"), BoundsTestCode(BoundsTestList(TEXT("where"), 33, TEXT(R"({"field":"a","op":"exists"})"))), Out);
    TestEqual(TEXT("9 aggregates"), BoundsTestCode(BoundsTestList(TEXT("aggregates"), 9, TEXT(R"({"op":"count"})"))), Out);
    TestEqual(TEXT("5 sort keys"), BoundsTestCode(BoundsTestList(TEXT("orderBy"), 5, TEXT(R"("name")"))), Out);
    TestEqual(TEXT("33 fields"), BoundsTestCode(BoundsTestList(TEXT("fields"), 33, TEXT(R"("name")"))), Out);
    TestEqual(TEXT("a sort key that names no field"), BoundsTestCode(TEXT(R"({"orderBy":[7]})")), Invalid);
    TestEqual(TEXT("descending that is no bool"), BoundsTestCode(TEXT(R"({"orderBy":[{"field":"name","descending":"yes"}]})")), Invalid);
    TestEqual(TEXT("a field that is no name"), BoundsTestCode(TEXT(R"({"fields":["name",3]})")), Invalid);
    TestEqual(TEXT("where that is no list"), BoundsTestCode(TEXT(R"({"where":{"field":"name"}})")), Invalid);
    TestEqual(TEXT("a diff with no against"), BoundsTestCode(TEXT(R"({"diff":{"key":"name"}})")), Invalid);
    TestEqual(TEXT("a rule past 8000 characters"), BoundsTestCode(FString::Printf(TEXT("{\"rule\":\"%s\"}"), *FString::ChrN(8001, TEXT(' ')))), Out);
    return true;
}

// A result is read as the caller is now, for the call that made it: a caller held since to paths the call named
// outside them, or no longer holding the call's scope, is refused it as RESULT_HANDLE_FORBIDDEN.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryNarrowedTest, "EngineWire.Gateway.ResultQuery.Narrowed",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryNarrowedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!Subsystem)
    {
        AddError(TEXT("No EngineWire subsystem."));
        return false;
    }
    McpResultTables::Reset();
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("scoped:results-narrowed");
    Caller.Scopes = {EMcpCapabilityScope::Read};
    Caller.bAuthenticated = true;
    const FMcpCapturedResponse Whole = BoundsTestAsk(*Subsystem, Caller, TEXT("asset.list"), TEXT("/Game/Secret"));
    TestTrue(TEXT("a caller held to no paths reads its result"), Whole.bCaptured && Whole.bSuccess);
    Caller.AllowedPathPrefixes = {TEXT("/Game/Team")};
    TestEqual(TEXT("held since to other paths, it reads none of a list of a folder outside them"),
              BoundsTestAsk(*Subsystem, Caller, TEXT("asset.list"), TEXT("/Game/Secret")).ErrorCode, FString(TEXT("RESULT_HANDLE_FORBIDDEN")));
    const FMcpCapturedResponse Inside = BoundsTestAsk(*Subsystem, Caller, TEXT("asset.list"), TEXT("/Game/Team/Props"));
    TestTrue(TEXT("but still reads one inside them"), Inside.bCaptured && Inside.bSuccess);
    TestEqual(TEXT("a result of a call whose scope it no longer holds is refused"),
              BoundsTestAsk(*Subsystem, Caller, TEXT("control_actor.spawn"), TEXT("/Game/Team/Props")).ErrorCode, FString(TEXT("RESULT_HANDLE_FORBIDDEN")));
    McpResultTables::Reset();
    return true;
}

// A rule derives pick and the relations it declares: one that adds to keep (the rows Run reads by index), or declares
// keep itself, is an invalid query, never a read past the table.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryRuleScopeTest, "EngineWire.Gateway.ResultQuery.RuleScope",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryRuleScopeTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!Subsystem)
    {
        AddError(TEXT("No EngineWire subsystem."));
        return false;
    }
    McpResultTables::Reset();
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("scoped:results-rule");
    Caller.Scopes = {EMcpCapabilityScope::Read};
    Caller.bAuthenticated = true;
    const FMcpCapturedResponse Picked = BoundsTestAsk(*Subsystem, Caller, TEXT("asset.list"), TEXT("/Game"), TEXT("pick(r) :- row(r)."));
    TestTrue(TEXT("a rule over the rows reads"), Picked.bCaptured && Picked.bSuccess);
    TestEqual(TEXT("a rule that adds a row to keep"),
              BoundsTestAsk(*Subsystem, Caller, TEXT("asset.list"), TEXT("/Game"), TEXT("pick(r) :- row(r). keep(1000000). keep(-1).")).ErrorCode,
              FString(TEXT("INVALID_QUERY")));
    TestEqual(TEXT("a rule that declares keep itself"),
              BoundsTestAsk(*Subsystem, Caller, TEXT("asset.list"), TEXT("/Game"), TEXT(".decl keep(r: number)\nkeep(7).\npick(r) :- row(r).")).ErrorCode,
              FString(TEXT("INVALID_QUERY")));
    McpResultTables::Reset();
    return true;
}

// A list larger than the whole budget is not kept, and keeping it drops no other table; a page names no handle for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultTablesOversizeTest, "EngineWire.Gateway.ResultQuery.Oversize",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultTablesOversizeTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    McpResultTables::Reset();
    TestTrue(TEXT("a table in budget is kept"), McpResultTables::Keep(TEXT("small"), TEXT("alice"), TEXT("asset.list"), TEXT("assets"), nullptr, BoundsTestRows(), 100));
    TestFalse(TEXT("one larger than the whole budget is not"),
              McpResultTables::Keep(TEXT("huge"), TEXT("bob"), TEXT("asset.list"), TEXT("assets"), nullptr, BoundsTestRows(), McpResultTables::BudgetChars + 1));
    TestFalse(TEXT("so no handle names it"), McpResultTables::Holds(TEXT("huge")));
    TestTrue(TEXT("and every other caller's table is still held"), McpResultTables::Holds(TEXT("small")));
    TestTrue(TEXT("a table that fills the budget alone is kept, the others making room for it"),
             McpResultTables::Keep(TEXT("full"), TEXT("bob"), TEXT("asset.list"), TEXT("assets"), nullptr, BoundsTestRows(), McpResultTables::BudgetChars));
    TestTrue(TEXT("it is held"), McpResultTables::Holds(TEXT("full")));
    TestFalse(TEXT("the older one went for it"), McpResultTables::Holds(TEXT("small")));
    McpResultTables::Reset();
    return true;
}
#endif
