// Copyright (c) 2025 EngineWire Contributors
//
// Objects and JSON read as variables (McpWriteContractsTypes.h). Every reflected property counts, transient ones too:
// a Blueprint's compile Status is transient and is what a write that broke the graph leaves behind. Delegates and field
// paths are left out (no value to compare), and so is any value past the budget. A GUID reads as assigned or not. An
// object that contains the one being read (a slot's panel) is named, not read.

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "UObject/EnumProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace McpWriteContracts
{
namespace
{
constexpr int32 MaxItems = 16;
constexpr int32 MaxStructDepth = 4;
constexpr int32 MaxObjectDepth = 5;

struct FWalk
{
    FFlat& Out;
    int32 Left;
    const UObject* Root = nullptr;
    bool bPersistentOnly = false;
    TSet<const UObject*> Visited;
    const UObject* Current = nullptr; // the object whose properties are being read

    void Put(const FString& Name, TSharedPtr<FJsonValue> Value)
    {
        if (Left > 0)
        {
            --Left;
            Out.Add(Name, MoveTemp(Value));
        }
    }
};

void WalkObject(FWalk& Walk, UObject* Object, const FString& Prefix, int32 Depth);

TSharedPtr<FJsonValue> Number(double Value)
{
    return FMath::IsFinite(Value) ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNumber>(Value))
                                  : StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueString>(LexToString(Value)));
}

TSharedPtr<FJsonValue> Text(const FString& Value)
{
    return MakeShared<FJsonValueString>(Value);
}

// A saved view reads a list past MaxItems, a set and a map by their whole content too: an edit inside one that keeps its
// count (a map entry's value) must not read unchanged.
void PutContent(FWalk& Walk, const FProperty* Property, const void* Value, const FString& Name)
{
    FString Exported;
    MCP_PROPERTY_EXPORT_TEXT(Property, Exported, Value, nullptr, nullptr, PPF_None);
    Walk.Put(Name + TEXT("@content"), Text(FString::Printf(TEXT("%08x"), FCrc::StrCrc32(*Exported))));
}

