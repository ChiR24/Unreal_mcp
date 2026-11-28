// Copyright (c) 2025 EngineWire Contributors
//
// The relation kinds of the grammar (McpWriteMineParts.h): equal, a state value that reads a request value back, and
// linear, a count or amount y = a*x + b over a request size or number or the value before the call. Each is falsified by
// any sample that breaks it and justified by the frequency of the request values it relates.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

namespace McpWriteContracts::Mining
{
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
            FContract Contract = Make(Scope, TEXT("linear"), Pair.Key);
            Contract.Other = X;
            Contract.A = A;
            Contract.B = Y1 - A * X1;
            TArray<const FStoredSample*> Applicable;
            if (!HeldEverywhere(Contract, Samples, Applicable)) continue;
            TArray<FString> Texts;
            for (const FStoredSample* Sample : Applicable) Texts.Add(TextOf(*Sample->Get(X)));
            Keep(Contract, Applicable.Num(), FrequencyChance(Texts), Alpha, Out);
        }
    }
}
} // namespace McpWriteContracts::Mining
