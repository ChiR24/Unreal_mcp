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
// Softly too: a camera's ActorToTrack given a name was written as None, and the write said success.
bool HoldsActors(const FProperty* Property)
{
    const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property);
    return Object && Object->PropertyClass && Object->PropertyClass->IsChildOf(AActor::StaticClass());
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

TSharedPtr<FJsonValue> Named(UWorld* World, const FProperty* Property, const TSharedPtr<FJsonValue>& Value)
{
    const FArrayProperty* Array = CastField<FArrayProperty>(Property);
    const FStructProperty* Struct = CastField<FStructProperty>(Property);
    if (HoldsActors(Property))
    {
        return ToPath(World, Value);
    }
    if (Array && Value.IsValid() && Value->Type == EJson::Array)
    {
        TArray<TSharedPtr<FJsonValue>> Items;
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            Items.Add(Named(World, Array->Inner, Item));
        }
        return MakeShared<FJsonValueArray>(Items);
    }
    if (Struct && Struct->Struct && Value.IsValid() && Value->Type == EJson::Object)
    {
        const TSharedRef<FJsonObject> Fields = MakeShared<FJsonObject>();
        for (const auto& Field : Value->AsObject()->Values)
        {
            const FString Name(*Field.Key);
            Fields->SetField(Name, Named(World, FindFProperty<FProperty>(Struct->Struct, FName(*Name)), Field.Value));
        }
        return MakeShared<FJsonValueObject>(Fields);
    }
    return Value;
}
}

TSharedPtr<FJsonValue> ActorNamesToPaths(const UObject* Root, const FProperty* Property, const TSharedPtr<FJsonValue>& Value)
{
    UWorld* World = Root ? Root->GetWorld() : nullptr;
    return World ? Named(World, Property, Value) : Value;
}
}
