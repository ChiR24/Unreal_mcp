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

#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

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
        // An element read by its position is one element over calls only when its list held one number (FixedPositions).
        const FString Key = ObjectKeyOf(Var);
        if (!Key.IsEmpty() && !FixedPositions(Applicable, Key, Var.Mid(Key.Len() + 1))) continue;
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

bool SamePackageReference(const FContract& Contract, const TArray<const FStoredSample*>& Samples)
{
    // Two variables of objects in one asset reading the same object (a widget's Slot.Content and the tree's
    // AllWidgets[1]) say how the asset's own objects point at each other, which holds of any such asset, not what the
    // call did. Variables of objects in two packages (a mesh's slot holding an actor's material) relate what the call
    // made to what it read (Carries).
    if (Contract.Kind != TEXT("equal") || !Contract.Other.StartsWith(TEXT("@"))) return false;
    const FString KeyA = ObjectKeyOf(Contract.Var), KeyB = ObjectKeyOf(Contract.Other);
    for (const FStoredSample* Sample : Samples)
    {
        const TSharedPtr<FJsonValue>* A = Sample->Get(Contract.Var);
        const TSharedPtr<FJsonValue>* B = Sample->Get(Contract.Other);
        FString Text;
        if (A && B && A->IsValid() && (*A)->TryGetString(Text) && Text.StartsWith(TEXT("/")) && !KeyA.IsEmpty() && !KeyB.IsEmpty())
        {
            return OnePackage(*Sample, KeyA, KeyB); // the objects the two variables belong to, not the one they name
        }
    }
    return false;
}

TBitArray<> SameObjectTwice(const TArray<FContract>& Contracts, const TArray<const FStoredSample*>& Samples)
{
    // One property of one object read under two names (a tree's root panel as @in.tree.name and as the widget's
    // WidgetTree.RootWidget.Slots[0].Content) is one Daikon variable read twice: the same claim over both is kept on the
    // simpler name. The object is the one the walk inlined under the longest prefix it records (<prefix>.@id), or the
    // bound object itself; two names are one where they reach the same object and property in every sample reading both.
    const auto Owner = [](const FStoredSample& Sample, const FString& Var, FString& OutLeaf) {
        const FString Key = ObjectKeyOf(Var);
        const FStoredObject* Object = Sample.Objects.FindByPredicate([&Key](const FStoredObject& O) { return O.Key == Key; });
        if (!Object) return FString();
        const FString Sub = Var.Mid(Key.Len() + 1);
        for (int32 Dot = Sub.Len() - 1; Dot > 0; --Dot)
        {
            if (Sub[Dot] != TEXT('.')) continue;
            if (const FString* Id = Object->Ids.Find(Sub.Left(Dot + 1))) { OutLeaf = Sub.Mid(Dot + 1); return *Id; }
        }
        OutLeaf = Sub;
        return Object->Path;
    };
    TMap<FString, TArray<int32>> Groups;
    for (int32 Index = 0; Index < Contracts.Num(); ++Index)
    {
        const FContract& C = Contracts[Index];
        if (ObjectKeyOf(C.Var).IsEmpty()) continue;
        FString Value;
        if (C.Value.IsValid()) { const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Value); FJsonSerializer::Serialize(C.Value, FString(), W); }
        Groups.FindOrAdd(FString::Join(TArray<FString>{C.Scope, C.Kind, C.Other, Value, C.Guard, C.AndGuard}, TEXT("|"))).Add(Index);
    }
    TBitArray<> Drop(false, Contracts.Num());
    for (const auto& Group : Groups)
    {
        for (int32 I = 0; I < Group.Value.Num(); ++I)
        {
            for (int32 J = I + 1; J < Group.Value.Num(); ++J)
            {
                const FContract& A = Contracts[Group.Value[I]];
                const FContract& B = Contracts[Group.Value[J]];
                if (A.Var == B.Var || !SameValue(A.GuardValue, B.GuardValue) || !SameValue(A.AndGuardValue, B.AndGuardValue)) continue;
                int32 Both = 0;
                bool bSame = true;
                for (const FStoredSample* Sample : Samples)
                {
                    if (!Sample->bIds) continue; // an older line names no inlined object: unknown, not a difference
                    FString LeafA, LeafB;
                    const FString IdA = Owner(*Sample, A.Var, LeafA);
                    const FString IdB = Owner(*Sample, B.Var, LeafB);
                    if (IdA.IsEmpty() || IdB.IsEmpty() || !Sample->Get(A.Var) || !Sample->Get(B.Var)) continue;
                    if (IdA != IdB || LeafA != LeafB) { bSame = false; break; }
                    ++Both;
                }
                if (bSame && Both >= 2) Drop[Simpler(A.Var, B.Var) ? Group.Value[J] : Group.Value[I]] = true;
            }
        }
    }
    return Drop;
}
} // namespace McpWriteContracts::Mining