void WalkValue(FWalk& Walk, FProperty* Property, const void* Value, const FString& Name, int32 StructDepth, int32 ObjectDepth)
{
    if (Walk.Left <= 0)
    {
        return;
    }
    if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
    {
        Walk.Put(Name, MakeShared<FJsonValueBoolean>(Bool->GetPropertyValue(Value)));
    }
    else if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
    {
        const int64 Raw = EnumProp->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value);
        Walk.Put(Name, Text(EnumProp->GetEnum() ? EnumProp->GetEnum()->GetNameStringByValue(Raw) : LexToString(Raw)));
    }
    else if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
    {
        const UEnum* Enum = Numeric->GetIntPropertyEnum();
        if (Enum)
        {
            Walk.Put(Name, Text(Enum->GetNameStringByValue(Numeric->GetSignedIntPropertyValue(Value))));
        }
        else if (Numeric->IsFloatingPoint())
        {
            Walk.Put(Name, Number(Numeric->GetFloatingPointPropertyValue(Value)));
        }
        else
        {
            Walk.Put(Name, Number(static_cast<double>(Numeric->GetSignedIntPropertyValue(Value))));
        }
    }
    else if (const FStrProperty* Str = CastField<FStrProperty>(Property))
    {
        Walk.Put(Name, Text(Str->GetPropertyValue(Value)));
    }
    else if (const FNameProperty* NameProp = CastField<FNameProperty>(Property))
    {
        Walk.Put(Name, Text(NameProp->GetPropertyValue(Value).ToString()));
    }
    else if (const FTextProperty* TextProp = CastField<FTextProperty>(Property))
    {
        Walk.Put(Name, Text(TextProp->GetPropertyValue(Value).ToString()));
    }
    else if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Property))
    {
        const FString Path = Soft->GetPropertyValue(Value).ToSoftObjectPath().ToString();
        Walk.Put(Name, Path.IsEmpty() ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : Text(Path));
    }
    else if (const FObjectPropertyBase* ObjectProp = CastField<FObjectPropertyBase>(Property))
    {
        UObject* Target = ObjectProp->GetObjectPropertyValue(Value);
        if (!Target)
        {
            Walk.Put(Name, MakeShared<FJsonValueNull>());
        }
        // A subobject it owns, or one an instanced property holds (a widget's slot, outered to the panel): its state is
        // the owner's.
        // What contains the object being read is not its state (a slot's Parent is the panel that holds the slot, and
        // the panel's other slots with it: a widget's read was nine tenths its parent and siblings).
        else if (Walk.Root && Target != Walk.Root && ObjectDepth < MaxObjectDepth && !Walk.Visited.Contains(Target) &&
                 !(Walk.Current && Walk.Current->IsIn(Target)) &&
                 (Target->IsIn(Walk.Root) || (Property->HasAnyPropertyFlags(CPF_InstancedReference) && Target->GetOutermost() == Walk.Root->GetOutermost())))
        {
            WalkObject(Walk, Target, Name + TEXT("."), ObjectDepth + 1);
        }
        else
        {
            Walk.Put(Name, Text(Target->GetPathName()));
        }
    }
    else if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
    {
        if (StructProp->Struct == TBaseStructure<FGuid>::Get())
        {
            // A GUID names its object, a fresh one per object or per session: whether one is assigned is state, its
            // digits are not (a new light's LightGuid read one number in one session and another in the next).
            Walk.Put(Name + TEXT(".@valid"), MakeShared<FJsonValueBoolean>(static_cast<const FGuid*>(Value)->IsValid()));
            return;
        }
        if (StructDepth >= MaxStructDepth)
        {
            return;
        }
        for (TFieldIterator<FProperty> It(StructProp->Struct); It && Walk.Left > 0; ++It)
        {
            if (Walk.bPersistentOnly && It->HasAnyPropertyFlags(CPF_Transient))
            {
                continue;
            }
            for (int32 Index = 0; Index < It->ArrayDim && Index < MaxItems; ++Index)
            {
                const FString Field = It->ArrayDim > 1 ? FString::Printf(TEXT("%s.%s[%d]"), *Name, *It->GetName(), Index) : Name + TEXT(".") + It->GetName();
                WalkValue(Walk, *It, It->ContainerPtrToValuePtr<void>(Value, Index), Field, StructDepth + 1, ObjectDepth);
            }
        }
    }
    else if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
    {
        FScriptArrayHelper Items(ArrayProp, Value);
        Walk.Put(Name + TEXT("#"), Number(Items.Num()));
        if (Walk.bPersistentOnly && Items.Num() > MaxItems) PutContent(Walk, Property, Value, Name);
        for (int32 Index = 0; Index < Items.Num() && Index < MaxItems; ++Index)
        {
            WalkValue(Walk, ArrayProp->Inner, Items.GetRawPtr(Index), FString::Printf(TEXT("%s[%d]"), *Name, Index), StructDepth, ObjectDepth);
        }
    }
    else if (Property->IsA<FSetProperty>() || Property->IsA<FMapProperty>())
    {
        const FSetProperty* SetProp = CastField<FSetProperty>(Property);
        Walk.Put(Name + TEXT("#"), Number(SetProp ? FScriptSetHelper(SetProp, Value).Num() : FScriptMapHelper(CastField<FMapProperty>(Property), Value).Num()));
        if (Walk.bPersistentOnly) PutContent(Walk, Property, Value, Name);
    }
}

