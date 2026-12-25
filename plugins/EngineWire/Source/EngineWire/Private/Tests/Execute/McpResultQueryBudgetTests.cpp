// McpResultQueryBudgetTests.cpp — the work one query_result may do on the game thread (McpResultQuery.h MaxSteps,
// MaxDerived, MaxNewText): a rule that derives without end, a join of every row with every row and a text built ever
// longer are refused with why (INVALID_QUERY), each in about a second (the query is evaluated once, under its budget,
// and the budget's steps follow the time: a long expression, a float written as text and a long text copied each round
// spend what they cost), and a matches pattern that makes a backtracking matcher run for ever answers at once. A rule
// that costs too much before it is evaluated (alternatives that multiply, terms nested without end, a body whose planning
// goes round and round) is refused as soon.

#include "Testing/McpIsolatedTest.h"
#include "MCP/Execute/Results/McpResultQuery.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/SystemControl/Results/McpQueryResultHandler.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
// Rows {name} named Prefix0, Prefix1, ... (Count of them), each name followed by Tail.
TArray<TSharedPtr<FJsonValue>> BudgetTestRows(int32 Count, const FString& Prefix, const FString& Tail = FString())
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), FString::Printf(TEXT("%s%d%s"), *Prefix, Index, *Tail));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

McpResultTables::FTable BudgetTestTable(const TArray<TSharedPtr<FJsonValue>>& Rows)
{
    McpResultTables::FTable Table;
    Table.Rows = Rows;
    Table.Columns = McpResultTables::SchemaOf(Table.Rows);
    return Table;
}

// Runs QueryJson on Table: true when it answered (Out set), false with OutError.
bool BudgetTestRun(const FString& QueryJson, const McpResultTables::FTable& Table, TSharedPtr<FJsonObject>& Out, FString& OutError)
{
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(QueryJson), Payload);
    McpResultQuery::FQuery Query;
    Out = MakeShared<FJsonObject>();
    return Payload.IsValid() && McpResultQuery::Parse(Payload, Query, OutError) && McpResultQuery::Run(Query, Table, nullptr, Out, OutError);
}

FString BudgetTestRule(const TCHAR* Rule)
{
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("rule"), Rule);
    FString Json;
    FJsonSerializer::Serialize(Payload.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
    return Json;
}

