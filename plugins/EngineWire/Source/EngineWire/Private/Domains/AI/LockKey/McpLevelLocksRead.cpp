// Copyright (c) 2025 EngineWire Contributors
//
// verify_lock_and_key's level (McpLevelLocks.h): the locks, keys and goals named in the call or tagged on actors.

#include "Domains/AI/LockKey/McpLevelLocks.h"

#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "GameFramework/Actor.h"

namespace McpLevelLocks
{
namespace
{
const TCHAR* const LockTag = TEXT("mcp.lock:");
const TCHAR* const KeyTag = TEXT("mcp.key:");
const TCHAR* const GoalTag = TEXT("mcp.goal");

// The actor Name names, or null with OutError.
const AActor* Named(UWorld* World, const FString& Name, const TCHAR* Field, FString& OutError)
{
    const AActor* Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, false);
    if (!Actor)
    {
        OutError = FString::Printf(TEXT("%s '%s' names no actor in the level."), Field, *Name);
    }
    return Actor;
}

// Each object entry of Field: false with OutError for an entry that is no object or names no actor or no key type.
bool ReadEntries(UWorld* World, const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field,
                 TFunctionRef<void(const AActor*, const FString&, const TSharedPtr<FJsonObject>&)> Add, FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    if (!Payload->TryGetArrayField(Field, Entries))
    {
        return true;
    }
    for (const TSharedPtr<FJsonValue>& Value : *Entries)
    {
        const TSharedPtr<FJsonObject>* Entry = nullptr;
        if (!Value.IsValid() || !Value->TryGetObject(Entry))
        {
            OutError = FString::Printf(TEXT("Each %s entry is an object: { actor, key }."), Field);
            return false;
        }
        const FString Name = GetJsonStringField(*Entry, TEXT("actor"));
        const FString Key = GetJsonStringField(*Entry, TEXT("key"));
        const AActor* Actor = Named(World, Name, Field, OutError);
        if (!Actor)
        {
            return false;
        }
        if (Key.IsEmpty())
        {
            OutError = FString::Printf(TEXT("%s entry '%s' gives no key (the key type, such as red)."), Field, *Name);
            return false;
        }
        Add(Actor, Key, *Entry);
    }
    return true;
}

bool Known(const TArray<FLockSpec>& Locks, const AActor* Actor)
{
    return Locks.ContainsByPredicate([Actor](const FLockSpec& Lock) { return Lock.Actor == Actor; });
}
} // namespace

bool ReadSpec(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& OutError)
{
    const bool bRead =
        ReadEntries(World, Payload, TEXT("locks"), [&Out](const AActor* Actor, const FString& Key, const TSharedPtr<FJsonObject>& Entry)
        { Out.Locks.Add({Actor, Actor->GetActorLabel(), Key, GetJsonBoolField(Entry, TEXT("consumesKey"), false)}); }, OutError) &&
        ReadEntries(World, Payload, TEXT("keys"), [&Out](const AActor* Actor, const FString& Key, const TSharedPtr<FJsonObject>&)
        { Out.Keys.Add({Actor, Actor->GetActorLabel(), Key}); }, OutError);
    if (!bRead)
    {
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Goals = nullptr;
    if (Payload->TryGetArrayField(TEXT("goals"), Goals))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Goals)
        {
            const AActor* Actor = Named(World, Value.IsValid() ? Value->AsString() : FString(), TEXT("goals"), OutError);
            if (!Actor)
            {
                return false;
            }
            Out.Goals.Add({Actor, Actor->GetActorLabel()});
        }
    }
    // Tags stand in for a kind the request leaves out: a request that names its locks, keys or goals is about those
    // alone, so tagged actors of another layout in the same level (each built dungeon tags its own) stay out of it.
    const bool bTagLocks = !Payload->HasField(TEXT("locks"));
    const bool bTagKeys = !Payload->HasField(TEXT("keys"));
    const bool bTagGoals = !Payload->HasField(TEXT("goals"));
    for (TActorIterator<AActor> It(World); It && (bTagLocks || bTagKeys || bTagGoals); ++It)
    {
        const AActor* Actor = *It;
        for (const FName& TagName : Actor->Tags)
        {
            const FString Tag = TagName.ToString();
            TArray<FString> Parts;
            if (bTagLocks && Tag.StartsWith(LockTag, ESearchCase::IgnoreCase) && !Known(Out.Locks, Actor))
            {
                Tag.Mid(FCString::Strlen(LockTag)).ParseIntoArray(Parts, TEXT(":"));
                const bool bConsumes = Parts.Num() > 1 && Parts[1].Equals(TEXT("consumes"), ESearchCase::IgnoreCase);
                if (Parts.Num() > 0)
                {
                    Out.Locks.Add({Actor, Actor->GetActorLabel(), Parts[0], bConsumes});
                }
            }
            else if (bTagKeys && Tag.StartsWith(KeyTag, ESearchCase::IgnoreCase) &&
                     !Out.Keys.ContainsByPredicate([Actor](const FKeySpec& Key) { return Key.Actor == Actor; }))
            {
                const FString Key = Tag.Mid(FCString::Strlen(KeyTag));
                if (!Key.IsEmpty())
                {
                    Out.Keys.Add({Actor, Actor->GetActorLabel(), Key});
                }
            }
            else if (bTagGoals && Tag.Equals(GoalTag, ESearchCase::IgnoreCase) &&
                     !Out.Goals.ContainsByPredicate([Actor](const FGoalSpec& Goal) { return Goal.Actor == Actor; }))
            {
                Out.Goals.Add({Actor, Actor->GetActorLabel()});
            }
        }
    }
    if (Out.Goals.Num() == 0)
    {
        OutError = TEXT("Give goals (actors the player must reach), or tag them mcp.goal.");
        return false;
    }
    // Where each stands, read here so the check that follows reads the level only by queries.
    const auto Place = [](auto& Entry) {
        Entry.Location = Entry.Actor->GetActorLocation();
        McpReachDetail::FeetOf(*Entry.Actor, Entry.Bottom, Entry.Top);
    };
    for (FLockSpec& Lock : Out.Locks) Place(Lock);
    for (FKeySpec& Key : Out.Keys) Place(Key);
    for (FGoalSpec& Goal : Out.Goals) Place(Goal);
    return true;
}
} // namespace McpLevelLocks
