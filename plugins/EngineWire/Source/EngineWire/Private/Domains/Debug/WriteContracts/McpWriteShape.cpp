// Copyright (c) 2025 EngineWire Contributors
//
// The shape of an object path (McpWriteCheck.h): the path with each request value it contains written as the request
// variable's name and each run of digits as #, so "/Game/A/ABP_X.ABP_X:AnimGraph.StateMachine_0.Move.Stand" reads
// "{root.in.blueprintPath}.{root.in.blueprintPath~}:AnimGraph.StateMachine_#.{root.in.machineName}.{in.name}".
// Daikon's string invariants over a path abstracted this way say where a call puts what it makes: a graph made under
// the asset instead of under its node has another shape, while every name and index the requests chose varies freely.

#include "Domains/Debug/WriteContracts/McpWriteCheck.h"

namespace McpWriteContracts
{
namespace
{
constexpr int32 MinPart = 3;

// A path-like value's own name: its last segment, before the object name after '.'.
FString OwnName(const FString& Value)
{
    int32 Slash = INDEX_NONE;
    if (!Value.StartsWith(TEXT("/")) || !Value.FindLastChar(TEXT('/'), Slash)) return FString();
    FString Name = Value.Mid(Slash + 1);
    int32 Dot = INDEX_NONE;
    if (Name.FindChar(TEXT('.'), Dot)) Name.LeftInline(Dot);
    return Name;
}
} // namespace

void ShapeParts(const FString& Name, const TSharedPtr<FJsonValue>& Value, TArray<TPair<FString, FString>>& Out)
{
    FString Text;
    if (!Value.IsValid() || !Value->TryGetString(Text) || Text.Len() < MinPart) return;
    Out.Emplace(Name, Text);
    const FString Own = OwnName(Text);
    if (Own.Len() >= MinPart && Own != Text) Out.Emplace(Name + TEXT("~"), Own);
}

FString ShapeOf(const FString& Path, TArray<TPair<FString, FString>> Parts, TSet<FString>* OutUsed)
{
    Parts.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Value.Len() > B.Value.Len(); });
    FString Out;
    int32 At = 0;
    // An object inside a package no request value names (a level's actor, an engine asset's subobject): the package is
    // where the editor happened to be, written {outer}; what the call controls is the path within it.
    int32 Colon = INDEX_NONE;
    if (Path.StartsWith(TEXT("/")) && Path.FindChar(TEXT(':'), Colon) &&
        !Parts.ContainsByPredicate([&Path](const TPair<FString, FString>& P) { return Path.StartsWith(P.Value); }))
    {
        Out = TEXT("{outer}");
        At = Colon;
    }
    while (At < Path.Len())
    {
        const TPair<FString, FString>* Hit = Parts.FindByPredicate([&](const TPair<FString, FString>& P) {
            return FCString::Strncmp(*Path + At, *P.Value, P.Value.Len()) == 0; });
        if (Hit)
        {
            Out += TEXT("{") + Hit->Key + TEXT("}");
            if (OutUsed) OutUsed->Add(Hit->Key.EndsWith(TEXT("~")) ? Hit->Key.LeftChop(1) : Hit->Key);
            At += Hit->Value.Len();
        }
        else if (FChar::IsDigit(Path[At]))
        {
            Out += TEXT("#");
            while (At < Path.Len() && FChar::IsDigit(Path[At])) ++At;
        }
        else
        {
            Out.AppendChar(Path[At++]);
        }
    }
    return Out;
}
} // namespace McpWriteContracts