// How many times slower than a free desktop this machine is now, 1 at least: by a quarter of a query's 40,000,000 steps,
// which takes 0.14 s there. The seconds a query is held to grow with it: a busy machine slows both alike (0.5 s alone, 5 s
// beside a build), while a budget that grew does not pass.
double BudgetTestLoad()
{
    McpDatalog::FEngine Engine;
    McpDatalog::FEngine::FBudget Quarter;
    Quarter.Steps = 10000000;
    Engine.SetBudget(Quarter);
    const double Began = FPlatformTime::Seconds();
    Engine.LoadSouffle(TEXT(".decl c(x: number)\nc(0).\nc(x + 1) :- c(x)."));
    return FMath::Max(1.0, (FPlatformTime::Seconds() - Began) / 0.14);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpResultQueryBudgetTest, "EngineWire.Gateway.ResultQuery.Budget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpResultQueryBudgetTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const McpResultTables::FTable Small = BudgetTestTable(BudgetTestRows(4, TEXT("Lamp")));
    TSharedPtr<FJsonObject> Out;
    FString Error;
    // Each is refused in about a second on a free machine: within three, and as many times that as this one is slower.
    double Load = BudgetTestLoad();
    const auto InTime = [&](const TCHAR* What, double Took)
    {
        Load = Took < 3.0 * Load ? Load : FMath::Max(Load, BudgetTestLoad()); // it may have grown busy since
        AddInfo(FString::Printf(TEXT("%s: refused in %.0f ms (the machine %.1f times slower than a free one)"), What, Took * 1000.0, Load));
        TestTrue(FString::Printf(TEXT("%s is refused in about a second (%.2f s, the machine %.1f times slower than a free one)"), What, Took, Load), Took < 3.0 * Load);
    };
    const auto Stops = [&](const TCHAR* What, const FString& Json, const McpResultTables::FTable& Table, const TCHAR* Budget)
    {
        const double Began = FPlatformTime::Seconds();
        Error.Reset();
        TestFalse(FString::Printf(TEXT("%s is refused"), What), BudgetTestRun(Json, Table, Out, Error));
        TestTrue(FString::Printf(TEXT("%s: the refusal says the query stopped past its budget of %s (%s)"), What, Budget, *Error),
                 Error.StartsWith(TEXT("the query stopped: ")) && Error.Contains(Budget));
        InTime(What, FPlatformTime::Seconds() - Began);
    };
    // One fact a round from the program's own fact, from each row (four facts a round reach the derived facts and the
    // steps together: either may stop it), and many facts a round from a wide table.
    Stops(TEXT("a rule that counts up without end"),
          BudgetTestRule(TEXT(".decl c(x: number)\nc(0).\nc(x + 1) :- c(x).\npick(r) :- row(r), c(r).")), Small, TEXT("steps"));
    Stops(TEXT("a rule that counts up without end from each row"),
          BudgetTestRule(TEXT(".decl c(x: number)\nc(r) :- row(r).\nc(x + 1) :- c(x).\npick(r) :- row(r), c(r).")), Small, TEXT("budget of"));
    // A round that evaluates 1000 operators, one that writes a float as text and one that copies a text of 131,072
    // characters: each round spends what it costs, so each stops as soon (spent as one step an operation, they ran on for
    // many seconds).
    FString Sum = TEXT(".decl c(x: number)\nc(0).\nc(x");
    for (int32 Index = 0; Index < 1000; ++Index) Sum += TEXT(" + 1");
    Sum += TEXT(") :- c(x).\npick(r) :- row(r), c(r).");
    Stops(TEXT("a rule that counts up through a sum of 1000"), BudgetTestRule(*Sum), Small, TEXT("steps"));
    Stops(TEXT("a rule that writes a float as text each round"),
          BudgetTestRule(TEXT(".decl c(x: float)\nc(0.0).\nc(x + 0.1) :- c(x), to_string(x) != \"\".\npick(r) :- row(r), c(_).")), Small, TEXT("steps"));
    Stops(TEXT("a rule that copies a long text each round"),
          BudgetTestRule(TEXT(".decl s(x: symbol)\ns(\"ab\").\ns(cat(x, x)) :- s(x), strlen(x) < 100000.\n.decl c(i: number, y: symbol)\n")
                         TEXT("c(0, y) :- s(y), strlen(y) >= 100000.\nc(i + 1, cat(y, \"\")) :- c(i, y).\npick(r) :- row(r), c(r, _).")), Small, TEXT("steps"));
    Stops(TEXT("a text doubled each round"),
          BudgetTestRule(TEXT(".decl s(x: symbol)\ns(\"ab\").\ns(cat(x, x)) :- s(x).\npick(r) :- row(r), s(_).")), Small,
          TEXT("characters of new text"));
    const McpResultTables::FTable Wide = BudgetTestTable(BudgetTestRows(1100, TEXT("Crate")));
    Stops(TEXT("a rule that counts up 1100 new facts a round without end"),
          BudgetTestRule(TEXT(".decl c(x: number)\nc(r) :- row(r).\nc(x + 2000) :- c(x).\npick(r) :- row(r), c(r).")), Wide, TEXT("derived facts"));
    Stops(TEXT("a join of every row with every row"),
          BudgetTestRule(TEXT(".decl q(a: number, b: number)\nq(a, b) :- row(a), row(b).\npick(r) :- q(r, _).")), Wide, TEXT("derived facts"));
    TestTrue(TEXT("and the same table still answers a query in bounds"),
             BudgetTestRun(TEXT(R"({"where":[{"field":"name","op":"contains","value":"crate10"}]})"), Wide, Out, Error) &&
                 Out->GetNumberField(TEXT("matched")) == 111.0);

    // (a+)+b over a run of a's that ends in c: a backtracking matcher tries every split of the run (2^n); this one
    // answers in one pass.
    const McpResultTables::FTable Runs = BudgetTestTable(BudgetTestRows(50, FString::ChrN(40, TEXT('a')), TEXT("c")));
    const double Began = FPlatformTime::Seconds();
    TestTrue(TEXT("a pattern that backtracks without end on a backtracking matcher answers"),
             BudgetTestRun(TEXT(R"({"where":[{"field":"name","op":"matches","value":"(a+)+b"}]})"), Runs, Out, Error));
    TestEqual(TEXT("matching no row"), Out.IsValid() ? Out->GetNumberField(TEXT("matched")) : -1.0, 0.0);
    TestTrue(TEXT("at once"), FPlatformTime::Seconds() - Began < 5.0);
    TestTrue(TEXT("while (a+)+[0-9]+c matches them all"),
             BudgetTestRun(TEXT(R"({"where":[{"field":"name","op":"matches","value":"(a+)+[0-9]+c"}]})"), Runs, Out, Error) &&
                 Out->GetNumberField(TEXT("matched")) == 50.0);
    TestFalse(TEXT("a lookbehind is refused"), BudgetTestRun(TEXT(R"({"where":[{"field":"name","op":"matches","value":"(?<=a)c"}]})"), Runs, Out, Error));
    TestTrue(FString::Printf(TEXT("saying the pattern is not taken (%s)"), *Error), Error.Contains(TEXT("is not taken")));

    TestTrue(TEXT("counts inside counts of nothing answer too"),
             BudgetTestRun(TEXT(R"({"where":[{"field":"name","op":"matches","value":"((((){1000}){1000}){1000}){1000}a+[0-9]+c"}]})"), Runs, Out, Error) &&
                 Out->GetNumberField(TEXT("matched")) == 50.0);

    // Rules that cost too much before anything is evaluated.
    const auto Refuses = [&](const TCHAR* What, const FString& Rule, const TCHAR* Why)
    {
        const double Start = FPlatformTime::Seconds();
        Error.Reset();
        TestFalse(FString::Printf(TEXT("%s is refused"), What), BudgetTestRun(BudgetTestRule(*Rule), Small, Out, Error));
        TestTrue(FString::Printf(TEXT("%s: saying why (%s)"), What, *Error), Error.Contains(Why));
        InTime(What, FPlatformTime::Seconds() - Start);
    };
    FString Ways = TEXT("pick(r) :- row(r)");
    for (int32 Index = 0; Index < 40; ++Index) Ways += TEXT(", (row(r) ; t(r, _, _))");
    Refuses(TEXT("forty pairs of alternatives (2^40 bodies)"), Ways + TEXT("."), TEXT("alternatives multiply"));
    Refuses(TEXT("a term in 3,900 brackets"),
            TEXT("pick(r) :- row(r), r = ") + FString::ChrN(3900, TEXT('(')) + TEXT("r") + FString::ChrN(3900, TEXT(')')) + TEXT("."), TEXT("nests more than 500 deep"));
    Refuses(TEXT("a sum of 3,000"), TEXT("pick(r) :- row(r), r = r") + FString::ChrN(3000, TEXT('1')).Replace(TEXT("1"), TEXT("+0")) + TEXT("."), TEXT("more than 2000 operators"));
    FString Chain = TEXT("pick(r) :- row(r)");
    for (int32 Index = 0; Index < 540; ++Index) Chain += FString::Printf(TEXT(",a%d=a%d+1"), Index, Index + 1);
    Refuses(TEXT("540 assignments, each waiting for the next"), Chain + TEXT(",a540=r."), TEXT("too long to plan"));
    TestTrue(FString::Printf(TEXT("while a rule of a few alternatives and assignments answers (%s)"), *Error),
             BudgetTestRun(BudgetTestRule(TEXT("pick(r) :- (row(r), a = b + 1, b = r, a = 1 ; row(r), r = 2), (row(r) ; t(r, \"name\", \"Lamp2\")).")), Small, Out, Error) &&
                 Out->GetNumberField(TEXT("matched")) == 2.0);

    // Through the handler: a runaway rule is an invalid query.
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!Subsystem)
    {
        AddError(TEXT("No EngineWire subsystem."));
        return false;
    }
    McpResultTables::Reset();
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("scoped:results-budget");
    Caller.Scopes = {EMcpCapabilityScope::Read};
    Caller.bAuthenticated = true;
    const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("path"), TEXT("/Game"));
    const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
    Call->SetObjectField(TEXT("params"), Params);
    McpResultTables::Keep(TEXT("budget-test"), McpCapabilityPrincipal::CallOwner(Caller), TEXT("asset.list"), TEXT("assets"), Call, Small.Rows, 100);
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("handle"), TEXT("budget-test"));
    Payload->SetStringField(TEXT("rule"), TEXT(".decl c(x: number)\nc(0).\nc(x + 1) :- c(x).\npick(r) :- row(r), c(r)."));
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
    const FString Id = TEXT("result-query-budget-test");
    const double HandlerBegan = FPlatformTime::Seconds();
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]() { McpQueryResult::Handle(*Subsystem, Id, Payload, nullptr); }, false);
    InTime(TEXT("a runaway rule through the handler"), FPlatformTime::Seconds() - HandlerBegan);
    TestEqual(TEXT("a runaway rule through the handler is INVALID_QUERY"), Reply.ErrorCode, FString(TEXT("INVALID_QUERY")));
    TestTrue(FString::Printf(TEXT("saying why (%s)"), *Reply.Message), Reply.Message.Contains(TEXT("budget")));
    McpResultTables::Reset();
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
