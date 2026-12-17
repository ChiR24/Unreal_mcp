// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UWorld;

namespace McpChangeJournal
{
struct FRequestTouch;
}

// The pieces the observer, the miner and the checker share (McpWriteContracts.h says what they are for).
namespace McpWriteContracts
{
/** Variable name -> value (number, bool, string or null), the way Daikon names a program point's variables. */
using FFlat = TMap<FString, TSharedPtr<FJsonValue>>;

/** Reflected state of one object, its properties by path (Slot.Padding.Left, StaticMaterials[0].MaterialInterface,
 *  StaticMaterials# for a size), structs field by field and the subobjects it owns (an actor's components, a widget
 *  Blueprint's tree) under the property that holds them, and a Blueprint's class defaults under CDO. At most MaxValues
 *  values. bPersistentOnly leaves out transient properties: what a save keeps, for a read across a restart. */
void FlattenObject(UObject* Object, FFlat& Out, int32 MaxValues = 2500, bool bPersistentOnly = false);

/** How many nodes of the Blueprint's graphs can never run (an exec input no wire reaches): the root scope's
 *  @<key>/@unreached# for each Blueprint it names (McpWriteTouches.cpp). */
int32 UnreachedNodes(const class UBlueprint& Blueprint);

/** A request or reply as variables: scalars by path, a list of scalars item by item and its size (path#). A list of
 *  objects gives only its size: each element is a scope of its own. */
void FlattenJson(const TSharedPtr<FJsonObject>& Object, const FString& Prefix, FFlat& Out, int32 MaxValues = 400);

// The flat values as one JSON object, a field per name, as a trace or a snapshot keeps them on disk: a value under a
// name that names a credential at any depth (in.eos.clientSecret), beside a name that does ({propertyName, value}) or
// in a text that reads as one is masked (McpSecretMask.h), since masking replies never reaches these files.
TSharedRef<FJsonObject> FlatToObject(const FFlat& Flat);
// The console settings a project, ini, command line or the console set (as @env/<name>), and how many were read.
void ReadEnvironment(FFlat& Vars);

/** One object a request or reply names: Key is the variable that names it (in.assetPath, out.actorName, or an
 *  element's name inside the objects the call named). */
struct FBound
{
    FString Key;
    FString Value; // the name as sent
    TWeakObjectPtr<UObject> Object;
    FString Path;
    bool bExisted = false;
    FFlat Pre; // read before the handler while traces are on
};

/** One scope of a call: the request itself ("") or one element of a list of objects in it (in.tree.children[]),
 *  with the request fields there and the objects they name. */
struct FScope
{
    FString Path;
    TSharedPtr<FJsonObject> Element;
    FFlat In;
    TArray<FBound> Bound;
};

/** The scopes of Payload, each element path with its indices dropped and a repeated key collapsed
 *  (tree.children[].children[] is tree.children[]); at most MaxScopes. */
void CollectScopes(const TSharedPtr<FJsonObject>& Payload, TArray<FScope>& Out, int32 MaxScopes = 64);

/** The object Name means: an asset or object path, else an actor of the world the request ran against by name, path
 *  or a label someone gave it (NamingWorlds, ActorNamed), else (in an element scope) a subobject named Name inside one
 *  of Within. */
UObject* ResolveName(const FString& Name, const TArray<UObject*>& Within);
/** ResolveName over the given worlds, first match wins. */
UObject* ResolveNameIn(const FString& Name, const TArray<UObject*>& Within, const TArray<UWorld*>& Worlds);
/** The worlds a name is looked for in, in order: the Play In Editor world while one runs, then the editor world. */
TArray<UWorld*> NamingWorlds();
/** The actor of World whose name or path is Name, or whose label is Name where the label is not its class's default
 *  (an actor never labelled reads its class name, so a class name or a choice spelling one names no actor). */
AActor* ActorNamed(UWorld* World, const FString& Name);

/** Whether Name could name an object at all (not a number, a bool word, a short code or a sentence). */
bool CouldName(const FString& Name);

/** One object of a scope as read after the call (Post, whole) and, when it existed then, before it (Pre). */
struct FObjectRead
{
    FString Key;
    TWeakObjectPtr<UObject> Object;
    FFlat Post;
    FFlat Pre;
    TWeakObjectPtr<UClass> PreClass;
};

/** One scope of a call as observed: its own variables (in.*, out.* at the root, derived @touch/@frame/@save counts,
 *  @<key>/@exists) and the objects read there. */
struct FScopeRead
{
    FString Path;
    FFlat Vars;
    TArray<FObjectRead> Objects;
};

/** The variables of Scope with its objects' state under @<key>/<var> and @<key>/pre/<var>: what a contract reads. */
void SampleOf(const FScopeRead& Scope, FFlat& OutVars);

/** Appends the observation of one call to Saved/MCP/WriteContracts/Traces/<capability>.jsonl, each object stored as
 *  the values that differ from its class's default object (written once to classes.jsonl). */
void WriteTrace(const FString& Capability, const TArray<FScopeRead>& Scopes);

/** The root scope's derived variables from what the request touched (McpWriteTouches.cpp): @touch/added#,
 *  addedAssets#, modified#, deleted#, saved#, @frame/unnamed# and, when it saved anything, @save/unsaved#. */
/** The rule @frame/unnamed# is counted by, stored on each trace line. Each rule names more than the one before (2: a
 *  named folder names the assets inside it; 3: an actor's row is in its level's package even where the world is named
 *  apart from it, /Temp/Untitled_2.Untitled:PersistentLevel.X), so an older line's 0 holds under it and only that is
 *  kept when mined. */
constexpr int32 FrameRule = 3;
/** The rule the root scope's names were bound by: 2 looks for a name no asset or actor answers to inside the ones that
 *  do (an older line's @exists false is unknown under it); 3 binds an actor by a label only where it is not its class's
 *  default (ActorNamed) and looks in the play world first (NamingWorlds): an older line's object bound by its class's
 *  name, or an editor actor read beside one of the play world, is not what this rule binds and is set aside. */
constexpr int32 BindRule = 3;
/** The rule inlined objects are named by: 1 records each one's path at <prefix>.@id. A line without it cannot tell one
 *  object read under two names from two alike objects. */
constexpr int32 IdRule = 1;

void AddTouchCounts(const TArray<McpChangeJournal::FRequestTouch>& Touches, const TSharedPtr<FJsonObject>& Payload,
                    const TSharedPtr<FJsonObject>& Reply, FScopeRead& Root);

/** Two values the same (exact: numbers, bools, strings, null). */
bool SameValue(const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B);

/** Object key of a variable (@in.assetPath/Slot.Padding.Left -> @in.assetPath), empty for a request, reply or
 *  derived variable. */
FString ObjectKeyOf(const FString& Var);

/** Saved/MCP/WriteContracts. */
FString ContractsDir();
} // namespace McpWriteContracts
