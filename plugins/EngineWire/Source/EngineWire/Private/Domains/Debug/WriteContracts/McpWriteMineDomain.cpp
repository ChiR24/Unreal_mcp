// Copyright (c) 2025 EngineWire Contributors
//
// Each mined contract's observed domain (McpWriteCheck.h, FContract::Domain). A request field is categorical over a
// scope when its runs sent a few short values over and over (at most MaxChoices, each about twice on average): a choice
// of operation, kind or mode rather than a name. A field that names an object (the observer bound one by it) is a name
// however often its values repeat, and a field the contract itself relates is what it generalizes over: neither is a
// choice. The contract keeps the values its own supporting runs sent each one
// with; a later call that makes another choice is outside what the contract was mined from. A constant also keeps the
// top-level request fields its support sent: a call that sends a field none of them did is a new request shape.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"


namespace McpWriteContracts::Mining
{
namespace
{
constexpr int32 MaxChoices = 4;
constexpr int32 MaxCategorical = 8;
constexpr int32 MaxChoiceLen = 64;
constexpr int32 MaxGuards = 24;
constexpr int32 MaxGuardValues = 4;
constexpr int32 MaxEmptyGuards = 8;

bool IsChoice(const TSharedPtr<FJsonValue>& Value)
{
    FString Text;
    return Value.IsValid() && (Value->Type == EJson::Boolean ||
           (Value->TryGetString(Text) && Text.Len() <= MaxChoiceLen && !Text.StartsWith(TEXT("/")) && !Text.Contains(TEXT(" "))));
}
// Every list count the samples read before the call. A list under an inner object that was not there before held
// nothing (ConditionHolds), so the names are gathered over every sample first: a tree with no root yet counts as empty
// for the root's slots.
TSet<FString> ListsBefore(const TArray<const FStoredSample*>& Samples)
{
    TSet<FString> Lists;
    for (const FStoredSample* Sample : Samples)
    {
        for (const FStoredObject& Object : Sample->Objects)
        {
            if (!Object.bHasPre) continue;
            for (const auto& Pair : Object.Pre) if (Pair.Key.EndsWith(TEXT("#"))) Lists.Add(Object.Key + TEXT("/pre/") + Pair.Key);
            if (Object.Defaults) for (const auto& Pair : *Object.Defaults) if (Pair.Key.EndsWith(TEXT("#"))) Lists.Add(Object.Key + TEXT("/pre/") + Pair.Key);
        }
    }
    return Lists;
}
} // namespace

TArray<FString> Categorical(const TArray<const FStoredSample*>& Samples)
{
    TMap<FString, TSet<FString>> Values;
    TMap<FString, int32> Sent;
    TSet<FString> Free;
    for (const FStoredSample* Sample : Samples)
    {
        for (const FStoredObject& Object : Sample->Objects) Free.Add(Object.Key.Mid(1)); // @in.name binds by in.name
        for (const auto& Pair : Sample->Vars)
        {
            if (!Pair.Key.StartsWith(TEXT("in.")) || !Pair.Value.IsValid() || Pair.Value->Type == EJson::Null) continue;
            if (!IsChoice(Pair.Value)) { Free.Add(Pair.Key); continue; }
            Values.FindOrAdd(Pair.Key).Add(TextOf(Pair.Value));
            Sent.FindOrAdd(Pair.Key)++;
        }
    }
    TArray<TPair<int32, FString>> Ranked;
    for (const auto& Pair : Values)
    {
        const int32 Distinct = Pair.Value.Num();
        if (!Free.Contains(Pair.Key) && Distinct <= MaxChoices && Sent[Pair.Key] >= 2 * Distinct && Sent[Pair.Key] >= MinSamples)
        {
            Ranked.Emplace(Sent[Pair.Key], Pair.Key);
        }
    }
    Ranked.Sort([](const TPair<int32, FString>& A, const TPair<int32, FString>& B) { return A.Key != B.Key ? A.Key > B.Key : A.Value < B.Value; });
    TArray<FString> Out;
    for (int32 Index = 0; Index < Ranked.Num() && Index < MaxCategorical; ++Index) Out.Add(Ranked[Index].Value);
    return Out;
}

// An element read by its position (Nodes[3]) is the same element over calls only when its list held the same number
// in each of them: a graph that gained a node puts another node at [3]. A claim about it is kept only then (Daikon
// compares sequence elements by index only over sequences of one length).
bool FixedPositions(const TArray<const FStoredSample*>& Applicable, const FString& Key, const FString& Sub)
{
    for (int32 Open = Sub.Find(TEXT("[")); Open != INDEX_NONE; Open = Sub.Find(TEXT("["), ESearchCase::CaseSensitive, ESearchDir::FromStart, Open + 1))
    {
        const FString Count = Key + TEXT("/") + Sub.Left(Open) + TEXT("#");
        const TSharedPtr<FJsonValue>* First = nullptr;
        for (const FStoredSample* Sample : Applicable)
        {
            const TSharedPtr<FJsonValue>* Value = Sample->Get(Count);
            if (!Value || !Value->IsValid() || (First && !SameValue(*First, *Value))) return false;
            First = First ? First : Value;
        }
    }
    return true;
}

void AssignDomain(const TArray<FString>& Fields, const TArray<const FStoredSample*>& Samples, FContract& Contract)
{
    Contract.Domain.Reset();
    TArray<const FStoredSample*> Support;
    for (const FStoredSample* Sample : Samples)
    {
        if (HoldsWith(Contract, [Sample](const FString& Name) { return Sample->Get(Name); }) == EHolds::Yes) Support.Add(Sample);
    }
    const FString Key = ObjectKeyOf(Contract.Var);
    for (const FString& Field : Fields)
    {
        if (Field == Contract.Other || GuardNames(Contract.Guard).Contains(Field) || GuardNames(Contract.AndGuard).Contains(Field) || Contract.Alternatives.Contains(Field) || (!Key.IsEmpty() && Key.Mid(1) == Field)) continue;
        TArray<TSharedPtr<FJsonValue>> Seen;
        for (const FStoredSample* Sample : Support)
        {
            const TSharedPtr<FJsonValue>* Sent = Sample->Get(Field);
            const TSharedPtr<FJsonValue> Value = Sent && Sent->IsValid() && (*Sent)->Type != EJson::Null ? *Sent : MakeShared<FJsonValueNull>();
            if (!Seen.ContainsByPredicate([&Value](const TSharedPtr<FJsonValue>& V) { return SameValue(V, Value); })) Seen.Add(Value);
        }
        if (Seen.Num() > 0) Contract.Domain.Emplace(Field, MoveTemp(Seen));
    }
    // The request shape the support was observed on, for a claim that relates nothing to the request.
    Contract.bSent = Support.Num() > 0;
    TSet<FString> Sent;
    for (const FStoredSample* Sample : Support)
    {
        const TSharedPtr<FJsonValue>* Names = Sample->Get(SentVar);
        const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
        if (Names && Names->IsValid() && (*Names)->TryGetArray(List) && List)
        {
            for (const TSharedPtr<FJsonValue>& Name : *List) Sent.Add(Name->AsString());
        }
    }
    Contract.Sent = Sent.Array();
    Contract.Sent.Sort();
}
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
}
} // namespace McpWriteContracts::Mining
