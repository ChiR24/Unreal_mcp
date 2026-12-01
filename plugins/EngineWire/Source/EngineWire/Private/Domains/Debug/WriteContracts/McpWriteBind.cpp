// Copyright (c) 2025 EngineWire Contributors
//
// A call's scopes and the objects its names bind (McpWriteContractsTypes.h). Daikon instruments each procedure entry
// and exit; here a capability is the procedure and each list of objects in its request (a widget tree's children, a
// batch's steps) a nested program point of its own, so a relation can hold per element ("each child's padding reads
// back on the widget that child names").

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/UObjectHash.h"

namespace McpWriteContracts
{
namespace
{
// tree.children[] + children[] is tree.children[]: a recursive list is one program point whatever its depth.
FString JoinScope(const FString& Parent, const FString& Segment)
{
    const FString Dotted = TEXT(".") + Segment;
    if (Parent.StartsWith(Segment))
    {
        return Segment;
    }
    const int32 At = Parent.Find(Dotted, ESearchCase::CaseSensitive);
    return At != INDEX_NONE ? Parent.Left(At + Dotted.Len()) : (Parent.IsEmpty() ? Segment : Parent + TEXT(".") + Segment);
}

void Walk(const TSharedPtr<FJsonObject>& Object, const FString& Path, const FString& Prefix, TArray<FScope>& Out, int32 MaxScopes, int32 Depth)
{
    if (!Object.IsValid() || Depth > 8)
    {
        return;
    }
    for (const auto& Pair : Object->Values)
    {
        if (!Pair.Value.IsValid() || Out.Num() >= MaxScopes)
        {
            return;
        }
        const FString Key(*Pair.Key);
        if (Pair.Value->Type == EJson::Object)
        {
            Walk(Pair.Value->AsObject(), Path, Prefix + Key + TEXT("."), Out, MaxScopes, Depth + 1);
            continue;
        }
        if (Pair.Value->Type != EJson::Array)
        {
            continue;
        }
        const FString ScopePath = JoinScope(Path, Prefix + Key + TEXT("[]"));
        for (const TSharedPtr<FJsonValue>& Item : Pair.Value->AsArray())
        {
            if (Out.Num() >= MaxScopes)
            {
                return;
            }
            if (Item.IsValid() && Item->Type == EJson::Object)
            {
                FScope& Scope = Out.AddDefaulted_GetRef();
                Scope.Path = ScopePath;
                Scope.Element = Item->AsObject();
                FlattenJson(Scope.Element, TEXT("in."), Scope.In);
                Walk(Scope.Element, ScopePath, FString(), Out, MaxScopes, Depth + 1);
            }
        }
    }
}
} // namespace

void CollectScopes(const TSharedPtr<FJsonObject>& Payload, TArray<FScope>& Out, int32 MaxScopes)
{
    FScope& Root = Out.AddDefaulted_GetRef();
    Root.Element = Payload;
    FlattenJson(Payload, TEXT("in."), Root.In);
    Walk(Payload, FString(), FString(), Out, MaxScopes, 0);
}

bool CouldName(const FString& Name)
{
    if (Name.Len() < 2 || Name.Len() > 300 || Name.IsNumeric())
    {
        return false;
    }
    if (Name.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("false"), ESearchCase::IgnoreCase) ||
        Name.Equals(TEXT("None"), ESearchCase::IgnoreCase))
    {
        return false;
    }
    int32 Spaces = 0;
    for (const TCHAR C : Name)
    {
        Spaces += C == TEXT(' ');
        if (C == TEXT('\n') || C == TEXT('{') || C == TEXT('(') || Spaces > 2)
        {
            return false; // code, a struct's text or a sentence
        }
    }
    return true;
}

namespace
{
// A Blueprint compile leaves transient copies of its graphs under the asset (the consolidated ExecuteUbergraph_ graph
// holds a copy of every anim graph node, state machines and states included). A name bound to one of those reads the
// compiler's scratch, not what the call wrote, so a name never binds inside a transient object.
bool InsideTransient(const UObject* Inner, const UObject* Owner)
{
    for (const UObject* Walk = Inner; Walk && Walk != Owner; Walk = Walk->GetOuter())
    {
        if (Walk->HasAnyFlags(RF_Transient)) return true;
    }
    return false;
}
} // namespace

UObject* ResolveName(const FString& Name, const TArray<UObject*>& Within)
{
    // A content path without its leading slash (Game/Meshes/SM_A) is rooted the way every handler roots one
    // (McpRootedContentPath), so the object bound is the one the call wrote.
    if (Name.StartsWith(TEXT("/")) || (Name.Contains(TEXT("/")) && !Name.Contains(TEXT(" "))))
    {
        FString Path = McpRootedContentPath(Name);
        if (!FPaths::GetCleanFilename(Path).Contains(TEXT(".")))
        {
            Path += TEXT(".") + FPaths::GetCleanFilename(Path); // /Game/A/BP_A names /Game/A/BP_A.BP_A
        }
        UObject* Found = FPackageName::IsValidObjectPath(Path) ? StaticFindObject(UObject::StaticClass(), nullptr, *Path) : nullptr;
        if (Found || Name.StartsWith(TEXT("/"))) return Found;
    }
    if (UWorld* World = McpHandlerUtils::GetEditorWorld())
    {
        if (AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true))
        {
            return Actor;
        }
    }
    for (UObject* Owner : Within)
    {
        UObject* Found = nullptr;
        if (Owner)
        {
            ForEachObjectWithOuter(Owner, [&Found, &Name, Owner](UObject* Inner) {
                if (!Found && Inner->GetName().Equals(Name, ESearchCase::IgnoreCase) && !Inner->HasAnyFlags(RF_ClassDefaultObject) &&
                    !InsideTransient(Inner, Owner))
                {
                    Found = Inner;
                }
            }, MCP_GET_OBJECTS_NESTED);
        }
        if (Found)
        {
            return Found;
        }
    }
    return nullptr;
}

FString ObjectKeyOf(const FString& Var)
{
    // Objects are bound by a request or reply value (@in.name, @out.path); @touch, @frame and @save are the journal's.
    int32 Slash = INDEX_NONE;
    return (Var.StartsWith(TEXT("@in.")) || Var.StartsWith(TEXT("@out."))) && Var.FindChar(TEXT('/'), Slash) ? Var.Left(Slash) : FString();
}

FString ContractsDir()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("MCP") / TEXT("WriteContracts"));
}
} // namespace McpWriteContracts
