// McpResultQueryTests.cpp — big results kept as typed tables and queried on the Datalog engine (MCP/Execute/Results).

#include "Testing/McpIsolatedTest.h"
#include "MCP/Execute/Results/McpResultQuery.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/SystemControl/Results/McpQueryResultHandler.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonValue> QueryTestRow(const FString& Name, const FString& Class, double Z, const TArray<FString>& Tags, bool bHidden)
{
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("name"), Name);
    Row->SetStringField(TEXT("class"), Class);
    TSharedPtr<FJsonObject> Location = MakeShared<FJsonObject>();
    Location->SetNumberField(TEXT("x"), 0.0);
    Location->SetNumberField(TEXT("z"), Z);
    Row->SetObjectField(TEXT("location"), Location);
    TArray<TSharedPtr<FJsonValue>> TagValues;
    for (const FString& Tag : Tags) TagValues.Add(MakeShared<FJsonValueString>(Tag));
    Row->SetArrayField(TEXT("tags"), TagValues);
    if (bHidden) Row->SetBoolField(TEXT("hidden"), true);
    return MakeShared<FJsonValueObject>(Row);
}

McpResultTables::FTable QueryTestTable(bool bAfter)
{
    McpResultTables::FTable Table;
    Table.Rows = {QueryTestRow(TEXT("Lamp1"), TEXT("PointLight"), 300.0, {TEXT("Hall")}, false),
                  QueryTestRow(TEXT("Lamp2"), TEXT("PointLight"), bAfter ? 900.0 : 500.0, {TEXT("Hall"), TEXT("Upper")}, false),
                  QueryTestRow(TEXT("Sun"), TEXT("DirectionalLight"), 1000.0, {}, false),
                  QueryTestRow(TEXT("Crate"), TEXT("StaticMeshActor"), 50.0, {TEXT("Props")}, true)};
    if (bAfter)
    {
        Table.Rows.RemoveAt(3);
        Table.Rows.Add(QueryTestRow(TEXT("Barrel"), TEXT("StaticMeshActor"), 40.0, {TEXT("Props")}, false));
    }
    Table.Columns = McpResultTables::SchemaOf(Table.Rows);
    return Table;
}

TSharedPtr<FJsonObject> QueryTestRun(FAutomationTestBase& Test, const TCHAR* QueryJson, const McpResultTables::FTable& Table,
                                     const McpResultTables::FTable* Against = nullptr, FString* OutError = nullptr)
{
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(QueryJson), Payload);
    McpResultQuery::FQuery Query;
    FString Error;
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    if (!McpResultQuery::Parse(Payload, Query, Error) || !McpResultQuery::Run(Query, Table, Against, Out, Error))
    {
        if (OutError) *OutError = Error;
        else Test.AddError(FString::Printf(TEXT("%s: %s"), QueryJson, *Error));
        return nullptr;
    }
    return Out;
}

int32 QueryTestMatched(const TSharedPtr<FJsonObject>& Out)
{
    return Out.IsValid() ? int32(Out->GetNumberField(TEXT("matched"))) : -1;
}

FMcpCapabilityPrincipal QueryTestCaller(const TCHAR* Identity, bool bRemote)
{
    FMcpCapabilityPrincipal Principal;
    Principal.Identity = Identity;
    Principal.Scopes = {EMcpCapabilityScope::Read};
    Principal.bAuthenticated = true;
    Principal.bRemote = bRemote;
    return Principal;
}

