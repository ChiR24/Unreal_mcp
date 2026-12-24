// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Execute/Results/McpResultQuery.h"

#include "Foundation/Datalog/McpDatalog.h"

namespace McpResultQuery
{
namespace
{
// Sort order of two values of one field: missing last, numbers by value, everything else by text.
int32 Compare(const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B)
{
    const bool bA = A.IsValid() && A->Type != EJson::Null, bB = B.IsValid() && B->Type != EJson::Null;
    if (!bA || !bB) return bA == bB ? 0 : bA ? -1 : 1;
    if ((A->Type == EJson::Number || A->Type == EJson::Boolean) && (B->Type == EJson::Number || B->Type == EJson::Boolean))
    {
        const double X = A->Type == EJson::Boolean ? double(A->AsBool()) : A->AsNumber();
        const double Y = B->Type == EJson::Boolean ? double(B->AsBool()) : B->AsNumber();
        return X < Y ? -1 : X > Y ? 1 : 0;
    }
    FString X, Y;
    A->TryGetString(X);
    B->TryGetString(Y);
    return X.Compare(Y, ESearchCase::IgnoreCase);
}

TSharedPtr<FJsonValue> Shown(const TSharedPtr<FJsonValue>& Row, const TArray<FString>& Select)
{
    if (Select.Num() == 0 || !Row.IsValid() || Row->Type != EJson::Object) return Row;
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    for (const FString& Field : Select)
    {
        if (TSharedPtr<FJsonValue> Value = FieldOf(Row, Field)) Out->SetField(Field, Value);
    }
    return MakeShared<FJsonValueObject>(Out);
}

TArray<TSharedPtr<FJsonValue>> Strings(const TArray<TArray<McpDatalog::FValue>>& Rows, int32 Offset, int32 Limit)
{
    TArray<FString> Keys;
    for (const TArray<McpDatalog::FValue>& Row : Rows) Keys.Add(Row[0].Text);
    Keys.Sort();
    TArray<TSharedPtr<FJsonValue>> Out;
    for (int32 Index = Offset; Index < Keys.Num() && Out.Num() < Limit; ++Index) Out.Add(MakeShared<FJsonValueString>(Keys[Index]));
    return Out;
}
TArray<TSharedPtr<FJsonValue>> StringArray(const TArray<FString>& Values)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Value : Values) Out.Add(MakeShared<FJsonValueString>(Value));
    return Out;
}

// What one query may do (McpResultQuery.h): the same for each load of its rule, which spends it on planning, and for its
// one evaluation.
McpDatalog::FEngine::FBudget QueryBudget()
{
    McpDatalog::FEngine::FBudget Budget;
    Budget.Steps = MaxSteps;
    Budget.Derived = MaxDerived;
    Budget.Text = MaxNewText;
    return Budget;
}

// The caller's rule loaded alone, over the relations the rows fill (row, t, n, e; with a diff, row2, t2, n2, e2 as well)
// and pick, its own lines numbered as in the whole program: false with why when it uses a relation it does not declare.
// keep and the program's other relations are among those, so a rule cannot add a keep(r) for a row the table does not
// hold, which Run then reads by index; declaring one of them itself, the whole program refuses it as declared twice.
// Only loaded, never evaluated: the query's one evaluation is Run's Reset, under its budget.
bool LoadsAlone(const FQuery& Query, bool bDiff, FString& OutError)
{
    if (Query.Rule.IsEmpty()) return true;
    FString Text = TEXT(".decl row(r: number)\n.decl t(r: number, f: symbol, v: symbol)\n.decl n(r: number, f: symbol, v: float)\n")
                   TEXT(".decl e(r: number, f: symbol, v: symbol)\n.decl pick(r: number)\n") + Query.Rule + TEXT("\n");
    if (bDiff)
    {
        Text += TEXT(".decl row2(r: number)\n.decl t2(r: number, f: symbol, v: symbol)\n.decl n2(r: number, f: symbol, v: float)\n")
                TEXT(".decl e2(r: number, f: symbol, v: symbol)\n");
    }
    McpDatalog::FEngine Alone;
    Alone.SetBudget(QueryBudget());
    const FString Error = Alone.LoadSouffle(Text, false);
    if (!Error.IsEmpty())
    {
        OutError = TEXT("the rule does not load (it may use row, t, n, e, pick and the relations it declares): ") + Error;
        return false;
    }
    return true;
}

FString AggregateName(const FAggregate& Agg)
{
    return Agg.Op == TEXT("count") ? FString(TEXT("count")) : FString::Printf(TEXT("%s(%s)"), *Agg.Op, *Agg.Field);
}

