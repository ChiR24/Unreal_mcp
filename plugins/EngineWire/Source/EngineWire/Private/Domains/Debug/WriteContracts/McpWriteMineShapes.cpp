// Copyright (c) 2025 EngineWire Contributors
//
// The shape kind of the grammar (McpWriteShape.cpp): for each object path a scope's samples hold (an object variable
// that names a subobject, or the bound object's own path), the shape its first sample gives over the request values;
// kept when every sample has that one shape while the paths themselves differ, justified as a constant over the
// distinct paths it held for.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

namespace McpWriteContracts::Mining
{
namespace
{
void Candidates(const TArray<const FStoredSample*>& Samples, const FVars& Vars, TArray<FString>& Out)
{
    TSet<FString> Seen;
    for (const FStoredSample* Sample : Samples)
    {
        for (const FStoredObject& Object : Sample->Objects) Seen.Add(Object.Key + TEXT("/@path"));
    }
    for (const TPair<FString, FString>& State : Vars.State)
    {
        const FString Var = State.Key + TEXT("/") + State.Value;
        const FStoredSample* const* First = Samples.FindByPredicate([&Var](const FStoredSample* S) { return S->Get(Var) != nullptr; });
        FString Text;
        if (First && (*(*First)->Get(Var))->TryGetString(Text) && Text.StartsWith(TEXT("/"))) Seen.Add(Var);
    }
    Out = Seen.Array();
    Out.Sort();
}

// Whether the shape holds anything of its own beside the request values: the path of an asset the request named reads
// back only that name, which the bind already says.
bool Literal(const FString& Shape)
{
    int32 Depth = 0;
    for (const TCHAR C : Shape)
    {
        Depth += C == TEXT('{') ? 1 : C == TEXT('}') ? -1 : 0;
        if (Depth == 0 && FChar::IsAlpha(C)) return true;
    }
    return false;
}

void Parts(const FStoredSample& Sample, TArray<TPair<FString, FString>>& Out)
{
    for (const auto& Pair : Sample.Vars)
    {
        if (Pair.Key.StartsWith(TEXT("in.")) || Pair.Key.StartsWith(TEXT("root.in."))) ShapeParts(Pair.Key, Pair.Value, Out);
    }
}
} // namespace

void Shapes(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out)
{
    TArray<FString> Paths;
    Candidates(Samples, Vars, Paths);
    for (const FString& Var : Paths)
    {
        const FStoredSample* const* First = Samples.FindByPredicate([&Var](const FStoredSample* S) {
            const TSharedPtr<FJsonValue>* V = S->Get(Var); return V && V->IsValid() && (*V)->Type == EJson::String; });
        if (!First) continue;
        TArray<TPair<FString, FString>> Sent;
        Parts(**First, Sent);
        TSet<FString> Used;
        const FString Shape = ShapeOf((*(*First)->Get(Var))->AsString(), MoveTemp(Sent), &Used);
        // No request value in it, or nothing but them: it says nothing. Inside a package no request value names (a level's
        // actor) the path holds what the editor chose, the open level and its naming policy (BP_C_0 or BP_C_UAID_...),
        // not what the call did: only a path inside an asset the request names has a shape of the call's.
        if (Used.Num() == 0 || !Literal(Shape) || Shape.StartsWith(TEXT("{outer}"))) continue;
        FContract Contract = Make(Scope, TEXT("shape"), Var);
        Contract.Value = MakeShared<FJsonValueString>(Shape);
        Contract.Alternatives = Used.Array();
        Contract.Alternatives.Sort();
        TArray<const FStoredSample*> Applicable;
        if (!HeldEverywhere(Contract, Samples, Applicable)) continue;
        TSet<FString> Distinct;
        for (const FStoredSample* Sample : Applicable) Distinct.Add((*Sample->Get(Var))->AsString());
        if (Distinct.Num() < 2) continue; // one path over and over: what const says
        Keep(Contract, Applicable.Num(), FMath::Pow(0.5, Distinct.Num() - 1), Alpha, Out);
    }
}
} // namespace McpWriteContracts::Mining
