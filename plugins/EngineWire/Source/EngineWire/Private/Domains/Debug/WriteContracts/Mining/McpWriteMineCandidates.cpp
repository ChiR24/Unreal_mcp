// Copyright (c) 2025 EngineWire Contributors
//
// The candidates of one scope (McpWriteMine.h). Each kind of the grammar is instantiated over the scope's variables,
// falsified by any sample that breaks it, and justified by the probability that it held in every sample by chance:
// for a relation to a request value, the product over samples of how often that value occurs among them (the chance an
// unrelated variable happened to read each one); for a constant or a non-null over calls that sent different requests,
// one half for each distinct request beyond the first. A state variable only takes part where some sample's object holds
// it away from its class default: a value no call ever moved from the default says nothing about the call.

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"



namespace McpWriteContracts
{
namespace Mining
{

FString TextOf(const TSharedPtr<FJsonValue>& Value)
{
    FString Text;
    double Number = 0;
    bool bBool = false;
    if (!Value.IsValid() || Value->Type == EJson::Null) return TEXT("n:");
    if (Value->TryGetString(Text)) return TEXT("s:") + Text;
    if (Value->TryGetNumber(Number)) return TEXT("d:") + FString::Printf(TEXT("%.6g"), Number);
    return Value->TryGetBool(bBool) ? (bBool ? TEXT("b:1") : TEXT("b:0")) : TEXT("?");
}

// A number or a flag the reply states about what the call did (a count made, existsAfter) is a result, as a return
// value is in Daikon; the reply's envelope (its ledger, receipt, undo handle and the editor details) is not the call's.
bool IsReplyResult(const FString& Name, const TSharedPtr<FJsonValue>& Value)
{
    static const TCHAR* const Envelope[] = {TEXT("out.success"), TEXT("out.ledger."), TEXT("out.receipt."), TEXT("out.undo."),
                                            TEXT("out.details."), TEXT("out.task"), TEXT("out.contractViolations")};
    if (!Name.StartsWith(TEXT("out.")) || !Value.IsValid() || (Value->Type != EJson::Number && Value->Type != EJson::Boolean))
    {
        return false;
    }
    for (const TCHAR* Prefix : Envelope)
    {
        if (Name.StartsWith(Prefix)) return false;
    }
    return true;
}

void Collect(const TArray<const FStoredSample*>& Samples, FVars& Out)
{
    TSet<FString> In, Derived;
    TSet<TPair<FString, FString>> State;
    for (const FStoredSample* Sample : Samples)
    {
        for (const auto& Pair : Sample->Vars)
        {
            if (Pair.Key.StartsWith(TEXT("in.")) && Pair.Value.IsValid() && Pair.Value->Type != EJson::Null) In.Add(Pair.Key);
            else if ((Pair.Key.StartsWith(TEXT("@")) && !Pair.Key.StartsWith(EnvPrefix)) || IsReplyResult(Pair.Key, Pair.Value)) Derived.Add(Pair.Key);
        }
        for (const FStoredObject& Object : Sample->Objects)
        {
            for (const auto& Pair : Object.Set)
            {
                State.Add(TPair<FString, FString>(Object.Key, Pair.Key));
            }
        }
    }
    Out.In = In.Array();
    Out.Derived = Derived.Array();
    Out.State = State.Array();
    Out.In.Sort();
    Out.Derived.Sort();
    Out.State.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value; });
}

const FStoredObject* ObjectOf(const FStoredSample& Sample, const FString& Key)
{
    return Sample.Objects.FindByPredicate([&Key](const FStoredObject& O) { return O.Key == Key; });
}

bool AtDefault(const FStoredSample& Sample, const FString& Key, const FString& Sub, const TSharedPtr<FJsonValue>& Value)
{
    const FStoredObject* Object = ObjectOf(Sample, Key);
    const TSharedPtr<FJsonValue>* Default = Object && Object->Defaults ? Object->Defaults->Find(Sub) : nullptr;
    Default = Default ? Default : InnerDefault(Sample, Key, Sub);
    return Default && SameValue(*Default, Value);
}