// The aggregates over every kept row, or each group's (most rows first, then by value), at most Limit groups.
void WriteGroups(const FQuery& Query, const McpDatalog::FEngine& Engine, int32 Matched, const TSharedPtr<FJsonObject>& Out)
{
    if (Query.GroupBy.IsEmpty())
    {
        TSharedPtr<FJsonObject> Totals = MakeShared<FJsonObject>();
        for (int32 Index = 0; Index < Query.Aggregates.Num(); ++Index)
        {
            const FAggregate& Agg = Query.Aggregates[Index];
            const TArray<TArray<McpDatalog::FValue>> Rows = Agg.Op == TEXT("count") ? TArray<TArray<McpDatalog::FValue>>() : Engine.Rows(FString::Printf(TEXT("a%d"), Index));
            if (Agg.Op == TEXT("count")) Totals->SetNumberField(AggregateName(Agg), Matched);
            else if (Rows.Num() > 0) Totals->SetNumberField(AggregateName(Agg), Rows[0][0].AsReal());
        }
        Out->SetObjectField(TEXT("aggregates"), Totals);
        return;
    }
    TMap<FString, TSharedPtr<FJsonObject>> Groups;
    TMap<FString, int64> Counts;
    for (const TArray<McpDatalog::FValue>& Row : Engine.Rows(TEXT("grp")))
    {
        TSharedPtr<FJsonObject> Group = MakeShared<FJsonObject>();
        Group->SetStringField(TEXT("value"), Row[0].Text);
        Group->SetNumberField(TEXT("count"), double(Row[1].Int));
        Groups.Add(Row[0].Text, Group);
        Counts.Add(Row[0].Text, Row[1].Int);
    }
    for (int32 Index = 0; Index < Query.Aggregates.Num(); ++Index)
    {
        if (Query.Aggregates[Index].Op == TEXT("count")) continue;
        for (const TArray<McpDatalog::FValue>& Row : Engine.Rows(FString::Printf(TEXT("a%d"), Index)))
        {
            if (TSharedPtr<FJsonObject>* Group = Groups.Find(Row[0].Text)) (*Group)->SetNumberField(AggregateName(Query.Aggregates[Index]), Row[1].AsReal());
        }
    }
    TArray<FString> Keys;
    Groups.GetKeys(Keys);
    Keys.Sort([&Counts](const FString& A, const FString& B) { return Counts[A] != Counts[B] ? Counts[A] > Counts[B] : A < B; });
    TArray<TSharedPtr<FJsonValue>> List;
    for (int32 Index = 0; Index < Keys.Num() && List.Num() < FMath::Max(Query.Limit, 1); ++Index) List.Add(MakeShared<FJsonValueObject>(Groups[Keys[Index]]));
    Out->SetStringField(TEXT("groupBy"), Query.GroupBy);
    Out->SetNumberField(TEXT("groupCount"), Keys.Num());
    Out->SetArrayField(TEXT("groups"), List);
    if (List.Num() < Keys.Num()) Out->SetBoolField(TEXT("groupsTruncated"), true);
}
} // namespace

TSharedPtr<FJsonValue> FieldOf(const TSharedPtr<FJsonValue>& Row, const FString& Field)
{
    if (!Row.IsValid()) return nullptr;
    if (Row->Type != EJson::Object) return Field == TEXT("value") ? Row : nullptr;
    const TSharedPtr<FJsonObject>& Object = Row->AsObject();
    if (TSharedPtr<FJsonValue> Direct = Object->TryGetField(Field)) return Direct;
    FString Outer, Inner;
    const TSharedPtr<FJsonObject>* Nested = nullptr;
    if (Field.Split(TEXT("."), &Outer, &Inner) && Object->TryGetObjectField(Outer, Nested) && Nested)
    {
        return (*Nested)->TryGetField(Inner);
    }
    return nullptr;
}

