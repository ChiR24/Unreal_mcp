// Copyright (c) 2025 EngineWire Contributors
//
// Each mined contract's observed domain (McpWriteCheck.h, FContract::Domain). A request field is categorical over a
// scope when its runs sent a few short values over and over (at most MaxChoices, each about twice on average): a choice
// of operation, kind or mode rather than a name. A field that names an object (the observer bound one by it) is a name
// however often its values repeat, and a field the contract itself relates is what it generalizes over: neither is a
// choice. The contract keeps the values its own supporting runs sent each one
// with; a later call that makes another choice is outside what the contract was mined from. A constant also keeps the
// top-level request fields its support sent: a call that sends a field none of them did is a new request shape. The
// conditions a scope is split on (Guards) and the deeper ones a constant's exceptions call for (StateAndRequest) live here too.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Algo/MaxElement.h"

namespace McpWriteContracts::Mining
{
bool SentField(const FStoredSample& Sample, const FString& Field)
{
    const TSharedPtr<FJsonValue>* V = Sample.Vars.Find(Field);
    return V && V->IsValid() && (*V)->Type != EJson::Null;
}

namespace
{
constexpr int32 MaxChoices = 4;
constexpr int32 MaxCategorical = 8;
constexpr int32 MaxChoiceLen = 64;
constexpr int32 MaxGuards = 24;
constexpr int32 MaxGuardValues = 4;
constexpr int32 MaxEmptyGuards = 8;
constexpr int32 MaxSettingGuards = 8;

// A flag, a short word, or a whole number sent on its own (a level, a mode). A list's size and an element of a list of
// numbers (a colour's alpha, a position) are amounts: a call that sends another is the same request shape.
bool IsChoice(const FString& Field, const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid()) return false;
    if (Value->Type == EJson::Number)
    {
        return !Field.EndsWith(TEXT("#")) && !Field.EndsWith(TEXT("]")) && FMath::IsNearlyEqual(Value->AsNumber(), FMath::RoundToDouble(Value->AsNumber()));
    }
    FString Text;
    return Value->Type == EJson::Boolean ||
           (Value->TryGetString(Text) && Text.Len() <= MaxChoiceLen && !Text.StartsWith(TEXT("/")) && !Text.Contains(TEXT(" ")));
}
constexpr int32 MaxCover = 3; // request fields chosen to tell the exceptions apart, before their objects' other fields

// The fields no holding call sent that cover every exception, most covering first (a slot given to some, a parent slot
// to the rest). Each chosen field brings the rest of its request object that an exception sent and no holding call did,
// so a slot given another way is not "no slot". Empty when they cannot all be covered.
TArray<FString> Cover(const TArray<const FStoredSample*>& Held, const TArray<const FStoredSample*>& Broken)
{
    TSet<FString> Candidates;
    for (const FStoredSample* S : Broken) for (const auto& Pair : S->Vars) if (Pair.Key.StartsWith(TEXT("in.")) && SentField(*S, Pair.Key)) Candidates.Add(Pair.Key);
    TArray<FString> Sorted = Candidates.Array().FilterByPredicate([&Held](const FString& F) { return !Algo::AnyOf(Held, [&F](const FStoredSample* S) { return SentField(*S, F); }); });
    Sorted.Sort();
    TArray<const FStoredSample*> Left = Broken;
    TArray<FString> Out;
    for (int32 Picks = 0; Left.Num() > 0 && Picks < MaxCover; ++Picks) // fields chosen, not the object fields they bring
    {
        const auto Covers = [&Left](const FString& Field) { return Algo::CountIf(Left, [&Field](const FStoredSample* S) { return SentField(*S, Field); }); };
        const FString* Best = Algo::MaxElementBy(Sorted, Covers);
        const int32 Most = Best ? Covers(*Best) : 0;
        if (Most == 0) break;
        // Every field that covers as many: which of them the rule turns on the runs cannot tell, so none of them is sent.
        TArray<FString> Chosen = Sorted.FilterByPredicate([&](const FString& Field) { return Covers(Field) == Most; });
        for (const FString& Pick : Chosen)
        {
            int32 Dot = INDEX_NONE;
            const FString Object = Pick.FindLastChar(TEXT('.'), Dot) && Dot > 2 ? Pick.Left(Dot + 1) : Pick;
            for (const FString& Field : Sorted) if (Field == Pick || Field.StartsWith(Object)) Out.AddUnique(Field);
        }
        Left.RemoveAll([&Chosen](const FStoredSample* S) { return Algo::AnyOf(Chosen, [S](const FString& Field) { return SentField(*S, Field); }); });
    }
    if (Left.Num() > 0) Out.Reset();
    return Out;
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
            if (!IsChoice(Pair.Key, Pair.Value)) { Free.Add(Pair.Key); continue; }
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

void AssignDomain(const TArray<FString>& Fields, const TArray<const FStoredSample*>& Samples, FContract& Contract)
{
    Contract.Domain.Reset();
    Contract.bReplied = false; // the support is every call the claim holds on, whatever it answered
    Contract.Replied.Reset();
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
    // And the replies it was observed on (RepliedOf): a branch of the handler none of them took (the asset already
    // there, nothing to remove, nothing touched) is outside what the claim was mined from, as a choice never made is.
    for (const FStoredSample* Sample : Support) ObserveReplied(Sample->Get(RepliedVar), Contract);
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
        if ((Met[Name] == Read && Seen.Num() < 2) || Seen.Num() > MaxGuardValues) continue;
        for (const auto& Value : Seen)
        {
            if (Added++ < MaxSettingGuards) Out.Emplace(Name, Value.Value);
        }
    }
}

// Daikon's split one level deeper, its conditions found from the exceptions: the state the call met first (a list every
// holding call found empty, the one that sets aside the most exceptions: a panel fills only a canvas that held nothing),
// then the request fields that tell apart the exceptions that met it too (a slot or a parent slot given). The calls
// that met the state and broke the rule must be a few that agree (MinSamples), or none.
bool StateAndRequest(FContract& Contract, const TArray<const FStoredSample*>& Held, const TArray<const FStoredSample*>& Broken,
                     const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable)
{
    const TSharedPtr<FJsonValue> Zero = MakeShared<FJsonValueNumber>(0);
    const auto Empty = [&Zero](const FString& Var, const FStoredSample* S) { return ConditionHolds(Var, Zero, [S](const FString& N) { return S->Get(N); }); };
    TArray<FString> Lists = ListsBefore(Samples).Array();
    Lists.Sort();
    FString State;
    int32 SetAside = 0;
    for (const FString& Var : Lists)
    {
        if (!Algo::AllOf(Held, [&](const FStoredSample* S) { return Empty(Var, S); })) continue;
        const int32 Count = Algo::CountIf(Broken, [&](const FStoredSample* S) { return !Empty(Var, S); });
        if (Count > SetAside) { State = Var; SetAside = Count; }
    }
    if (SetAside < MinSamples) return false;
    const TArray<const FStoredSample*> Met = Broken.FilterByPredicate([&](const FStoredSample* S) { return Empty(State, S); });
    if ((Met.Num() > 0 && Met.Num() < MinSamples) || Met.Num() * 4 > Held.Num()) return false;
    const TArray<FString> Request = Met.Num() > 0 ? Cover(Held, Met) : TArray<FString>();
    if (Met.Num() > 0 && Request.Num() == 0) return false;
    Contract.Guard = State;
    Contract.GuardValue = Zero;
    Contract.AndGuard = FString::Join(Request, GuardSeparator);
    Contract.AndGuardValue = Request.Num() > 0 ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueNull>()) : TSharedPtr<FJsonValue>();
    return HeldEverywhere(Contract, Samples, Applicable);
}
// Daikon's claims hold over the request values they were seen on: where the few exceptions all sent a choice at a value
// no holding call sent it at (a light's mobility asked for as static or stationary, where the rest asked for none or for
// movable), the claim stands and they lie outside its domain (AssignDomain keeps the holding calls' values). They must
// be a few that agree (MinSamples), as the other branches take.
bool OutsideDomain(const FContract& Contract, const TArray<const FStoredSample*>& Held, const TArray<const FStoredSample*>& Broken,
                   const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable)
{
    if (Broken.Num() < MinSamples) return false;
    const auto ValueOf = [](const FStoredSample* S, const FString& Field) -> TSharedPtr<FJsonValue>
    {
        const TSharedPtr<FJsonValue>* V = S->Vars.Find(Field);
        return V && V->IsValid() && (*V)->Type != EJson::Null ? *V : TSharedPtr<FJsonValue>();
    };
    // A choice the calls make again and again (Categorical): a fresh name each call sets every exception apart.
    const TArray<FString> Choices = Categorical(Samples);
    for (const FString& Field : Choices)
    {
        if (Field == Contract.Other || GuardNames(Contract.Guard).Contains(Field)) continue;
        if (!Algo::AllOf(Broken, [&](const FStoredSample* S) { return IsChoice(Field, ValueOf(S, Field)); })) continue;
        const bool bApart = Algo::NoneOf(Held, [&](const FStoredSample* H)
        {
            const TSharedPtr<FJsonValue> Value = ValueOf(H, Field);
            return Value.IsValid() && Algo::AnyOf(Broken, [&](const FStoredSample* S) { return SameValue(ValueOf(S, Field), Value); });
        });
        if (!bApart) continue;
        Applicable.Reset();
        for (const FStoredSample* Sample : Samples)
        {
            if (!Broken.Contains(Sample) && HoldsWith(Contract, [Sample](const FString& Name) { return Sample->Get(Name); }) == EHolds::Yes) Applicable.Add(Sample);
        }
        return Applicable.Num() >= MinSamples;
    }
    return false;
}
} // namespace McpWriteContracts::Mining