// The chance of matching by coincidence: the product of each sample's request value frequency.
double FrequencyChance(const TArray<FString>& Texts)
{
    TMap<FString, int32> Counts;
    for (const FString& Text : Texts) Counts.FindOrAdd(Text)++;
    double Chance = 1.0;
    for (const FString& Text : Texts) Chance *= static_cast<double>(Counts[Text]) / Texts.Num();
    return Counts.Num() < 2 ? 1.0 : Chance;
}

template <typename T>
double RepeatChance(const TSet<T>& Distinct)
{
    return FMath::Pow(0.5, FMath::Max(0, Distinct.Num() - 1));
}

// A value some call moved (it read otherwise before, or the object was not there) is the call's doing; a value every
// call found already there is the object's, a frame condition rather than the write's postcondition. Numbers were
// always read before. Other values only in traces that kept every value (bPreAll): before those, whether a call moved
// one is unknown, and unknown is not moved. An object with nothing read before is one the call made when a request name
// binds it (the observer looked that name up before the call, McpWriteObserve.cpp Bind, and found nothing), or when the
// journal says the call added one; a name only the reply gives was never looked up before, so the object may have been
// there all along. Numbers keep their older reading (nothing before: new), which the traces have always kept.
EMoved Moved(const FStoredSample& Sample, const FString& Key, const FString& Sub, const TSharedPtr<FJsonValue>& Value)
{
    const FStoredObject* Object = ObjectOf(Sample, Key);
    if (!Object || !Value.IsValid()) return EMoved::Unknown;
    const bool bNumber = Value->Type == EJson::Number;
    if (!Object->bHasPre)
    {
        double Added = 0, AddedAssets = 0;
        const TSharedPtr<FJsonValue>* Actors = Sample.Get(TEXT("@touch/added#"));
        const TSharedPtr<FJsonValue>* Assets = Sample.Get(TEXT("@touch/addedAssets#"));
        const bool bAdded = (Actors && Actors->IsValid() && (*Actors)->TryGetNumber(Added) && Added > 0) ||
                            (Assets && Assets->IsValid() && (*Assets)->TryGetNumber(AddedAssets) && AddedAssets > 0);
        return bNumber || Key.StartsWith(TEXT("@in.")) || bAdded ? EMoved::Yes : EMoved::Unknown;
    }
    if (!bNumber && !Object->bPreAll) return EMoved::Unknown;
    const TSharedPtr<FJsonValue>* Before = Sample.Get(Key + TEXT("/pre/") + Sub);
    return Before && SameValue(*Before, Value) ? EMoved::No : EMoved::Yes;
}

// Established when at least MinSamples calls are seen to move it, the support any claim takes: a value no call was seen
// to move (every call found it there, or the traces cannot tell) is no postcondition of the write. Each call's value
// before is held to its own value after: a reference each object kept is not moved because the objects' differ.
bool Established(const TArray<const FStoredSample*>& Applicable, const FString& Var, const FString& Key, const FString& Sub)
{
    int32 Changed = 0;
    for (const FStoredSample* Sample : Applicable)
    {
        const TSharedPtr<FJsonValue>* Now = Sample->Get(Var);
        Changed += Now && Moved(*Sample, Key, Sub, *Now) == EMoved::Yes ? 1 : 0;
    }
    return Changed >= MinSamples;
}

// Tallies a contract over the samples: false on the first sample it breaks; Applicable counts where it held.
bool HeldEverywhere(const FContract& Contract, const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable)
{
    for (const FStoredSample* Sample : Samples)
    {
        const EHolds Verdict = HoldsWith(Contract, [Sample](const FString& Name) { return Sample->Get(Name); });
        if (Verdict == EHolds::No) return false;
        if (Verdict == EHolds::Yes) Applicable.Add(Sample);
    }
    return Applicable.Num() >= MinSamples;
}

