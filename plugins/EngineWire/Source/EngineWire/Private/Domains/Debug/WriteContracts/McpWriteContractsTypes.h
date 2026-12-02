// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/WeakObjectPtr.h"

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

/** A request or reply as variables: scalars by path, a list of scalars item by item and its size (path#). A list of
 *  objects gives only its size: each element is a scope of its own. */
void FlattenJson(const TSharedPtr<FJsonObject>& Object, const FString& Prefix, FFlat& Out, int32 MaxValues = 400);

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

/** The object Name means: an asset or object path, else an actor of the editor world by label or name, else (in an
 *  element scope) a subobject named Name inside one of Within. */
UObject* ResolveName(const FString& Name, const TArray<UObject*>& Within);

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
/** The rule @frame/unnamed# is counted by, stored on each trace line: a line from an older rule (which counted the
 *  assets inside a named folder as unnamed) keeps only a count of 0 when mined. */
constexpr int32 FrameRule = 2;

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
