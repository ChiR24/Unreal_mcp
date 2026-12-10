// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Property/McpPropActorRefs.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

namespace McpPropertyTarget
{
namespace
{
bool HoldsActors(const FProperty* Property)
{
    const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property);
    return Object && !Property->IsA<FSoftObjectProperty>() && !Property->IsA<FClassProperty>() && Object->PropertyClass &&
           Object->PropertyClass->IsChildOf(AActor::StaticClass());
}

TSharedPtr<FJsonValue> ToPath(UWorld* World, const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid() || Value->Type != EJson::String)
    {
        return Value;
    }
    const FString Name = Value->AsString().TrimStartAndEnd();
    if (Name.IsEmpty() || Name.Equals(TEXT("None"), ESearchCase::IgnoreCase) || Name.Contains(TEXT("/")))
    {
        return Value;
    }
    // Only an actor the caller may see answers: one in a level outside a path-restricted caller's prefixes is no actor
    // to it, so the name stays as given and is refused as a name no actor has. Resolved there, its full path reached
    // the caller in the refusal of the write.
    const AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
    return Actor ? MakeShared<FJsonValueString>(Actor->GetPathName()) : Value;
}
}

TSharedPtr<FJsonValue> ActorNamesToPaths(UObject* Root, FProperty* Property, const TSharedPtr<FJsonValue>& Value)
{
    UWorld* World = Root ? Root->GetWorld() : nullptr;
    if (!World || !Value.IsValid())
    {
        return Value;
    }
    if (HoldsActors(Property))
    {
        return ToPath(World, Value);
    }
    const FArrayProperty* Array = CastField<FArrayProperty>(Property);
    if (!Array || !HoldsActors(Array->Inner) || Value->Type != EJson::Array)
    {
        return Value;
    }
    TArray<TSharedPtr<FJsonValue>> Items;
    for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
    {
        Items.Add(ToPath(World, Item));
    }
    return MakeShared<FJsonValueArray>(Items);
}
}
