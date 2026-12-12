// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Execute/Results/McpResultQuery.h"

namespace McpResultQuery
{
namespace
{
const TSet<FString>& Ops()
{
    static const TSet<FString> Names = {TEXT("eq"), TEXT("ne"), TEXT("lt"), TEXT("le"), TEXT("gt"), TEXT("ge"), TEXT("contains"),
                                        TEXT("matches"), TEXT("in"), TEXT("exists"), TEXT("missing")};
    return Names;
}

// A refusal: its message, and its code (INVALID_QUERY for a wrong shape, OUT_OF_RANGE past a bound).
struct FRefusal
{
    FString& Error;
    FString* Code;
    bool operator()(const FString& Why, const TCHAR* Kind = TEXT("INVALID_QUERY")) const
    {
        Error = Why;
        if (Code) *Code = Kind;
        return false;
    }
};

// Name's array when Payload has one (null when it has none); false for a value that is no array, or one longer than Max.
bool ArrayOf(const FJsonObject& Payload, const TCHAR* Name, int32 Max, const TArray<TSharedPtr<FJsonValue>>*& Out, const FRefusal& Refuse)
{
    Out = nullptr;
    const TSharedPtr<FJsonValue> Value = Payload.TryGetField(Name);
    if (!Value.IsValid())
    {
        return true;
    }
    if (Value->Type != EJson::Array)
    {
        return Refuse(FString::Printf(TEXT("%s must be an array"), Name));
    }
    Out = &Value->AsArray();
    // mcp-cap: input (more than the record allows is refused, as the schema's maxItems refuses it through /mcp)
    if (Out->Num() > Max)
    {
        return Refuse(FString::Printf(TEXT("%s holds %d entries; at most %d"), Name, Out->Num(), Max), TEXT("OUT_OF_RANGE"));
    }
    return true;
}

// Name's string when Payload has one; false for a value that is no string.
bool StringOf(const FJsonObject& Payload, const TCHAR* Name, FString& Out, const FRefusal& Refuse)
{
    const TSharedPtr<FJsonValue> Value = Payload.TryGetField(Name);
    if (!Value.IsValid())
    {
        return true;
    }
    if (Value->Type != EJson::String)
    {
        return Refuse(FString::Printf(TEXT("%s must be a string"), Name));
    }
    Out = Value->AsString();
    return true;
}

// Name's whole number in [Min, Max] when Payload has one: checked as a double before it becomes an int32, so a
// fraction, an infinity or a number past int32 is refused rather than cut or wrapped.
bool WholeOf(const FJsonObject& Payload, const TCHAR* Name, int32 Min, int32 Max, int32& Out, const FRefusal& Refuse)
{
    const TSharedPtr<FJsonValue> Value = Payload.TryGetField(Name);
    if (!Value.IsValid())
    {
        return true;
    }
    double Number = 0.0;
    if (Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number))
    {
        return Refuse(FString::Printf(TEXT("%s must be a whole number"), Name));
    }
    if (Number < Min || Number > Max)
    {
        return Refuse(FString::Printf(TEXT("%s is %s; it must be %d to %d"), Name, *FString::SanitizeFloat(Number), Min, Max), TEXT("OUT_OF_RANGE"));
    }
    Out = static_cast<int32>(Number);
    return true;
}

bool ParseWhere(const TArray<TSharedPtr<FJsonValue>>& List, FQuery& Out, const FRefusal& Refuse)
{
    for (int32 Index = 0; Index < List.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Item = nullptr;
        FCondition Cond;
        if (!List[Index]->TryGetObject(Item) || !(*Item)->TryGetStringField(TEXT("field"), Cond.Field) || Cond.Field.IsEmpty())
        {
            return Refuse(FString::Printf(TEXT("where[%d] needs field"), Index));
        }
        Cond.Op = TEXT("eq");
        if (!StringOf(**Item, TEXT("op"), Cond.Op, Refuse))
        {
            return false;
        }
        Cond.Op = Cond.Op.ToLower();
        Cond.Value = (*Item)->TryGetField(TEXT("value"));
        if (!Ops().Contains(Cond.Op))
        {
            return Refuse(FString::Printf(TEXT("where[%d].op '%s' is not one of eq, ne, lt, le, gt, ge, contains, matches, in, exists, missing"), Index, *Cond.Op));
        }
        if (!Cond.Value.IsValid() && Cond.Op != TEXT("exists") && Cond.Op != TEXT("missing"))
        {
            return Refuse(FString::Printf(TEXT("where[%d] (%s) needs value"), Index, *Cond.Op));
        }
        Out.Where.Add(MoveTemp(Cond));
    }
    return true;
}

bool ParseAggregates(const TArray<TSharedPtr<FJsonValue>>& List, FQuery& Out, const FRefusal& Refuse)
{
    for (int32 Index = 0; Index < List.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Item = nullptr;
        FAggregate Agg;
        if (!List[Index]->TryGetObject(Item) || !(*Item)->TryGetStringField(TEXT("op"), Agg.Op) ||
            !TSet<FString>({TEXT("count"), TEXT("sum"), TEXT("min"), TEXT("max"), TEXT("mean")}).Contains(Agg.Op.ToLower()))
        {
            return Refuse(FString::Printf(TEXT("aggregates[%d] needs op: count, sum, min, max or mean"), Index));
        }
        Agg.Op = Agg.Op.ToLower();
        if (!StringOf(**Item, TEXT("field"), Agg.Field, Refuse))
        {
            return false;
        }
        if (Agg.Field.IsEmpty() && Agg.Op != TEXT("count"))
        {
            return Refuse(FString::Printf(TEXT("aggregates[%d] (%s) needs field"), Index, *Agg.Op));
        }
        Out.Aggregates.Add(MoveTemp(Agg));
    }
    return true;
}

bool ParseOrder(const TArray<TSharedPtr<FJsonValue>>& List, FQuery& Out, const FRefusal& Refuse)
{
    for (int32 Index = 0; Index < List.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Item = nullptr;
        FOrder Order;
        const bool bNamed = List[Index]->Type == EJson::String ? List[Index]->TryGetString(Order.Field)
            : List[Index]->TryGetObject(Item) && (*Item)->TryGetStringField(TEXT("field"), Order.Field);
        const TSharedPtr<FJsonValue> Descending = Item ? (*Item)->TryGetField(TEXT("descending")) : nullptr;
        if (!bNamed || Order.Field.IsEmpty() || (Descending.IsValid() && Descending->Type != EJson::Boolean))
        {
            return Refuse(FString::Printf(TEXT("orderBy[%d] must be {field, descending (a bool)} or a field name"), Index));
        }
        Order.bDescending = Descending.IsValid() && Descending->AsBool();
        Out.OrderBy.Add(MoveTemp(Order));
    }
    return true;
}
} // namespace

