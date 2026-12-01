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

#include "Algo/AllOf.h"
#include "Algo/NoneOf.h"

namespace McpWriteContracts::Mining
{
namespace
{
constexpr int32 MaxChoices = 4;
constexpr int32 MaxCategorical = 8;
constexpr int32 MaxChoiceLen = 64;

bool IsChoice(const TSharedPtr<FJsonValue>& Value)
{
    FString Text;
    return Value.IsValid() && (Value->Type == EJson::Boolean ||
           (Value->TryGetString(Text) && Text.Len() <= MaxChoiceLen && !Text.StartsWith(TEXT("/")) && !Text.Contains(TEXT(" "))));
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

// A constant that a few calls break may still hold of the calls that sent some field: a button's hover tint is the
// colour code's only when a colour is sent. When exactly the breaking calls leave out a field every holding call sent
// (the first such field by name), the constant is kept guarded by it: Daikon's conditional invariant, its condition
// found from the exceptions instead of from a fixed list of splits.
bool Explain(FContract& Contract, const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable)
{
    TArray<const FStoredSample*> Held, Broken;
    for (const FStoredSample* Sample : Samples)
    {
        const EHolds Verdict = HoldsWith(Contract, [Sample](const FString& Name) { return Sample->Get(Name); });
        (Verdict == EHolds::Yes ? Held : Verdict == EHolds::No ? Broken : Applicable).Add(Sample);
    }
    Applicable.Reset();
    if (Broken.Num() == 0 || Broken.Num() * 4 > Held.Num()) return false; // a rule with few exceptions, not a split
    TArray<FString> Fields;
    for (const auto& Pair : Held[0]->Vars)
    {
        if (Pair.Key.StartsWith(TEXT("in.")) && Pair.Value.IsValid() && Pair.Value->Type != EJson::Null &&
            Algo::AllOf(Held, [&Pair](const FStoredSample* S) { const TSharedPtr<FJsonValue>* V = S->Vars.Find(Pair.Key); return V && V->IsValid() && (*V)->Type != EJson::Null; }) &&
            Algo::NoneOf(Broken, [&Pair](const FStoredSample* S) { const TSharedPtr<FJsonValue>* V = S->Vars.Find(Pair.Key); return V && V->IsValid() && (*V)->Type != EJson::Null; }))
        {
            Fields.Add(Pair.Key);
        }
    }
    if (Fields.Num() == 0) return false;
    Fields.Sort();
    Contract.Guard = Fields[0];
    return HeldEverywhere(Contract, Samples, Applicable);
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
        if (Field == Contract.Other || Field == Contract.Guard || Contract.Alternatives.Contains(Field) || (!Key.IsEmpty() && Key.Mid(1) == Field)) continue;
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
} // namespace McpWriteContracts::Mining
