// Copyright (c) 2025 EngineWire Contributors
//
// A contract's observed domain (McpWriteCheck.h): a likely invariant is a claim about the requests it was observed on.
// A capability that does several things by a choice field (edit: add_node or set_pin, kind: sky_sphere or fog) holds
// different postconditions for each; a request outside the choices its runs made is not judged by them.

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"

namespace McpWriteContracts
{
TSharedRef<FJsonValue> SentOf(const TMap<FString, TSharedPtr<FJsonValue>>& Vars)
{
    TSet<FString> Names;
    for (const auto& Pair : Vars)
    {
        const bool bRoot = Pair.Key.StartsWith(TEXT("root.in."));
        if ((!bRoot && !Pair.Key.StartsWith(TEXT("in."))) || !Pair.Value.IsValid() || Pair.Value->Type == EJson::Null) continue;
        const int32 Start = bRoot ? 8 : 3;
        int32 End = Start;
        while (End < Pair.Key.Len() && Pair.Key[End] != TEXT('.') && Pair.Key[End] != TEXT('[') && Pair.Key[End] != TEXT('#')) ++End;
        Names.Add(Pair.Key.Left(End));
    }
    TArray<FString> Sorted = Names.Array();
    Sorted.Sort();
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Name : Sorted) Out.Add(MakeShared<FJsonValueString>(Name));
    return MakeShared<FJsonValueArray>(Out);
}

bool InDomain(const FContract& Contract, FGetVar Vars)
{
    const bool bRelation = Contract.Kind == TEXT("equal") || Contract.Kind == TEXT("linear") || Contract.Kind == TEXT("shape");
    const TSharedPtr<FJsonValue>* Shape = Contract.bSent && !bRelation ? Vars(SentVar) : nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Shape && Shape->IsValid() && (*Shape)->TryGetArray(Names) && Names &&
        Names->ContainsByPredicate([&Contract](const TSharedPtr<FJsonValue>& Name) { return !Contract.Sent.Contains(Name->AsString()); }))
    {
        return false;
    }
    for (const TPair<FString, TArray<TSharedPtr<FJsonValue>>>& Field : Contract.Domain)
    {
        const TSharedPtr<FJsonValue>* Sent = Vars(Field.Key);
        const TSharedPtr<FJsonValue> Value = Sent && Sent->IsValid() && (*Sent)->Type != EJson::Null ? *Sent : MakeShared<FJsonValueNull>();
        if (!Field.Value.ContainsByPredicate([&Value](const TSharedPtr<FJsonValue>& Seen) { return SameValue(Seen, Value); }))
        {
            return false;
        }
    }
    return true;
}

void DomainToJson(const FContract& Contract, const TSharedPtr<FJsonObject>& Out)
{
    if (Contract.Alternatives.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Name : Contract.Alternatives) Names.Add(MakeShared<FJsonValueString>(Name));
        Out->SetArrayField(TEXT("alternatives"), Names);
    }
    if (Contract.Domain.Num() > 0)
    {
        TSharedPtr<FJsonObject> Domain = MakeShared<FJsonObject>();
        for (const TPair<FString, TArray<TSharedPtr<FJsonValue>>>& Field : Contract.Domain) Domain->SetArrayField(Field.Key, Field.Value);
        Out->SetObjectField(TEXT("domain"), Domain);
    }
    if (Contract.bSent)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Name : Contract.Sent) Names.Add(MakeShared<FJsonValueString>(Name));
        Out->SetArrayField(TEXT("sent"), Names);
    }
}

void DomainFromJson(const TSharedPtr<FJsonObject>& Object, FContract& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Object->TryGetArrayField(TEXT("alternatives"), Names) && Names)
    {
        for (const TSharedPtr<FJsonValue>& Name : *Names) Out.Alternatives.Add(Name->AsString());
    }
    const TSharedPtr<FJsonObject>* Domain = nullptr;
    if (Object->TryGetObjectField(TEXT("domain"), Domain) && Domain)
    {
        for (const auto& Pair : (*Domain)->Values)
        {
            const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
            if (Pair.Value.IsValid() && Pair.Value->TryGetArray(Values) && Values) Out.Domain.Emplace(FString(*Pair.Key), *Values);
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Sent = nullptr;
    Out.bSent = Object->TryGetArrayField(TEXT("sent"), Sent) && Sent;
    for (const TSharedPtr<FJsonValue>& Name : Out.bSent ? *Sent : TArray<TSharedPtr<FJsonValue>>()) Out.Sent.Add(Name->AsString());
}
} // namespace McpWriteContracts