FContract Make(const FString& Scope, const TCHAR* Kind, const FString& Var)
{
    FContract Contract;
    Contract.Scope = Scope;
    Contract.Kind = Kind;
    Contract.Var = Var;
    return Contract;
}

void Keep(FContract Contract, int32 Samples, double Chance, double Alpha, TArray<FContract>& Out)
{
    if (Chance < Alpha)
    {
        Contract.Samples = Samples;
        Contract.Chance = Chance;
        Out.Add(MoveTemp(Contract));
    }
}

void Constants(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FString& Var, const FString& Key, const FString& Sub, double Alpha, TArray<FContract>& Out)
{
    TSharedPtr<FJsonValue> First;
    bool bAllRefs = true, bVaries = false, bAnyDefault = false;
    TMap<FString, TPair<TSharedPtr<FJsonValue>, int32>> Counts;
    for (const FStoredSample* Sample : Samples)
    {
        const TSharedPtr<FJsonValue>* Value = Sample->Get(Var);
        if (!Value || !Value->IsValid()) continue;
        bAnyDefault |= !Key.IsEmpty() && AtDefault(*Sample, Key, Sub, *Value);
        bVaries |= First.IsValid() && !SameValue(First, *Value);
        First = First.IsValid() ? First : *Value;
        bAllRefs &= (*Value)->Type == EJson::String && (*Value)->AsString().StartsWith(TEXT("/"));
        TPair<TSharedPtr<FJsonValue>, int32>& Count = Counts.FindOrAdd(TextOf(*Value));
        Count.Key = *Value;
        ++Count.Value;
    }
    if (!First.IsValid() || (Var.EndsWith(TEXT("/@exists")) && !First->AsBool()))
    {
        return;
    }
    // How many elements another object's list holds (a parent panel's slots) is how many siblings the fixture built,
    // not what the call did to the object it names; a count of its own is related to the request sizes instead.
    if (Sub.EndsWith(TEXT("#")) && Samples.ContainsByPredicate([&](const FStoredSample* S) { return S->Get(Var) && InsideInner(*S, Key, Sub); })) return;
    // A reply's own constant (warningCount 0, compiled false) is what the call said, not what it left in the editor: a
    // call that honestly reports a warning has not failed to write. Replies are held to the request by relations.
    if (!bVaries && Key.IsEmpty() && Var.StartsWith(TEXT("out."))) return;
    // Values that differ name an object each (non-null), or are a state constant with exceptions (Explain); the most
    // common value is the candidate then. A value some call left at the class default is not the call's doing.
    const bool bExceptions = bVaries && !bAllRefs;
    if (bExceptions)
    {
        if (Key.IsEmpty()) return;
        for (const auto& Pair : Counts) if (Pair.Value.Value > Counts[TextOf(First)].Value) First = Pair.Value.Key;
        for (const FStoredSample* Sample : Samples)
        {
            const TSharedPtr<FJsonValue>* Value = Sample->Get(Var);
            if (Value && Value->IsValid() && SameValue(*Value, First) && AtDefault(*Sample, Key, Sub, *Value)) return;
        }
    }
    else if (bAnyDefault) return; // the call does not establish it
    FContract Contract = Make(Scope, bVaries && !bExceptions ? TEXT("nonNull") : TEXT("const"), Var);
    if (Contract.Kind == TEXT("const")) Contract.Value = First;
    TArray<const FStoredSample*> Applicable;
    if (!HeldEverywhere(Contract, Samples, Applicable) && (Contract.Kind != TEXT("const") || Key.IsEmpty() || !Explain(Contract, Samples, Applicable))) return;
    if (!Key.IsEmpty() && (!Established(Applicable, Var, Key, Sub) || !FixedPositions(Applicable, Key, Sub))) return;
    // What a fixture lends the object (a reference to an asset it already had, how many of something it holds) is the
    // fixture's, however many calls repeat it: names the caller made up for new objects do not make those calls
    // different, and only a second run (another fixture) can tell. A value the call itself writes into the object it
    // makes (a mobility, an anchor) is observed anew in each new object, so a new name is a new observation of it.
    const bool bLent = !Key.IsEmpty() && Contract.Kind == TEXT("const") && (bAllRefs || Sub.EndsWith(TEXT("#")));
    TSet<uint32> Signatures;
    TSet<FString> Objects, Runs;
    for (const FStoredSample* Sample : Applicable)
    {
        Signatures.Add(bLent || Key.IsEmpty() ? Sample->Signature : Sample->NamedSignature);
        Runs.Add(Sample->Run);
        if (const FStoredObject* Object = Key.IsEmpty() ? nullptr : ObjectOf(*Sample, Key)) Objects.Add(Object->Path);
    }
    if (bLent && Runs.Num() < 2) return;
    // An object's value repeated over calls on that one object is one observation of it, however the requests differ.
    Keep(Contract, Applicable.Num(), FMath::Max(RepeatChance(Signatures), Key.IsEmpty() ? 0.0 : RepeatChance(Objects)), Alpha, Out);
}

