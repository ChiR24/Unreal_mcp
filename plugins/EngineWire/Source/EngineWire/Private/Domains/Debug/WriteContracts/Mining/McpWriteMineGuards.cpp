// Copyright (c) 2025 EngineWire Contributors
//
// The conditions a capability's scope is split on before it is mined (Daikon splits on a condition and its negation):
// what the calls sent, and how many values each field took.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

namespace McpWriteContracts::Mining
{
namespace
{
constexpr int32 MaxGuards = 24;
constexpr int32 MaxGuardValues = 4;
constexpr int32 MaxEmptyGuards = 8;
constexpr int32 MaxSettingGuards = 8;
} // namespace

// The request's own conditions over a scope's samples, both branches of each (Daikon splits on a condition and its
// negation): each field some samples send and others do not; each field with two to four values (a flag, a short choice).
void Guards(const TArray<const FStoredSample*>& Samples, TArray<TPair<FString, TSharedPtr<FJsonValue>>>& Out)
{
    TMap<FString, int32> Present;
    TMap<FString, TMap<FString, TSharedPtr<FJsonValue>>> Values;
    for (const FStoredSample* Sample : Samples)
    {
        for (const auto& Pair : Sample->Vars)
        {
            if (!Pair.Key.StartsWith(TEXT("in.")) || !Pair.Value.IsValid()) continue;
            Present.FindOrAdd(Pair.Key)++;
            FString Text;
            bool bBool = false;
            if (Pair.Value->TryGetString(Text) || Pair.Value->TryGetBool(bBool))
            {
                Values.FindOrAdd(Pair.Key).Add(Text.IsEmpty() ? LexToString(bBool) : Text, Pair.Value);
            }
        }
    }
    for (const auto& Pair : Present)
    {
        if (Pair.Value < Samples.Num() && Out.Num() < MaxGuards) Out.Emplace(Pair.Key, nullptr);
    }
    for (const auto& Pair : Values)
    {
        // mcp-cap: bound (a field with more than MaxGuardValues values is not split on, as Daikon splits only on small domains)
        if (Pair.Value.Num() < 2 || Pair.Value.Num() > MaxGuardValues) continue;
        for (const auto& Value : Pair.Value)
        {
            if (Out.Num() < MaxGuards) Out.Emplace(Pair.Key, Value.Value);
        }
    }
    // And the state before, as Daikon splits on orig(): a list a named object held empty before the call in some samples
    // and not in others (a widget tree's root with no children yet takes the panel added to it whole).
    const TSet<FString> Lists = ListsBefore(Samples);
    const TSharedPtr<FJsonValue> Zero = MakeShared<FJsonValueNumber>(0);
    TMap<FString, TPair<int32, int32>> EmptyOrNot;
    for (const FStoredSample* Sample : Samples)
    {
        const auto Get = [Sample](const FString& Name) { return Sample->Get(Name); };
        for (const FString& Var : Lists)
        {
            const TSharedPtr<FJsonValue>* Value = Sample->Get(Var);
            double Count = 0;
            if (ConditionHolds(Var, Zero, Get)) EmptyOrNot.FindOrAdd(Var).Key++;
            else if (Value && Value->IsValid() && (*Value)->TryGetNumber(Count)) EmptyOrNot.FindOrAdd(Var).Value++;
        }
    }
    TArray<TPair<FString, int32>> Balanced; // the most even splits first
    for (const auto& Pair : EmptyOrNot)
    {
        if (Pair.Value.Key > 0 && Pair.Value.Value > 0) Balanced.Emplace(Pair.Key, FMath::Min(Pair.Value.Key, Pair.Value.Value));
    }
    Balanced.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B) { return A.Value != B.Value ? A.Value > B.Value : A.Key < B.Key; });
    for (int32 Index = 0; Index < Balanced.Num() && Index < MaxEmptyGuards; ++Index)
    {
        Out.Emplace(Balanced[Index].Key, MakeShared<FJsonValueNumber>(0));
    }
    // And the settings the call met, as Daikon splits on a global: one some calls met at a value and others met at
    // another or left to the engine (dynamic global illumination on for some). Only calls that read settings count:
    // one recorded before they were read says nothing of them.
    TMap<FString, TMap<FString, TSharedPtr<FJsonValue>>> Settings;
    TMap<FString, int32> Met;
    int32 Read = 0;
    for (const FStoredSample* Sample : Samples)
    {
        if (!Sample->Vars.Contains(EnvRead)) continue;
        ++Read;
        for (const auto& Pair : Sample->Vars)
        {
            if (Pair.Key == EnvRead || !Pair.Key.StartsWith(EnvPrefix) || !Pair.Value.IsValid()) continue;
            Met.FindOrAdd(Pair.Key)++;
            Settings.FindOrAdd(Pair.Key).Add(TextOf(Pair.Value), Pair.Value);
        }
    }
    TArray<FString> Names;
    Settings.GetKeys(Names);
    Names.Sort();
    int32 Added = 0;
    for (const FString& Name : Names)
    {
        const TMap<FString, TSharedPtr<FJsonValue>>& Seen = Settings[Name];
        // mcp-cap: bound (a field with more than MaxGuardValues values is not split on, as Daikon splits only on small domains)
        if ((Met[Name] == Read && Seen.Num() < 2) || Seen.Num() > MaxGuardValues) continue;
        for (const auto& Value : Seen)
        {
            if (Added++ < MaxSettingGuards) Out.Emplace(Name, Value.Value);
        }
    }
}
} // namespace McpWriteContracts::Mining