bool Parse(const TSharedPtr<FJsonObject>& Payload, FQuery& Out, FString& OutError, FString* OutCode)
{
    const FRefusal Refuse{OutError, OutCode};
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    if (!ArrayOf(*Payload, TEXT("where"), MaxConditions, List, Refuse) || (List && !ParseWhere(*List, Out, Refuse)))
    {
        return false;
    }
    if (!StringOf(*Payload, TEXT("rule"), Out.Rule, Refuse))
    {
        return false;
    }
    // mcp-cap: input (a longer rule is refused, as the schema's maxLength refuses it through /mcp)
    if (Out.Rule.Len() > MaxRuleChars)
    {
        return Refuse(FString::Printf(TEXT("rule holds %d characters; at most %d"), Out.Rule.Len(), MaxRuleChars), TEXT("OUT_OF_RANGE"));
    }
    if (Out.Rule.Contains(TEXT(".functor")) || Out.Rule.Contains(TEXT(".input")))
    {
        return Refuse(TEXT("rule must be Soufflé rules over row, t, n and e deriving pick(r), with no .functor or .input"));
    }
    if (!StringOf(*Payload, TEXT("groupBy"), Out.GroupBy, Refuse) ||
        !ArrayOf(*Payload, TEXT("aggregates"), MaxAggregates, List, Refuse) || (List && !ParseAggregates(*List, Out, Refuse)) ||
        !ArrayOf(*Payload, TEXT("orderBy"), MaxOrderBy, List, Refuse) || (List && !ParseOrder(*List, Out, Refuse)) ||
        !ArrayOf(*Payload, TEXT("fields"), MaxFields, List, Refuse))
    {
        return false;
    }
    for (int32 Index = 0; List && Index < List->Num(); ++Index)
    {
        if ((*List)[Index]->Type != EJson::String)
        {
            return Refuse(FString::Printf(TEXT("fields[%d] must be a field name"), Index));
        }
        Out.Select.Add((*List)[Index]->AsString());
    }
    if (!WholeOf(*Payload, TEXT("offset"), 0, MAX_int32, Out.Offset, Refuse) || !WholeOf(*Payload, TEXT("limit"), 0, MaxLimit, Out.Limit, Refuse))
    {
        return false;
    }
    const TSharedPtr<FJsonValue> Diff = Payload->TryGetField(TEXT("diff"));
    const TSharedPtr<FJsonObject>* DiffObject = nullptr;
    if (!Diff.IsValid())
    {
        return true;
    }
    if (!Diff->TryGetObject(DiffObject) || !(*DiffObject)->TryGetStringField(TEXT("key"), Out.DiffKey) || Out.DiffKey.IsEmpty() ||
        !(*DiffObject)->TryGetStringField(TEXT("against"), Out.DiffAgainst) || Out.DiffAgainst.IsEmpty())
    {
        return Refuse(TEXT("diff needs against, the handle of the result to compare with, and key, the field that names a row in both (e.g. name, path)"));
    }
    // mcp-cap: input (a longer handle is refused, as the schema's maxLength refuses it through /mcp)
    if (Out.DiffAgainst.Len() > MaxHandleChars)
    {
        return Refuse(FString::Printf(TEXT("diff.against holds %d characters; a handle has at most %d"), Out.DiffAgainst.Len(), MaxHandleChars), TEXT("OUT_OF_RANGE"));
    }
    return true;
}
} // namespace McpResultQuery