bool Run(const FQuery& Query, const McpResultTables::FTable& Table, const McpResultTables::FTable* Against,
         const TSharedPtr<FJsonObject>& Out, FString& OutError)
{
    if (!LoadsAlone(Query, Against != nullptr, OutError)) return false;
    const FString Text = Program(Query, Table, Against, OutError);
    if (Text.IsEmpty()) return false;
    // The budget is set before the program loads, and the load derives nothing: the Reset below is the query's one
    // evaluation (the program's own facts with the rows'), all of it under the budget.
    McpDatalog::FEngine Engine;
    Engine.SetBudget(QueryBudget());
    const FString LoadError = Engine.LoadSouffle(Text, false);
    if (!LoadError.IsEmpty())
    {
        OutError = TEXT("the query does not load: ") + LoadError;
        return false;
    }
    McpDatalog::FFactSet Facts;
    AddFacts(Table, FString(), Facts);
    if (Against) AddFacts(*Against, TEXT("2"), Facts);
    FString FactError;
    if (!Engine.Reset(Facts, FactError))
    {
        if (!Engine.Stopped().IsEmpty())
        {
            // mcp-cap: input (a query past its budget is refused with why; no partial answer is given)
            OutError = TEXT("the query stopped: ") + Engine.Stopped() +
                       TEXT(" (a rule that derives without end, or joins every row with every row, does this): narrow the rule or the where");
            return false;
        }
        // The rows' facts fit the relations the program declares for them, so only a rule of the caller's that derives
        // one of those relations is refused here.
        OutError = TEXT("a rule may derive pick and relations it declares, not row, t, n or e, which the rows fill: ") + FactError;
        return false;
    }
    TArray<int32> Kept;
    for (const TArray<McpDatalog::FValue>& Row : Engine.Rows(TEXT("keep"))) Kept.Add(int32(Row[0].Int));
    Kept.Sort();
    Kept.StableSort([&Query, &Table](int32 A, int32 B) {
        for (const FOrder& Order : Query.OrderBy)
        {
            const TSharedPtr<FJsonValue> Left = FieldOf(Table.Rows[A], Order.Field), Right = FieldOf(Table.Rows[B], Order.Field);
            const int32 C = Compare(Left, Right);
            const bool bBoth = Left.IsValid() && !Left->IsNull() && Right.IsValid() && !Right->IsNull(); // a row without the field comes last either way
            if (C != 0) return Order.bDescending && bBoth ? C > 0 : C < 0;
        }
        return false;
    });
    Out->SetNumberField(TEXT("matched"), Kept.Num());
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = Query.Offset; Index < Kept.Num() && Rows.Num() < Query.Limit; ++Index) Rows.Add(Shown(Table.Rows[Kept[Index]], Query.Select));
    Out->SetArrayField(TEXT("rows"), Rows);
    Out->SetNumberField(TEXT("offset"), Query.Offset);
    Out->SetNumberField(TEXT("returned"), Rows.Num());
    Out->SetBoolField(TEXT("truncated"), Query.Offset + Rows.Num() < Kept.Num());
    if (!Query.GroupBy.IsEmpty() || Query.Aggregates.Num() > 0)
    {
        WriteGroups(Query, Engine, Kept.Num(), Out);
    }
    if (Against)
    {
        const TArray<TArray<McpDatalog::FValue>> Added = Engine.Rows(TEXT("added")), Removed = Engine.Rows(TEXT("removed")), Dup = Engine.Rows(TEXT("dup"));
        TMap<FString, TArray<FString>> Changed;
        for (const TArray<McpDatalog::FValue>& Row : Engine.Rows(TEXT("changed"))) Changed.FindOrAdd(Row[0].Text).AddUnique(Row[1].Text);
        Changed.KeySort(TLess<FString>());
        TArray<TSharedPtr<FJsonValue>> ChangedRows;
        for (const auto& Pair : Changed)
        {
            if (ChangedRows.Num() >= Query.Limit) break;
            TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(Query.DiffKey, Pair.Key);
            TArray<FString> Fields = Pair.Value;
            Fields.Sort();
            Entry->SetArrayField(TEXT("fields"), StringArray(Fields));
            ChangedRows.Add(MakeShared<FJsonValueObject>(Entry));
        }
        TSharedPtr<FJsonObject> Diff = MakeShared<FJsonObject>();
        Diff->SetStringField(TEXT("key"), Query.DiffKey);
        Diff->SetNumberField(TEXT("addedCount"), Added.Num());
        Diff->SetNumberField(TEXT("removedCount"), Removed.Num());
        Diff->SetNumberField(TEXT("changedCount"), Changed.Num());
        Diff->SetArrayField(TEXT("added"), Strings(Added, 0, Query.Limit));
        Diff->SetArrayField(TEXT("removed"), Strings(Removed, 0, Query.Limit));
        Diff->SetArrayField(TEXT("changed"), ChangedRows);
        Diff->SetBoolField(TEXT("truncated"), Added.Num() > Query.Limit || Removed.Num() > Query.Limit || Changed.Num() > Query.Limit);
        if (Dup.Num() > 0) Diff->SetArrayField(TEXT("duplicateKeys"), Strings(Dup, 0, Query.Limit));
        Out->SetObjectField(TEXT("diff"), Diff);
    }
    return true;
}
} // namespace McpResultQuery