// system_control query_result on the handle owner-test, sent by Caller: the reply it gets.
FMcpCapturedResponse QueryTestAsk(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const TCHAR* Rule = nullptr)
{
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("handle"), TEXT("owner-test"));
    if (Rule) Payload->SetStringField(TEXT("rule"), Rule);
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
    const FString Id = TEXT("result-query-owner-test");
    return McpCaptureResponse(Id, [&]() { McpQueryResult::Handle(Subsystem, Id, Payload, nullptr); }, false);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryFilterTest, "EngineWire.Gateway.ResultQuery.Filter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryFilterTest::RunTest(const FString& Parameters)
{
    const McpResultTables::FTable Table = QueryTestTable(false);
    const auto Type = [&Table](const TCHAR* Name) {
        const McpResultTables::FColumn* Column = Table.Columns.FindByPredicate([Name](const McpResultTables::FColumn& C) { return C.Name == Name; });
        return Column ? int32(Column->Type) : -1;
    };
    TestEqual(TEXT("location.z is a number column"), Type(TEXT("location.z")), int32(McpResultTables::EColumnType::Number));
    TestEqual(TEXT("tags is a list column"), Type(TEXT("tags")), int32(McpResultTables::EColumnType::List));
    TestEqual(TEXT("eq on text"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"class","value":"PointLight"}]})"), Table)), 2);
    TestEqual(TEXT("gt on a dotted number"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"location.z","op":"gt","value":400}]})"), Table)), 2);
    TestEqual(TEXT("contains is case-blind"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"class","op":"contains","value":"light"}]})"), Table)), 3);
    TestEqual(TEXT("in"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"name","op":"in","value":["Sun","Crate","Nope"]}]})"), Table)), 2);
    TestEqual(TEXT("a list holds an element"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"tags","op":"contains","value":"Upper"}]})"), Table)), 1);
    TestEqual(TEXT("missing"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"hidden","op":"missing"}]})"), Table)), 3);
    TestEqual(TEXT("ne on a bool"), QueryTestMatched(QueryTestRun(*this, TEXT(R"({"where":[{"field":"hidden","op":"ne","value":true}]})"), Table)), 3);
    TestEqual(TEXT("a rule of the caller's"), QueryTestMatched(QueryTestRun(*this,
        TEXT(R"({"rule":"pick(r) :- t(r, \"class\", c), contains(\"Light\", c), n(r, \"location.z\", z), z < 600.0."})"), Table)), 2);

    // -1 to an odd power, and the least number by -1, on which the processor traps: every row is picked.
    TestEqual(TEXT("whole-number arithmetic to its ends"), QueryTestMatched(QueryTestRun(*this,
        TEXT(R"({"rule":"pick(r) :- row(r), m = 0 - 1, m ^ 65 = m, m ^ 66 = 1, 3 ^ 4 = 81, least = 0 - 9223372036854775807 - 1, least / m = least, least % m = 0."})"), Table)), 4);

    const TSharedPtr<FJsonObject> Sorted = QueryTestRun(*this, TEXT(R"({"orderBy":[{"field":"location.z","descending":true}],"limit":2,"fields":["name"]})"), Table);
    if (Sorted.IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>> Rows = Sorted->GetArrayField(TEXT("rows"));
        TestEqual(TEXT("two rows"), Rows.Num(), 2);
        TestEqual(TEXT("highest first"), Rows.Num() > 0 ? Rows[0]->AsObject()->GetStringField(TEXT("name")) : FString(), FString(TEXT("Sun")));
        TestEqual(TEXT("only the field selected"), Rows.Num() > 0 ? Rows[0]->AsObject()->Values.Num() : 0, 1);
        TestTrue(TEXT("more match than were returned"), Sorted->GetBoolField(TEXT("truncated")));
    }
    for (const TCHAR* Way : {TEXT("true"), TEXT("false")})
    {
        const TSharedPtr<FJsonObject> Few = QueryTestRun(*this, *FString::Printf(TEXT(R"({"orderBy":[{"field":"hidden","descending":%s}]})"), Way), Table);
        const TArray<TSharedPtr<FJsonValue>> Rows = Few.IsValid() ? Few->GetArrayField(TEXT("rows")) : TArray<TSharedPtr<FJsonValue>>();
        TestTrue(FString::Printf(TEXT("the one row with the field comes first (descending %s)"), Way), Rows.Num() == 4 && Rows[0]->AsObject()->HasField(TEXT("hidden")));
    }
    FString Error;
    TestFalse(TEXT("lt on text is refused"), QueryTestRun(*this, TEXT(R"({"where":[{"field":"class","op":"lt","value":"B"}]})"), Table, nullptr, &Error).IsValid());
    TestTrue(TEXT("as an op the column cannot take"), Error.Contains(TEXT("orders only numbers")));
    TestFalse(TEXT("a rule that does not load is refused"), QueryTestRun(*this, TEXT(R"({"rule":"pick(r) :- nosuch(r)."})"), Table, nullptr, &Error).IsValid());
    TestFalse(TEXT("a rule that derives a relation the rows fill is refused"),
        QueryTestRun(*this, TEXT(R"({"rule":"t(r, \"class\", \"Lamp\") :- row(r). pick(r) :- row(r)."})"), Table, nullptr, &Error).IsValid());
    TestTrue(TEXT("naming the relation"), Error.Contains(TEXT("row, t, n or e")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryGroupDiffTest, "EngineWire.Gateway.ResultQuery.GroupAndDiff",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryGroupDiffTest::RunTest(const FString& Parameters)
{
    const McpResultTables::FTable Before = QueryTestTable(false), After = QueryTestTable(true);
    const TSharedPtr<FJsonObject> Grouped = QueryTestRun(*this, TEXT(R"({"groupBy":"class","aggregates":[{"op":"count"},{"op":"max","field":"location.z"}]})"), Before);
    if (Grouped.IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>> Groups = Grouped->GetArrayField(TEXT("groups"));
        TestEqual(TEXT("three classes"), int32(Grouped->GetNumberField(TEXT("groupCount"))), 3);
        const TSharedPtr<FJsonObject> First = Groups.Num() > 0 ? Groups[0]->AsObject() : MakeShared<FJsonObject>();
        TestEqual(TEXT("most rows first"), First->GetStringField(TEXT("value")), FString(TEXT("PointLight")));
        TestEqual(TEXT("its count"), int32(First->GetNumberField(TEXT("count"))), 2);
        TestEqual(TEXT("its max"), First->GetNumberField(TEXT("max(location.z)")), 500.0);
    }
    const TSharedPtr<FJsonObject> Total = QueryTestRun(*this, TEXT(R"({"where":[{"field":"class","op":"contains","value":"Light"}],"aggregates":[{"op":"sum","field":"location.z"},{"op":"mean","field":"location.z"}]})"), Before);
    if (Total.IsValid())
    {
        TestEqual(TEXT("sum over the matching rows"), Total->GetObjectField(TEXT("aggregates"))->GetNumberField(TEXT("sum(location.z)")), 1800.0);
        TestEqual(TEXT("mean"), Total->GetObjectField(TEXT("aggregates"))->GetNumberField(TEXT("mean(location.z)")), 600.0);
    }
    const TSharedPtr<FJsonObject> Diffed = QueryTestRun(*this, TEXT(R"({"diff":{"against":"before","key":"name"}})"), After, &Before);
    if (Diffed.IsValid())
    {
        const TSharedPtr<FJsonObject> Diff = Diffed->GetObjectField(TEXT("diff"));
        TestEqual(TEXT("one added"), Diff->GetArrayField(TEXT("added"))[0]->AsString(), FString(TEXT("Barrel")));
        TestEqual(TEXT("one removed"), Diff->GetArrayField(TEXT("removed"))[0]->AsString(), FString(TEXT("Crate")));
        const TArray<TSharedPtr<FJsonValue>> Changed = Diff->GetArrayField(TEXT("changed"));
        TestEqual(TEXT("one changed"), Changed.Num(), 1);
        if (Changed.Num() == 1)
        {
            TestEqual(TEXT("the lamp moved"), Changed[0]->AsObject()->GetStringField(TEXT("name")), FString(TEXT("Lamp2")));
            TArray<FString> Fields;
            Changed[0]->AsObject()->TryGetStringArrayField(TEXT("fields"), Fields);
            TestTrue(TEXT("its height is named"), Fields.Contains(TEXT("location.z")));
        }
    }
    // 300 that became "300" reads the same and is another value.
    McpResultTables::FTable Texts = QueryTestTable(false);
    Texts.Rows[0]->AsObject()->GetObjectField(TEXT("location"))->SetStringField(TEXT("z"), TEXT("300"));
    Texts.Columns = McpResultTables::SchemaOf(Texts.Rows);
    const TSharedPtr<FJsonObject> Retyped = QueryTestRun(*this, TEXT(R"({"diff":{"against":"before","key":"name"}})"), Texts, &Before);
    const TArray<TSharedPtr<FJsonValue>> Retold = Retyped.IsValid() ? Retyped->GetObjectField(TEXT("diff"))->GetArrayField(TEXT("changed")) : TArray<TSharedPtr<FJsonValue>>();
    TestTrue(TEXT("a number that became its text is a change, and the only one"), Retold.Num() == 1 && Retold[0]->AsObject()->GetStringField(TEXT("name")) == TEXT("Lamp1"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultTablesKeepTest, "EngineWire.Gateway.ResultQuery.Keep",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultTablesKeepTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    McpResultTables::Reset();
    const McpResultTables::FTable Table = QueryTestTable(false);
    McpResultTables::Keep(TEXT("h1"), TEXT("alice"), TEXT("control_actor.list"), TEXT("actors"), nullptr, Table.Rows, 400);
    FString Code;
    TestTrue(TEXT("the caller that made it finds it"), McpResultTables::Find(TEXT("h1"), TEXT("alice"), Code).IsValid());
    TestFalse(TEXT("another caller does not"), McpResultTables::Find(TEXT("h1"), TEXT("bob"), Code).IsValid());
    TestEqual(TEXT("as forbidden"), Code, FString(TEXT("RESULT_HANDLE_FORBIDDEN")));
    TestFalse(TEXT("an unknown handle"), McpResultTables::Find(TEXT("h2"), TEXT("alice"), Code).IsValid());
    TestEqual(TEXT("as expired"), Code, FString(TEXT("RESULT_HANDLE_EXPIRED")));
    McpResultTables::Reset();
    return true;
}

// A result is kept under its call's owner, as the gateway keeps a reply too large to send whole: an app signed in from
// outside queries its own, and another app, or the same token sent through this machine's door, is refused it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryOwnerTest, "EngineWire.Gateway.ResultQuery.Owner",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryOwnerTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!Subsystem)
    {
        AddError(TEXT("No EngineWire subsystem."));
        return false;
    }
    McpResultTables::Reset();
    const FMcpCapabilityPrincipal Remote = QueryTestCaller(TEXT("scoped:results-owner"), true);
    McpResultTables::Keep(TEXT("owner-test"), McpNativeCallOwner(Remote), TEXT("control_actor.list"), TEXT("actors"), nullptr,
                          QueryTestTable(false).Rows, 400);
    const FMcpCapturedResponse Own = QueryTestAsk(*Subsystem, Remote);
    TestTrue(TEXT("an app from outside queries its own result"), Own.bCaptured && Own.bSuccess);
    TestEqual(TEXT("every row of it"), Own.Result.IsValid() ? int32(Own.Result->GetNumberField(TEXT("total"))) : -1, 4);
    TestEqual(TEXT("a rule that derives a relation the rows fill is an invalid query"),
              QueryTestAsk(*Subsystem, Remote, TEXT("t(r, \"class\", \"Lamp\") :- row(r). pick(r) :- row(r).")).ErrorCode, FString(TEXT("INVALID_QUERY")));
    TestEqual(TEXT("the same token through this machine's door is another caller"),
              QueryTestAsk(*Subsystem, QueryTestCaller(TEXT("scoped:results-owner"), false)).ErrorCode, FString(TEXT("RESULT_HANDLE_FORBIDDEN")));
    TestEqual(TEXT("and so is another app from outside"),
              QueryTestAsk(*Subsystem, QueryTestCaller(TEXT("oauth:results-other"), true)).ErrorCode, FString(TEXT("RESULT_HANDLE_FORBIDDEN")));
    McpResultTables::Reset();
    return true;
}
#endif
