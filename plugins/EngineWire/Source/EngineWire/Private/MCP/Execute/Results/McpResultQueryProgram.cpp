// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Execute/Results/McpResultQuery.h"

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpResultQuery
{
namespace
{
using McpResultTables::EColumnType;
using McpResultTables::FColumn;
using McpResultTables::FTable;

FString Quote(const FString& Text)
{
    FString Out = Text.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")).Replace(TEXT("\n"), TEXT("\\n"));
    return TEXT("\"") + Out + TEXT("\"");
}

FString Real(double Value)
{
    FString Out = FString::SanitizeFloat(Value);
    return Out.Contains(TEXT(".")) || Out.Contains(TEXT("e")) ? Out : Out + TEXT(".0");
}

FString Json(const TSharedPtr<FJsonValue>& Value)
{
    FString Out;
    const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(Value, FString(), Writer);
    Writer->Close();
    return Out;
}

// A value as its text fact holds it: a string as itself, a number as the engine writes it, a bool as true or false,
// anything else as condensed JSON.
FString TextOf(const TSharedPtr<FJsonValue>& Value)
{
    switch (Value->Type)
    {
    case EJson::String: return Value->AsString();
    case EJson::Boolean: return Value->AsBool() ? TEXT("true") : TEXT("false");
    case EJson::Number: return McpDatalog::FValue::Float(Value->AsNumber()).ToString();
    default: return Json(Value);
    }
}

const FColumn* ColumnOf(const FTable& Table, const FString& Field)
{
    return Table.Columns.FindByPredicate([&Field](const FColumn& Column) { return Column.Name.Equals(Field, ESearchCase::CaseSensitive); });
}

void AddValue(McpDatalog::FFactSet& Out, const FString& Suffix, int64 Row, const FString& Field, const TSharedPtr<FJsonValue>& Value)
{
    using McpDatalog::FValue;
    if (!Value.IsValid() || Value->Type == EJson::Null || Value->Type == EJson::None)
    {
        return;
    }
    if (Value->Type == EJson::Object)
    {
        // One level down only; deeper objects stay whole, as JSON text, under the dotted name.
        for (const auto& Inner : Value->AsObject()->Values)
        {
            const TSharedPtr<FJsonValue>& V = Inner.Value;
            if (V.IsValid() && V->Type != EJson::Null && V->Type != EJson::None)
            {
                const FString Name = Field + TEXT(".") + McpJsonKey(Inner.Key);
                Out.Add(TEXT("t") + Suffix, {FValue::Number(Row), FValue::Symbol(Name), FValue::Symbol(TextOf(V))});
                if (V->Type == EJson::Number || V->Type == EJson::Boolean)
                {
                    Out.Add(TEXT("n") + Suffix, {FValue::Number(Row), FValue::Symbol(Name), FValue::Float(V->Type == EJson::Boolean ? (V->AsBool() ? 1.0 : 0.0) : V->AsNumber())});
                }
            }
        }
        return;
    }
    Out.Add(TEXT("t") + Suffix, {FValue::Number(Row), FValue::Symbol(Field), FValue::Symbol(TextOf(Value))});
    if (Value->Type == EJson::Number || Value->Type == EJson::Boolean)
    {
        Out.Add(TEXT("n") + Suffix, {FValue::Number(Row), FValue::Symbol(Field), FValue::Float(Value->Type == EJson::Boolean ? (Value->AsBool() ? 1.0 : 0.0) : Value->AsNumber())});
    }
    if (Value->Type == EJson::Array)
    {
        for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
        {
            if (Element.IsValid() && Element->Type != EJson::Null)
            {
                Out.Add(TEXT("e") + Suffix, {FValue::Number(Row), FValue::Symbol(Field), FValue::Symbol(TextOf(Element))});
            }
        }
    }
}

// The literals one condition adds to keep's body (Rel: "" for the table, "2" for the one a diff compares with);
// Aux receives any rule the condition needs of its own. Empty with OutError when the column cannot take the op.
FString Literal(const FCondition& Cond, int32 Index, const FString& Rel, const FTable& Table, FString& Aux, FString& OutError)
{
    const FColumn* Column = ColumnOf(Table, Cond.Field);
    const FString F = Quote(Cond.Field);
    const FString V = FString::Printf(TEXT("v%d"), Index);
    const FString Name = FString::Printf(TEXT("c%d%s"), Index, *Rel);
    const bool bNumeric = Column && !Column->bMixed && (Column->Type == EColumnType::Number || Column->Type == EColumnType::Bool);
    const bool bList = Column && Column->Type == EColumnType::List;
    const FString& Op = Cond.Op;
    if (Op == TEXT("exists") || Op == TEXT("missing"))
    {
        Aux += FString::Printf(TEXT(".decl %s(r: number)\n%s(r) :- t%s(r, %s, _).\n"), *Name, *Name, *Rel, *F);
        return (Op == TEXT("exists") ? FString() : FString(TEXT("!"))) + Name + TEXT("(r)");
    }
    const auto Scalar = [&](const TSharedPtr<FJsonValue>& Value, FString& Out) -> bool
    {
        if (!Value.IsValid() || Value->Type == EJson::Null || Value->Type == EJson::Array || Value->Type == EJson::Object)
        {
            OutError = FString::Printf(TEXT("where[%d] on %s: value must be a string, number or bool"), Index, *Cond.Field);
            return false;
        }
        Out = bNumeric && Value->Type != EJson::String ? Real(Value->Type == EJson::Boolean ? (Value->AsBool() ? 1.0 : 0.0) : Value->AsNumber())
                                                         : Quote(TextOf(Value));
        if (bNumeric && Value->Type == EJson::String)
        {
            OutError = FString::Printf(TEXT("where[%d]: %s holds numbers; compare it with a number"), Index, *Cond.Field);
            return false;
        }
        return true;
    };
    FString X;
    if (Op == TEXT("in"))
    {
        if (!Cond.Value.IsValid() || Cond.Value->Type != EJson::Array || Cond.Value->AsArray().Num() == 0)
        {
            OutError = FString::Printf(TEXT("where[%d]: in takes a non-empty array of values"), Index);
            return FString();
        }
        Aux += FString::Printf(TEXT(".decl %s(r: number)\n"), *Name);
        for (const TSharedPtr<FJsonValue>& Each : Cond.Value->AsArray())
        {
            if (!Scalar(Each, X)) return FString();
            Aux += FString::Printf(TEXT("%s(r) :- %s%s(r, %s, %s).\n"), *Name, bNumeric ? TEXT("n") : bList ? TEXT("e") : TEXT("t"), *Rel, *F, *X);
        }
        return FString::Printf(TEXT("%s(r)"), *Name);
    }
    if (!Scalar(Cond.Value, X)) return FString();
    if (Op == TEXT("contains") || Op == TEXT("matches"))
    {
        if (bList && Op == TEXT("contains"))
        {
            return FString::Printf(TEXT("e%s(r, %s, %s)"), *Rel, *F, *X);
        }
        const FString Probe = Op == TEXT("contains") ? Quote(TextOf(Cond.Value).ToLower()) : X;
        if (Op == TEXT("contains"))
        {
            return FString::Printf(TEXT("t%s(r, %s, %s), contains(%s, lower(%s))"), *Rel, *F, *V, *Probe, *V);
        }
        return FString::Printf(TEXT("t%s(r, %s, %s), match(%s, %s)"), *Rel, *F, *V, *Probe, *V);
    }
    if (Op == TEXT("eq"))
    {
        return FString::Printf(TEXT("%s%s(r, %s, %s)"), bNumeric ? TEXT("n") : bList ? TEXT("e") : TEXT("t"), *Rel, *F, *X);
    }
    if (Op == TEXT("ne"))
    {
        return FString::Printf(TEXT("!%s%s(r, %s, %s)"), bNumeric ? TEXT("n") : bList ? TEXT("e") : TEXT("t"), *Rel, *F, *X);
    }
    if (!bNumeric)
    {
        OutError = FString::Printf(TEXT("where[%d]: %s orders only numbers, and %s holds %s"), Index, *Op, *Cond.Field,
                                   Column ? TEXT("text or mixed values") : TEXT("nothing in this table"));
        return FString();
    }
    const TCHAR* Cmp = Op == TEXT("lt") ? TEXT("<") : Op == TEXT("le") ? TEXT("<=") : Op == TEXT("gt") ? TEXT(">") : TEXT(">=");
    return FString::Printf(TEXT("n%s(r, %s, %s), %s %s %s"), *Rel, *F, *V, *V, Cmp, *X);
}

FString Decls(const FString& Rel)
{
    return FString::Printf(TEXT(".decl row%s(r: number)\n.decl t%s(r: number, f: symbol, v: symbol)\n.decl n%s(r: number, f: symbol, v: float)\n")
                           TEXT(".decl e%s(r: number, f: symbol, v: symbol)\n"), *Rel, *Rel, *Rel, *Rel);
}

// keep (or keep2 over the second table): the rows every condition holds for.
bool Keep(const FQuery& Query, const FString& Rel, const FTable& Table, FString& Out, FString& OutError)
{
    FString Body = FString::Printf(TEXT("row%s(r)"), *Rel);
    for (int32 Index = 0; Index < Query.Where.Num(); ++Index)
    {
        const FString Lit = Literal(Query.Where[Index], Index, Rel, Table, Out, OutError);
        if (Lit.IsEmpty()) return false;
        Body += TEXT(", ") + Lit;
    }
    if (!Query.Rule.IsEmpty() && Rel.IsEmpty())
    {
        Body += TEXT(", pick(r)");
    }
    Out += FString::Printf(TEXT(".decl keep%s(r: number)\n.output keep%s\nkeep%s(r) :- %s.\n"), *Rel, *Rel, *Rel, *Body);
    return true;
}
} // namespace

void AddFacts(const FTable& Table, const FString& Suffix, McpDatalog::FFactSet& Out)
{
    for (int32 Row = 0; Row < Table.Rows.Num(); ++Row)
    {
        Out.Add(TEXT("row") + Suffix, {McpDatalog::FValue::Number(Row)});
        const TSharedPtr<FJsonValue>& Value = Table.Rows[Row];
        if (Value.IsValid() && Value->Type == EJson::Object)
        {
            for (const auto& Pair : Value->AsObject()->Values)
            {
                AddValue(Out, Suffix, Row, McpJsonKey(Pair.Key), Pair.Value);
            }
        }
        else
        {
            AddValue(Out, Suffix, Row, TEXT("value"), Value);
        }
    }
}

FString Program(const FQuery& Query, const FTable& Table, const FTable* Against, FString& OutError)
{
    FString Out = Decls(FString());
    if (!Query.Rule.IsEmpty())
    {
        Out += TEXT(".decl pick(r: number)\n") + Query.Rule + TEXT("\n");
    }
    if (!Keep(Query, FString(), Table, Out, OutError)) return FString();
    if (Against)
    {
        Out += Decls(TEXT("2"));
        if (!Keep(Query, TEXT("2"), *Against, Out, OutError)) return FString();
        const FString K = Quote(Query.DiffKey);
        Out += FString::Printf(TEXT(".decl ka(k: symbol, r: number)\n.decl kb(k: symbol, r: number)\n.decl hasa(k: symbol)\n.decl hasb(k: symbol)\n")
            TEXT("ka(k, r) :- keep(r), t(r, %s, k).\nkb(k, r) :- keep2(r), t2(r, %s, k).\nhasa(k) :- ka(k, _).\nhasb(k) :- kb(k, _).\n")
            TEXT(".decl added(k: symbol)\n.decl removed(k: symbol)\n.decl changed(k: symbol, f: symbol)\n.decl dup(k: symbol)\n.output added, removed, changed, dup\n")
            TEXT("added(k) :- hasa(k), !hasb(k).\nremoved(k) :- hasb(k), !hasa(k).\n")
            TEXT("changed(k, f) :- ka(k, a), kb(k, b), t(a, f, v), !t2(b, f, v).\nchanged(k, f) :- ka(k, a), kb(k, b), t2(b, f, v), !t(a, f, v).\n")
            // One text, and a number (or a Boolean) on one side only: 1 became "1".
            TEXT(".decl isnum(r: number, f: symbol)\n.decl isnum2(r: number, f: symbol)\nisnum(r, f) :- n(r, f, _).\nisnum2(r, f) :- n2(r, f, _).\n")
            TEXT("changed(k, f) :- ka(k, a), kb(k, b), isnum(a, f), t2(b, f, _), !isnum2(b, f).\nchanged(k, f) :- ka(k, a), kb(k, b), isnum2(b, f), t(a, f, _), !isnum(a, f).\n")
            TEXT("dup(k) :- hasa(k), c = count : { ka(k, _) }, c > 1.\ndup(k) :- hasb(k), c = count : { kb(k, _) }, c > 1.\n"), *K, *K);
    }
    if (!Query.GroupBy.IsEmpty())
    {
        const FString G = Quote(Query.GroupBy);
        Out += FString::Printf(TEXT(".decl gkey(g: symbol)\ngkey(g) :- keep(r), t(r, %s, g).\n.decl grp(g: symbol, c: number)\n.output grp\n")
                               TEXT("grp(g, c) :- gkey(g), c = count : { t(r, %s, g), keep(r) }.\n"), *G, *G);
    }
    for (int32 Index = 0; Index < Query.Aggregates.Num(); ++Index)
    {
        const FAggregate& Agg = Query.Aggregates[Index];
        if (Agg.Op == TEXT("count")) continue; // the group's count, or matched
        const FColumn* Column = ColumnOf(Table, Agg.Field);
        if (!Column || Column->bMixed || (Column->Type != EColumnType::Number && Column->Type != EColumnType::Bool))
        {
            OutError = FString::Printf(TEXT("aggregates[%d]: %s takes a number field, and %s %s"), Index, *Agg.Op, *Agg.Field,
                                       Column ? TEXT("holds text or mixed values") : TEXT("is in no row"));
            return FString();
        }
        const FString Fld = Quote(Agg.Field);
        if (Query.GroupBy.IsEmpty())
        {
            Out += FString::Printf(TEXT(".decl a%d(x: float)\n.output a%d\na%d(x) :- x = %s y : { keep(r), n(r, %s, y) }.\n"), Index, Index, Index, *Agg.Op, *Fld);
        }
        else
        {
            Out += FString::Printf(TEXT(".decl a%d(g: symbol, x: float)\n.output a%d\na%d(g, x) :- gkey(g), x = %s y : { t(r, %s, g), keep(r), n(r, %s, y) }.\n"),
                                   Index, Index, Index, *Agg.Op, *Quote(Query.GroupBy), *Fld);
        }
    }
    return Out;
}
} // namespace McpResultQuery
