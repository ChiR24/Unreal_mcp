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
} // namespace

bool Parse(const TSharedPtr<FJsonObject>& Payload, FQuery& Out, FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    if (Payload->TryGetArrayField(TEXT("where"), List))
    {
        if (List->Num() > MaxConditions)
        {
            OutError = FString::Printf(TEXT("where holds %d conditions; at most %d (use rule for more)"), List->Num(), MaxConditions);
            return false;
        }
        for (int32 Index = 0; Index < List->Num(); ++Index)
        {
            const TSharedPtr<FJsonObject>* Item = nullptr;
            FCondition Cond;
            if (!(*List)[Index]->TryGetObject(Item) || !(*Item)->TryGetStringField(TEXT("field"), Cond.Field) || Cond.Field.IsEmpty())
            {
                OutError = FString::Printf(TEXT("where[%d] needs field"), Index);
                return false;
            }
            Cond.Op = (*Item)->HasField(TEXT("op")) ? (*Item)->GetStringField(TEXT("op")).ToLower() : TEXT("eq");
            Cond.Value = (*Item)->TryGetField(TEXT("value"));
            if (!Ops().Contains(Cond.Op))
            {
                OutError = FString::Printf(TEXT("where[%d].op '%s' is not one of eq, ne, lt, le, gt, ge, contains, matches, in, exists, missing"), Index, *Cond.Op);
                return false;
            }
            if (!Cond.Value.IsValid() && Cond.Op != TEXT("exists") && Cond.Op != TEXT("missing"))
            {
                OutError = FString::Printf(TEXT("where[%d] (%s) needs value"), Index, *Cond.Op);
                return false;
            }
            Out.Where.Add(MoveTemp(Cond));
        }
    }
    Payload->TryGetStringField(TEXT("rule"), Out.Rule);
    if (Out.Rule.Len() > MaxRuleChars || Out.Rule.Contains(TEXT(".functor")) || Out.Rule.Contains(TEXT(".input")))
    {
        OutError = FString::Printf(TEXT("rule must be Soufflé rules over row, t, n and e deriving pick(r), at most %d characters, with no .functor or .input"), MaxRuleChars);
        return false;
    }
    Payload->TryGetStringField(TEXT("groupBy"), Out.GroupBy);
    if (Payload->TryGetArrayField(TEXT("aggregates"), List))
    {
        for (int32 Index = 0; Index < List->Num(); ++Index)
        {
            const TSharedPtr<FJsonObject>* Item = nullptr;
            FAggregate Agg;
            if (!(*List)[Index]->TryGetObject(Item) || !(*Item)->TryGetStringField(TEXT("op"), Agg.Op) ||
                !TSet<FString>({TEXT("count"), TEXT("sum"), TEXT("min"), TEXT("max"), TEXT("mean")}).Contains(Agg.Op.ToLower()))
            {
                OutError = FString::Printf(TEXT("aggregates[%d] needs op: count, sum, min, max or mean"), Index);
                return false;
            }
            Agg.Op = Agg.Op.ToLower();
            if (!(*Item)->TryGetStringField(TEXT("field"), Agg.Field) && Agg.Op != TEXT("count"))
            {
                OutError = FString::Printf(TEXT("aggregates[%d] (%s) needs field"), Index, *Agg.Op);
                return false;
            }
            Out.Aggregates.Add(MoveTemp(Agg));
        }
    }
    if (Payload->TryGetArrayField(TEXT("orderBy"), List))
    {
        for (const TSharedPtr<FJsonValue>& Each : *List)
        {
            const TSharedPtr<FJsonObject>* Item = nullptr;
            FOrder Order;
            if (Each->TryGetString(Order.Field) || (Each->TryGetObject(Item) && (*Item)->TryGetStringField(TEXT("field"), Order.Field)))
            {
                if (Item) (*Item)->TryGetBoolField(TEXT("descending"), Order.bDescending);
                Out.OrderBy.Add(MoveTemp(Order));
            }
        }
    }
    Payload->TryGetStringArrayField(TEXT("fields"), Out.Select);
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("offset"), Number)) Out.Offset = FMath::Max(0, int32(Number));
    if (Payload->TryGetNumberField(TEXT("limit"), Number)) Out.Limit = FMath::Clamp(int32(Number), 0, MaxLimit);
    const TSharedPtr<FJsonObject>* Diff = nullptr;
    if (Payload->TryGetObjectField(TEXT("diff"), Diff) && (!(*Diff)->TryGetStringField(TEXT("key"), Out.DiffKey) || Out.DiffKey.IsEmpty()))
    {
        OutError = TEXT("diff needs key: the field that names a row in both results (e.g. name, path)");
        return false;
    }
    return true;
}
} // namespace McpResultQuery