void Families(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out)
{
    TSet<FString> Seen;
    for (const TPair<FString, FString>& State : Vars.State)
    {
        int32 Open = INDEX_NONE, Close = INDEX_NONE;
        if (!State.Value.FindChar(TEXT('['), Open) || !State.Value.FindLastChar(TEXT(']'), Close) || Close < Open ||
            State.Value.Find(TEXT("[")) != State.Value.Find(TEXT("["), ESearchCase::CaseSensitive, ESearchDir::FromEnd))
        {
            continue; // one index only
        }
        const FString Family = State.Key + TEXT("/") + State.Value.Left(Open) + TEXT("[*]") + State.Value.Mid(Close + 1);
        if (Seen.Contains(Family)) continue;
        Seen.Add(Family);
        FContract Contract = Make(Scope, TEXT("allNonNull"), Family);
        TArray<const FStoredSample*> Applicable;
        int32 Elements = 0;
        bool bRefs = false;
        for (const FStoredSample* Sample : Samples)
        {
            for (int32 Index = 0; Index < MaxFamily; ++Index)
            {
                const TSharedPtr<FJsonValue>* Item = Sample->Get(Family.Replace(TEXT("[*]"), *FString::Printf(TEXT("[%d]"), Index)));
                Elements += Item && Item->IsValid();
                bRefs |= Item && Item->IsValid() && (*Item)->Type == EJson::String && (*Item)->AsString().StartsWith(TEXT("/"));
            }
        }
        if (!bRefs || Elements < MinSamples || !HeldEverywhere(Contract, Samples, Applicable)) continue;
        TSet<uint32> Signatures;
        for (const FStoredSample* Sample : Applicable) Signatures.Add(Sample->Signature);
        Keep(Contract, Applicable.Num(), RepeatChance(Signatures), Alpha, Out);
    }
}

} // namespace Mining

void MineScope(const FString& Scope, const TArray<const FStoredSample*>& Samples, double Alpha, TArray<FContract>& Out)
{
    using namespace Mining;
    if (Samples.Num() < MinSamples)
    {
        return;
    }
    FVars Vars;
    Collect(Samples, Vars);
    for (const FString& Derived : Vars.Derived)
    {
        Constants(Scope, Samples, Derived, FString(), FString(), Alpha, Out);
    }
    for (const TPair<FString, FString>& State : Vars.State)
    {
        Constants(Scope, Samples, State.Key + TEXT("/") + State.Value, State.Key, State.Value, Alpha, Out);
    }
    Families(Scope, Samples, Vars, Alpha, Out);
    Equalities(Scope, Samples, Vars, Alpha, Out);
    Carries(Scope, Samples, Vars, Alpha, Out);
    Linears(Scope, Samples, Vars, Alpha, Out);
    Shapes(Scope, Samples, Vars, Alpha, Out);
}
} // namespace McpWriteContracts
