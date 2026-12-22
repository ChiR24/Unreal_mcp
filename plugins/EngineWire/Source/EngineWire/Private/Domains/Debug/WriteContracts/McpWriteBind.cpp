// Copyright (c) 2025 EngineWire Contributors
//
// A call's scopes and the objects its names bind (McpWriteContractsTypes.h). Daikon instruments each procedure entry
// and exit; here a capability is the procedure and each list of objects in its request (a widget tree's children, a
// batch's steps) a nested program point of its own, so a relation can hold per element ("each child's padding reads
// back on the widget that child names").

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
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
        // mcp-cap: bound (a trace binds at most MaxScopes element scopes of one call; no reply lists the scopes)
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
            // mcp-cap: bound (a trace binds at most MaxScopes element scopes of one call; no reply lists the scopes)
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

AActor* ActorNamed(UWorld* World, const FString& Name)
{
    if (!World || Name.IsEmpty())
    {
        return nullptr;
    }
    // The levels FindActorByNameInWorldForMcp looks in: every loaded level of an editor world, the active ones of a game.
    const EActorIteratorFlags Flags = World->WorldType == EWorldType::Editor ? EActorIteratorFlags::SkipPendingKill
                                                                            : EActorIteratorFlags::OnlyActiveLevels | EActorIteratorFlags::SkipPendingKill;
    for (TActorIterator<AActor> It(World, AActor::StaticClass(), Flags); It; ++It)
    {
        AActor* Actor = *It;
        if (!Actor || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
        {
            continue;
        }
        if (Actor->GetName().Equals(Name, ESearchCase::IgnoreCase) || Actor->GetPathName().Equals(Name, ESearchCase::IgnoreCase))
        {
            return Actor;
        }
#if WITH_EDITOR
        // A label names an actor only where someone gave it one. An actor never labelled reads its class's name as its
        // label (AActor::GetDefaultActorLabel: the ChaosDebugDrawActor every level spawns reads "Actor"), so a class name
        // or a choice that spells one (parentClass "Actor", kind "actor", a reply's actorClass) bound that actor and
        // its unrelated state was mined as the write's. The name and the path above still name it.
        const FString& Label = Actor->GetActorLabel();
        if (!Label.IsEmpty() && Label.Equals(Name, ESearchCase::IgnoreCase) && !Label.Equals(Actor->GetDefaultActorLabel(), ESearchCase::IgnoreCase))
        {
            return Actor;
        }
#endif
    }
    return nullptr;
}

TArray<UWorld*> NamingWorlds()
{
    // The world the request ran against, as the reply funnel names it (EngineWireSubsystemResponses.cpp): while Play In
    // Editor runs, the play world, and the handlers' own lookup (McpHandlerUtils::FindActorByName) finds the play
    // world's actor first too. Looked up in the editor world only, control_actor apply_force or set_owner during play
    // bound the editor's copy, whose state the call never changed, and had no true values before. The editor world
    // follows: an actor placed in the editor after play began is only there.
    TArray<UWorld*> Out;
    for (const FWorldContext* Context : McpHandlerUtils::GetEngineWorldContexts())
    {
        if (Context->WorldType == EWorldType::PIE && Context->World())
        {
            Out.Add(Context->World());
            break;
        }
    }
    if (UWorld* Editor = McpHandlerUtils::GetEditorWorld())
    {
        Out.AddUnique(Editor);
    }
    return Out;
}

UObject* ResolveNameIn(const FString& Name, const TArray<UObject*>& Within, const TArray<UWorld*>& Worlds)
{
    // A content path without its leading slash (Game/Meshes/SM_A) is rooted the way every handler roots one
    // (McpRootedContentPath), so the object bound is the one the call wrote. Request and reply strings are names here,
    // not only the paths the gate checked: an object the caller's paths do not reach binds nothing, as ActorNamed's.
    if (Name.StartsWith(TEXT("/")) || (Name.Contains(TEXT("/")) && !Name.Contains(TEXT(" "))))
    {
        FString Path = McpRootedContentPath(Name);
        if (!FPaths::GetCleanFilename(Path).Contains(TEXT(".")))
        {
            Path += TEXT(".") + FPaths::GetCleanFilename(Path); // /Game/A/BP_A names /Game/A/BP_A.BP_A
        }
        UObject* Found = FPackageName::IsValidObjectPath(Path) ? StaticFindObject(UObject::StaticClass(), nullptr, *Path) : nullptr;
        if (Found || Name.StartsWith(TEXT("/"))) return McpCapabilityPrincipal::ActiveRequestPermitsObject(Found) ? Found : nullptr;
    }
    for (UWorld* World : Worlds)
    {
        if (AActor* Actor = ActorNamed(World, Name))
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
                    !InsideTransient(Inner, Owner) && McpCapabilityPrincipal::ActiveRequestPermitsObject(Inner))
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

UObject* ResolveName(const FString& Name, const TArray<UObject*>& Within)
{
    return ResolveNameIn(Name, Within, NamingWorlds());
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
