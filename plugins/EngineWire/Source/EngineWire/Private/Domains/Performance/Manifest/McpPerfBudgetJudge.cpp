// Copyright (c) 2025 EngineWire Contributors
//
// audit_budgets' rows (McpPerfBudgets.h): each check's row with the budget that applies, what it measured exported as
// facts, and the verdicts of rule set budgets (Resources/Rules/budgets.dl) written back: each row's status, the
// offenders each list keeps, and what the triangle cap counted.

#include "Domains/Performance/Manifest/McpPerfBudgetLevel.h"
#include "Domains/Performance/Manifest/McpPerfBudgets.h"

#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

namespace McpPerfBudgets
{
namespace
{
McpDatalog::FValue CheckOf(const TSharedPtr<FJsonObject>& Row)
{
    return McpDatalog::FValue::Symbol(Row->GetStringField(TEXT("check")));
}
} // namespace

FBudgetRead::FList& FBudgetRead::List(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field)
{
    FList& Out = Lists.FindOrAdd(Row->GetStringField(TEXT("check")));
    Out.Row = Row;
    Out.Field = Field;
    return Out;
}

void FBudgetRead::Item(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, const TSharedPtr<FJsonValue>& Json, double Value, bool bNanite)
{
    FList& List = this->List(Row, Field);
    Facts.Add(TEXT("item"), {CheckOf(Row), McpDatalog::FValue::Number(List.Items.Num()), McpDatalog::FValue::Float(Value), McpDatalog::FValue::Number(bNanite ? 1 : 0)});
    List.Items.Add(Json);
}

void FBudgetRead::Fact(const TSharedPtr<FJsonObject>& Row, const TCHAR* Relation, int64 Value)
{
    Facts.Add(Relation, {CheckOf(Row), McpDatalog::FValue::Number(Value)});
}

TSharedPtr<FJsonObject> AuditRow(const TCHAR* Check, const TCHAR* Field, const TCHAR* Unit, const McpBudgetManifest::FResolved& Budgets)
{
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("check"), Check);
    Row->SetStringField(TEXT("budget"), Field);
    Row->SetStringField(TEXT("unit"), Unit);
    if (const McpBudgetManifest::FValue* Value = Budgets.Find(Field))
    {
        Row->SetNumberField(TEXT("limit"), Value->Value);
        Row->SetStringField(TEXT("source"), Value->Source);
        if (!Value->From.IsEmpty())
        {
            Row->SetStringField(TEXT("from"), Value->From);
        }
    }
    Row->SetStringField(TEXT("status"), TEXT("not_budgeted"));
    return Row;
}

void Judge(FBudgetRead& Read, const TSharedPtr<FJsonObject>& Row, double Measured)
{
    Row->SetNumberField(TEXT("measured"), McpRoundTo(Measured, 100.0));
    Read.Facts.Add(TEXT("measured"), {CheckOf(Row), McpDatalog::FValue::Float(Measured)});
}

void NotMeasured(FBudgetRead& Read, const TSharedPtr<FJsonObject>& Row, const FString& Why)
{
    Row->SetStringField(TEXT("note"), Why);
    Read.Facts.Add(TEXT("unmeasured"), {CheckOf(Row)});
}

bool JudgeRows(FBudgetRead& Read, const TArray<TSharedPtr<FJsonObject>>& Rows, FString& OutError)
{
    for (const TSharedPtr<FJsonObject>& Row : Rows)
    {
        Read.Facts.Add(TEXT("row"), {CheckOf(Row)});
        // A numeric limit; a feature's limit is whether it is allowed, a fact of its own.
        const TSharedPtr<FJsonValue>* Limit = Row->Values.Find(TEXT("limit"));
        if (Limit && (*Limit)->Type == EJson::Number)
        {
            Read.Facts.Add(TEXT("limit"), {CheckOf(Row), McpDatalog::FValue::Float((*Limit)->AsNumber())});
        }
    }
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("budgets"), Read.Facts, Rules, OutError))
    {
        return false;
    }
    TMap<FString, FString> Status;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("status")))
    {
        Status.Add(Row[0].Text, Row[1].Text);
    }
    for (const TSharedPtr<FJsonObject>& Row : Rows)
    {
        // Every row the rules judge gets a status; one they left without (an empty status the summary never counted)
        // is a gap in the rule set, said as such.
        const FString* Judged = Status.Find(Row->GetStringField(TEXT("check")));
        if (!Judged)
        {
            OutError = FString::Printf(TEXT("the budget rules gave check '%s' no status."), *Row->GetStringField(TEXT("check")));
            return false;
        }
        Row->SetStringField(TEXT("status"), *Judged);
    }
    TMap<FString, TArray<int32>> Kept;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("offender")))
    {
        Kept.FindOrAdd(Row[0].Text).Add(int32(Row[1].Int));
    }
    TMap<FString, double> Largest;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("largest")))
    {
        Largest.Add(Row[0].Text, Row[1].AsReal());
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("counted_items")))
    {
        const FBudgetRead::FList* List = Read.Lists.Find(Row[0].Text);
        if (!List || !List->Row.IsValid())
        {
            continue;
        }
        List->Row->SetNumberField(TEXT("meshes"), double(Row[1].Int));
        List->Row->SetNumberField(TEXT("naniteNotCounted"), double(Row[2].Int));
        if (const double* Value = Largest.Find(Row[0].Text))
        {
            List->Row->SetNumberField(TEXT("measured"), McpRoundTo(*Value, 100.0));
        }
        else
        {
            List->Row->SetStringField(TEXT("note"), List->NoneCounted);
        }
    }
    for (const TPair<FString, FBudgetRead::FList>& Pair : Read.Lists)
    {
        if (!Pair.Value.Row.IsValid())
        {
            continue;
        }
        TArray<TSharedPtr<FJsonValue>> Over;
        for (const int32 Index : Kept.FindRef(Pair.Key))
        {
            Over.Add(Pair.Value.Items[Index]);
        }
        SetRows(Pair.Value.Row, *Pair.Value.Field, Over);
    }
    return true;
}
} // namespace McpPerfBudgets
