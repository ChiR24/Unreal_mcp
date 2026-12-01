// Copyright (c) 2025 EngineWire Contributors
//
// The shape kind of the grammar (McpWriteShape.cpp): for each object path a scope's samples hold (an object variable
// that names a subobject, or the bound object's own path), the shape its first sample gives over the request values;
// kept when every sample has that one shape while the paths themselves differ, justified as a constant over the
// distinct paths it held for.
//
// An object reached on two paths (a widget's Slot.Content is the widget; its parent's Slots[1].Parent is the parent) is
// one variable, as Daikon's equality sets make it: the simplest path leads, and the others' claims are the leader's.
// Only inside one package: two packages naming one object is a relation between them, mined as such.

#include "Domains/Debug/WriteContracts/McpWriteMineParts.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"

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

FString PackagePart(const FString& Path)
{
    int32 Dot = INDEX_NONE;
    return Path.FindChar(TEXT('.'), Dot) ? Path.Left(Dot) : Path;
}

bool OnlyPackage(const FStoredSample& Sample, const FString& Path, const TSet<FString>& Used)
{
    for (const FString& Name : Used)
    {
        const TSharedPtr<FJsonValue>* Value = Sample.Get(Name);
        FString Text;
        if (!Value || !(*Value)->TryGetString(Text) || PackagePart(McpRootedContentPath(Text)) != PackagePart(Path)) return false;
    }
    return true;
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
        // Only the asset it lives in from the request, the rest fixed text: a neighbour's name in the fixture that made
        // the samples (a sibling widget's Card#), which says no more of the call than a constant name would.
        if (OnlyPackage(**First, (*(*First)->Get(Var))->AsString(), Used)) continue;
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
namespace
{
// Simpler first: fewer steps through objects and lists, then the shorter text, then by name.
bool Simpler(const FString& A, const FString& B)
{
    const auto Steps = [](const FString& V) { int32 N = 0; for (const TCHAR C : V) N += C == TEXT('.') || C == TEXT('['); return N; };
    return Steps(A) != Steps(B) ? Steps(A) < Steps(B) : A.Len() != B.Len() ? A.Len() < B.Len() : A < B;
}
} // namespace

bool OnePackage(const FStoredSample& Sample, const FString& KeyA, const FString& KeyB)
{
    if (KeyA == KeyB) return true;
    const auto PackageOf = [&Sample](const FString& Key) {
        const FStoredObject* Object = Sample.Objects.FindByPredicate([&Key](const FStoredObject& O) { return O.Key == Key; });
        int32 Dot = INDEX_NONE;
        return Object && Object->Path.FindChar(TEXT('.'), Dot) ? Object->Path.Left(Dot) : FString();
    };
    const FString A = PackageOf(KeyA);
    return !A.IsEmpty() && A == PackageOf(KeyB);
}

TSet<FString> Aliases(const TArray<const FStoredSample*>& Samples)
{
    // Per sample, the variables naming each object: a reference in a stored object's state, or its own path.
    TArray<TMap<FString, TArray<FString>>> ByValue;
    TMap<FString, TArray<int32>> Present;
    for (int32 Index = 0; Index < Samples.Num(); ++Index)
    {
        TMap<FString, TArray<FString>>& Named = ByValue.AddDefaulted_GetRef();
        for (const FStoredObject& Object : Samples[Index]->Objects)
        {
            const auto Add = [&](const FString& Var, const FString& Path) { Named.FindOrAdd(Path).Add(Var); Present.FindOrAdd(Var).Add(Index); };
            if (!Object.Path.IsEmpty()) Add(Object.Key + TEXT("/@path"), Object.Path);
            for (const auto& Pair : Object.Set)
            {
                FString Text;
                if (Pair.Value.IsValid() && Pair.Value->TryGetString(Text) && Text.StartsWith(TEXT("/"))) Add(Object.Key + TEXT("/") + Pair.Key, Text);
            }
        }
    }
    // B is A's alias when A names the same object wherever B names one; B goes when A is the simpler.
    TSet<FString> Out;
    for (const auto& Pair : Present)
    {
        const TArray<int32>& Where = Pair.Value;
        TSet<FString> Leaders;
        for (const auto& Value : ByValue[Where[0]])
        {
            if (!Value.Value.Contains(Pair.Key)) continue;
            for (const FString& Var : Value.Value)
            {
                // Within one asset or level an object named twice is one object; across two (a mesh made from an
                // actor holds the actor's material) it is a relation between them (Carries), not an alias.
                if (Simpler(Var, Pair.Key) && OnePackage(*Samples[Where[0]], ObjectKeyOf(Var), ObjectKeyOf(Pair.Key))) Leaders.Add(Var);
            }
        }
        for (int32 I = 1; I < Where.Num() && Leaders.Num() > 0; ++I)
        {
            TSet<FString> Same;
            for (const auto& Value : ByValue[Where[I]]) if (Value.Value.Contains(Pair.Key)) Same.Append(Value.Value);
            Leaders = Leaders.Intersect(Same);
        }
        if (Leaders.Num() > 0) Out.Add(Pair.Key);
    }
    return Out;
}
} // namespace McpWriteContracts::Mining