void WalkObject(FWalk& Walk, UObject* Object, const FString& Prefix, int32 Depth)
{
    TGuardValue<const UObject*> Reading(Walk.Current, Object);
    Walk.Visited.Add(Object);
    Walk.Put(Prefix + TEXT("@class"), Text(Object->GetClass()->GetName()));
    if (!Prefix.IsEmpty())
    {
        // Which object an inlined prefix is: the miner tells one object read under two names from two alike objects.
        Walk.Put(Prefix + TEXT("@id"), Text(Object->GetPathName()));
    }
    // The object's own values first, every class of it, then what it holds (structs, lists, other objects): read in
    // declaration order, a light's struct and list settings spent the budget before its base class's Mobility was read.
    for (const bool bHeld : {false, true})
    {
        for (TFieldIterator<FProperty> It(Object->GetClass()); It && Walk.Left > 0; ++It)
        {
            if (It->IsA<FDelegateProperty>() || It->IsA<FMulticastDelegateProperty>() || (Walk.bPersistentOnly && It->HasAnyPropertyFlags(CPF_Transient)))
            {
                continue;
            }
            const bool bHolds = It->IsA<FStructProperty>() || It->IsA<FArrayProperty>() || It->IsA<FSetProperty>() || It->IsA<FMapProperty>() ||
                                (It->IsA<FObjectPropertyBase>() && !It->IsA<FSoftObjectProperty>());
            if (bHolds != bHeld)
            {
                continue;
            }
            for (int32 Index = 0; Index < It->ArrayDim && Index < MaxItems; ++Index)
            {
                const FString Name = It->ArrayDim > 1 ? FString::Printf(TEXT("%s%s[%d]"), *Prefix, *It->GetName(), Index) : Prefix + It->GetName();
                WalkValue(Walk, *It, It->ContainerPtrToValuePtr<void>(Object, Index), Name, 0, Depth);
            }
        }
    }
    // Components no property holds (added in the editor or by a tool) are the actor's state too.
    if (AActor* Actor = Cast<AActor>(Object))
    {
        TArray<UActorComponent*> Components;
        Actor->GetComponents(Components);
        for (UActorComponent* Component : Components)
        {
            if (Component && !Walk.Visited.Contains(Component) && Depth < MaxObjectDepth)
            {
                WalkObject(Walk, Component, FString::Printf(TEXT("%sComponents[%s]."), *Prefix, *Component->GetName()), Depth + 1);
            }
        }
    }
}
} // namespace

void FlattenObject(UObject* Object, FFlat& Out, int32 MaxValues, bool bPersistentOnly)
{
    if (!Object)
    {
        return;
    }
    FWalk Walk{Out, MaxValues, Object};
    Walk.bPersistentOnly = bPersistentOnly;
    WalkObject(Walk, Object, FString(), 0);
    // A Blueprint's defaults live on its class's default object, outside the asset object itself. What persists of them
    // is the Blueprint: the class and its defaults are compiled from it again on load, so a saved view leaves them out.
    const UBlueprint* Blueprint = Cast<UBlueprint>(Object);
    UObject* Defaults = Blueprint && Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject(false) : nullptr;
    if (Defaults && Walk.Left > 0 && !bPersistentOnly)
    {
        Walk.Root = Defaults;
        WalkObject(Walk, Defaults, TEXT("CDO."), 1);
    }
}

void FlattenJson(const TSharedPtr<FJsonObject>& Object, const FString& Prefix, FFlat& Out, int32 MaxValues)
{
    if (!Object.IsValid())
    {
        return;
    }
    for (const auto& Pair : Object->Values)
    {
        if (Out.Num() >= MaxValues || !Pair.Value.IsValid())
        {
            break;
        }
        const FString Name = Prefix + FString(*Pair.Key);
        switch (Pair.Value->Type)
        {
        case EJson::Object:
            if (Prefix.Len() < 200)
            {
                FlattenJson(Pair.Value->AsObject(), Name + TEXT("."), Out, MaxValues);
            }
            break;
        case EJson::Array:
        {
            const TArray<TSharedPtr<FJsonValue>>& Items = Pair.Value->AsArray();
            Out.Add(Name + TEXT("#"), MakeShared<FJsonValueNumber>(Items.Num()));
            for (int32 Index = 0; Index < Items.Num() && Index < MaxItems; ++Index)
            {
                if (Items[Index].IsValid() && Items[Index]->Type != EJson::Object && Items[Index]->Type != EJson::Array)
                {
                    Out.Add(FString::Printf(TEXT("%s[%d]"), *Name, Index), Items[Index]);
                }
            }
            break;
        }
        case EJson::None:
            break;
        default:
            Out.Add(Name, Pair.Value);
        }
    }
}
} // namespace McpWriteContracts
