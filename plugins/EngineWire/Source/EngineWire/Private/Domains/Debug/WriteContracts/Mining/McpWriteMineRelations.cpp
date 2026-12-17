// Copyright (c) 2025 EngineWire Contributors
//
// The relation kinds of the grammar (McpWriteMineParts.h): equal, a state value that reads a request value back, and
// linear, a count or amount y = a*x + b over a request size or number or the value before the call. Each is falsified by
// any sample that breaks it and justified by the frequency of the request values it relates. A constant with a few
// exceptions is related to the condition that tells them apart (Explain).

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#include "Algo/AllOf.h"
#include "Algo/NoneOf.h"

namespace McpWriteContracts::Mining
{
namespace
{
constexpr int32 MinDistinctX = 3; // a line through two points always fits; the third is the first that can fail it
} // namespace

void Equalities(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out)
{
    for (const TPair<FString, FString>& State : Vars.State)
    {
        // The samples that hold the state value at all, once per variable: a pair is judged only where both are.
        const FString Var = State.Key + TEXT("/") + State.Value;
        const FString Exists = State.Key + TEXT("/@exists");
        TArray<const FStoredSample*> Holding;
        for (const FStoredSample* Sample : Samples)
        {
            const TSharedPtr<FJsonValue>* There = Sample->Get(Exists);
            bool bThere = false;
            if (There && (*There)->TryGetBool(bThere) && bThere && Sample->Get(Var)) Holding.Add(Sample);
        }
        if (Holding.Num() < MinSamples) continue;
        for (const FString& In : Vars.In)
        {
            FContract Contract = Make(Scope, TEXT("equal"), Var);
            Contract.Other = In;
            // The first sample that can judge it decides whether it is worth checking against all of them.
            EHolds First = EHolds::NotApplicable;
            for (int32 Index = 0; Index < Holding.Num() && First == EHolds::NotApplicable; ++Index)
            {
                const FStoredSample* S = Holding[Index];
                First = S->Get(In) ? HoldsWith(Contract, [S](const FString& Name) { return S->Get(Name); }) : EHolds::NotApplicable;
            }
            TArray<const FStoredSample*> Applicable;
            if (First != EHolds::Yes || !HeldEverywhere(Contract, Samples, Applicable))
            {
                continue;
            }
            // The other request values that read the same in every run it held in: its equality set, kept once.
            bool bLater = false;
            for (const FString& Same : Vars.In)
            {
                if (Same != In && Applicable.ContainsByPredicate([&](const FStoredSample* S) { const TSharedPtr<FJsonValue>* V = S->Get(Same); return !V || TextOf(*V) != TextOf(*S->Get(In)); }) == false)
                {
                    bLater |= Same < In;
                    Contract.Alternatives.Add(Same);
                }
            }
            if (bLater) continue;
            // An element read by position is one element over calls only where its list held one number (Daikon
            // compares sequence elements by index over sequences of one length), as for a constant.
            if (!FixedPositions(Applicable, State.Key, State.Value)) continue;
            // A read-back is the write's only where the call wrote it: a value every call found there already (a text
            // block named like its widget, a binding at [0] the sequence had before) agrees with the request by the
            // fixture, not by the write. As Carries keeps the side the call left alone out, and as a constant must be
            // established, it takes MinSamples calls seen to move it; a trace that cannot tell does not count.
            int32 Written = 0;
            for (const FStoredSample* Sample : Applicable)
            {
                const TSharedPtr<FJsonValue>* Now = Sample->Get(Var);
                Written += Now && Moved(*Sample, State.Key, State.Value, *Now) == EMoved::Yes ? 1 : 0;
            }
            if (Written < MinSamples) continue;
            TArray<FString> Texts;
            for (const FStoredSample* Sample : Applicable) Texts.Add(TextOf(*Sample->Get(In)));
            Keep(Contract, Applicable.Num(), FrequencyChance(Texts), Alpha, Out);
        }
    }
}

void Linears(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out)
{
    TArray<TPair<FString, TArray<FString>>> Pairs; // y, its x candidates
    TArray<FString> Numbers;
    for (const FString& In : Vars.In) if (In.EndsWith(TEXT("#")) || Samples.ContainsByPredicate([&In](const FStoredSample* S) {
        const TSharedPtr<FJsonValue>* V = S->Get(In); return V && (*V)->Type == EJson::Number; })) Numbers.Add(In);
    // A reply number follows a request size (one actor per point sent); a reply that echoes a request number says nothing.
    TArray<FString> Sizes = Numbers.FilterByPredicate([](const FString& X) { return X.EndsWith(TEXT("#")); });
    for (const FString& Derived : Vars.Derived)
    {
        if (Derived.StartsWith(TEXT("out."))) Pairs.Emplace(Derived, Sizes);
        else if (Derived.EndsWith(TEXT("#"))) Pairs.Emplace(Derived, Numbers);
    }
    for (const TPair<FString, FString>& State : Vars.State)
    {
        if (State.Value.EndsWith(TEXT("#")))
        {
            TArray<FString> Xs = Numbers;
            Xs.Add(State.Key + TEXT("/pre/") + State.Value); // orig(y)
            Pairs.Emplace(State.Key + TEXT("/") + State.Value, MoveTemp(Xs));
        }
    }
    for (const TPair<FString, TArray<FString>>& Pair : Pairs)
    {
        // A flag is no amount: read as 0 and 1 it fits a line through any two x (saved = 2 - targetVoices#) that says
        // nothing of a third. A flag that follows a request value is a guarded constant (Guards), not a slope.
        if (Samples.ContainsByPredicate([&Pair](const FStoredSample* S) { const TSharedPtr<FJsonValue>* Y = S->Get(Pair.Key); return Y && Y->IsValid() && (*Y)->Type == EJson::Boolean; }))
        {
            continue;
        }
        for (const FString& X : Pair.Value)
        {
            double X1 = 0, Y1 = 0, X2 = 0, Y2 = 0;
            int32 Points = 0;
            for (const FStoredSample* Sample : Samples)
            {
                const TSharedPtr<FJsonValue>* XV = Sample->Get(X);
                const TSharedPtr<FJsonValue>* YV = Sample->Get(Pair.Key);
                double XN = 0, YN = 0;
                if (!XV || !YV || !(*XV)->TryGetNumber(XN) || !(*YV)->TryGetNumber(YN)) continue;
                if (Points == 0) { X1 = XN; Y1 = YN; Points = 1; }
                else if (!FMath::IsNearlyEqual(XN, X1)) { X2 = XN; Y2 = YN; Points = 2; break; }
            }
            const double A = Points == 2 ? (Y2 - Y1) / (X2 - X1) : 0.0;
            // y = orig(y) says the call left it alone: a frame condition, not what the write does.
            const bool bFrame = X.Contains(TEXT("/pre/")) && FMath::IsNearlyEqual(A, 1.0) && FMath::IsNearlyZero(Y1 - X1);
            if (Points < 2 || FMath::IsNearlyZero(A) || bFrame) continue;
            // A count grows by whole elements: one per unit asked for, or several (two nodes per pin). A count that rises
            // one node per 300 units of a position sent is the fixtures' layout repeating, not what the call does.
            const double B = Y1 - A * X1;
            if (Pair.Key.EndsWith(TEXT("#")) && (!FMath::IsNearlyEqual(A, FMath::RoundToDouble(A)) || !FMath::IsNearlyEqual(B, FMath::RoundToDouble(B)))) continue;
            FContract Contract = Make(Scope, TEXT("linear"), Pair.Key);
            Contract.Other = X;
            Contract.A = A;
            Contract.B = B;
            TArray<const FStoredSample*> Applicable;
            if (!HeldEverywhere(Contract, Samples, Applicable)) continue;
            TArray<FString> Texts;
            TSet<FString> DistinctX;
            for (const FStoredSample* Sample : Applicable) DistinctX.Add(Texts.Add_GetRef(TextOf(*Sample->Get(X))));
            // Two distinct x fix the line the fit was drawn through: every sample at them lies on it whatever y does, so
            // only a third x can falsify it. Fewer is no test of the relation, however many samples repeat the two.
            if (DistinctX.Num() < MinDistinctX) continue;
            Keep(Contract, Applicable.Num(), FrequencyChance(Texts), Alpha, Out);
        }
    }
}
// An object the call writes that holds what another object the call names holds (a converted mesh's material slots
// are the actor's materials): equal over two objects' references, judged like a read-back of a request value, by how
// often the other object's value occurs among the samples. Only references: an object named in two places is the
// write carrying it over; two numbers that agree are more often coincidence than a relation.
void Carries(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out)
{
    const auto RefOf = [](const FStoredSample* S, const FString& Var) {
        const TSharedPtr<FJsonValue>* V = S->Get(Var);
        FString Text;
        return V && V->IsValid() && (*V)->TryGetString(Text) && Text.StartsWith(TEXT("/")) ? Text : FString();
    };
    TArray<FString> Refs;
    for (const TPair<FString, FString>& State : Vars.State)
    {
        const FString Var = State.Key + TEXT("/") + State.Value;
        if (Samples.ContainsByPredicate([&](const FStoredSample* S) { return !RefOf(S, Var).IsEmpty(); })) Refs.Add(Var);
    }
    for (const FString& Var : Refs)
    {
        const FString Key = ObjectKeyOf(Var);
        TArray<FString> Others;
        // Objects of one package (a widget and its Blueprint) name each other by structure; a relation is across two.
        const FStoredSample* const* Both = Samples.FindByPredicate([&](const FStoredSample* S) { return !RefOf(S, Var).IsEmpty(); });
        for (const FString& Other : Refs)
        {
            if (ObjectKeyOf(Other) != Key && Both && !OnePackage(**Both, Key, ObjectKeyOf(Other))) Others.Add(Other);
        }
        // The other object's references that read the same wherever both are there, in at least MinSamples calls.
        TMap<FString, int32> Agree;
        for (const FStoredSample* Sample : Samples)
        {
            const FString Mine = RefOf(Sample, Var);
            if (Mine.IsEmpty()) continue;
            for (int32 Index = Others.Num() - 1; Index >= 0; --Index)
            {
                const FString Theirs = RefOf(Sample, Others[Index]);
                if (Theirs.IsEmpty()) continue;
                if (Theirs != Mine) Others.RemoveAt(Index);
                else Agree.FindOrAdd(Others[Index])++;
            }
        }
        Others.RemoveAll([&Agree](const FString& O) { return Agree.FindRef(O) < MinSamples; });
        if (Others.Num() == 0) continue;
        Others.Sort([](const FString& A, const FString& B) { return A.Len() != B.Len() ? A.Len() < B.Len() : A < B; });
        FContract Contract = Make(Scope, TEXT("equal"), Var);
        Contract.Other = Others[0];
        Contract.Alternatives = TArray<FString>(Others.GetData() + 1, Others.Num() - 1);
        TArray<const FStoredSample*> Applicable;
        if (!HeldEverywhere(Contract, Samples, Applicable)) continue;
        // The side the call left as it found it (the actor, where traces kept every value before) is the source; the
        // relation is stated once, on the side the call wrote.
        const FString Sub = Var.Mid(Key.Len() + 1);
        int32 Known = 0, Kept = 0;
        for (const FStoredSample* Sample : Applicable)
        {
            const FStoredObject* Object = Sample->Objects.FindByPredicate([&Key](const FStoredObject& O) { return O.Key == Key; });
            if (!Object || !Object->bPreAll) continue;
            ++Known;
            const TSharedPtr<FJsonValue>* Before = Object->bHasPre ? Sample->Get(Key + TEXT("/pre/") + Sub) : nullptr;
            Kept += Before && TextOf(*Before) == TextOf(*Sample->Get(Var));
        }
        if (Known >= MinSamples && Kept == Known) continue;
        TArray<FString> Texts;
        for (const FStoredSample* Sample : Applicable) Texts.Add(RefOf(Sample, Var));
        Keep(Contract, Applicable.Num(), FrequencyChance(Texts), Alpha, Out);
    }
}

// A constant that a few calls break may still hold of the calls that sent some field: a button's hover tint is the
// colour code's only when a colour is sent. When exactly the breaking calls leave out a field every holding call sent
// (the first such field by name), the constant is kept guarded by it: Daikon's conditional invariant, its condition
// found from the exceptions instead of from a fixed list of splits. When the exceptions are too many for that, or no
// field tells them apart, the state the call met may (StateAndRequest).

bool Explain(FContract& Contract, const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable)
{
    TArray<const FStoredSample*> Held, Broken;
    for (const FStoredSample* Sample : Samples)
    {
        const EHolds Verdict = HoldsWith(Contract, [Sample](const FString& Name) { return Sample->Get(Name); });
        (Verdict == EHolds::Yes ? Held : Verdict == EHolds::No ? Broken : Applicable).Add(Sample);
    }
    Applicable.Reset();
    if (Broken.Num() == 0 || Held.Num() == 0) return false;
    // Exceptions that all asked for a choice no holding call asked for lie outside the claim's domain however many they
    // are (each static light asked for is one more call outside "movable unless asked otherwise"), so that comes first.
    if (OutsideDomain(Contract, Held, Broken, Samples, Applicable)) return true;
    if (Broken.Num() * 4 > Held.Num()) return StateAndRequest(Contract, Held, Broken, Samples, Applicable); // a split, not a few exceptions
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
    // Or the other branch: a field every exception sent and no holding call did (a slot given, where the panel fills
    // the canvas only without one). One exception sends many fields no other call does, so it takes a few that agree.
    TArray<FString> Unsent;
    for (const auto& Pair : Broken.Num() >= MinSamples ? Broken[0]->Vars : FFlat())
    {
        if (Pair.Key.StartsWith(TEXT("in.")) && Algo::AllOf(Broken, [&Pair](const FStoredSample* S) { return SentField(*S, Pair.Key); }) &&
            Algo::NoneOf(Held, [&Pair](const FStoredSample* S) { return SentField(*S, Pair.Key); }))
        {
            Unsent.Add(Pair.Key);
        }
    }
    if (Fields.Num() == 0 && Unsent.Num() == 0) return StateAndRequest(Contract, Held, Broken, Samples, Applicable);
    Fields.Sort();
    Unsent.Sort();
    // The exceptions agree on several fields (a slot and a colour, both given only to the badge): which one the rule
    // turns on the runs cannot tell, so it holds where none of them is sent, one field of each request object.
    TMap<FString, FString> ByObject;
    for (const FString& Field : Unsent)
    {
        int32 Dot = INDEX_NONE;
        const FString Object = Field.FindLastChar(TEXT('.'), Dot) ? Field.Left(Dot) : Field;
        if (!ByObject.Contains(Object)) ByObject.Add(Object, Field);
    }
    TArray<FString> NoneOf;
    ByObject.GenerateValueArray(NoneOf);
    NoneOf.Sort();
    Contract.Guard = Fields.Num() > 0 ? Fields[0] : FString::Join(NoneOf, GuardSeparator);
    Contract.GuardValue = Fields.Num() > 0 ? TSharedPtr<FJsonValue>() : TSharedPtr<FJsonValue>(MakeShared<FJsonValueNull>());
    return HeldEverywhere(Contract, Samples, Applicable);
}

} // namespace McpWriteContracts::Mining
