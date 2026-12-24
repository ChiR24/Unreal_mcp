#include "Foundation/Reflection/McpPropertyReflectionPrivate.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"

namespace McpPropertyReflection
{
FString GetPropertyTypeName(FProperty* Property)
{
    if (!Property) return TEXT("Unknown");
    if (Property->IsA<FStrProperty>()) return TEXT("String");
    if (Property->IsA<FNameProperty>()) return TEXT("Name");
    if (Property->IsA<FBoolProperty>()) return TEXT("Bool");
    if (Property->IsA<FFloatProperty>()) return TEXT("Float");
    if (Property->IsA<FDoubleProperty>()) return TEXT("Double");
    if (Property->IsA<FIntProperty>()) return TEXT("Int");
    if (Property->IsA<FInt64Property>()) return TEXT("Int64");
    if (FByteProperty* ByteProp = CastField<FByteProperty>(Property))
    {
        return ByteProp->Enum ? FString::Printf(TEXT("Enum(%s)"), *ByteProp->Enum->GetName()) : TEXT("Byte");
    }
    if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
    {
        return EnumProp->GetEnum() ? FString::Printf(TEXT("Enum(%s)"), *EnumProp->GetEnum()->GetName()) : TEXT("Enum");
    }
    if (Property->IsA<FObjectProperty>()) return TEXT("Object");
    // The soft class property derives from the soft object one, so it is asked first: asked second it was never reached.
    if (Property->IsA<FSoftClassProperty>()) return TEXT("SoftClass");
    if (Property->IsA<FSoftObjectProperty>()) return TEXT("SoftObject");
    if (FStructProperty* StructProp = CastField<FStructProperty>(Property))
    {
        return StructProp->Struct ? FString::Printf(TEXT("Struct(%s)"), *StructProp->Struct->GetName()) : TEXT("Struct");
    }
    if (Property->IsA<FArrayProperty>()) return TEXT("Array");
    if (Property->IsA<FMapProperty>()) return TEXT("Map");
    if (Property->IsA<FSetProperty>()) return TEXT("Set");
    if (Property->IsA<FTextProperty>()) return TEXT("Text");
    return Property->GetClass()->GetName();
}

FString GetPropertyValueAsString(UObject* Object, FProperty* Property)
{
    if (!Object || !Property) return FString();

    // The value as its own defaults: with none, a struct drops every field that is zero (BuoyancyDamp2 = 0
    // read as never set).
    FString Result;
    const void* Value = Property->ContainerPtrToValuePtr<void>(Object);
    MCP_PROPERTY_EXPORT_TEXT(Property, Result, Value, Value, nullptr, PPF_None);
    return Result;
}

bool ApplyJsonValueToProperty(void* TargetContainer, FProperty* Property, const TSharedPtr<FJsonValue>& ValueField, FString& OutError)
{
    // A struct's JSON can set object references nested in it, which the engine's converter looks up by name; a
    // failed write keeps the fields set before the one that failed, so its references are held too, and those fields put back.
    const FMcpStructBefore Before(TargetContainer, Property);
    const McpPropRefGuard::FGuard Refs(TargetContainer, Property);
    const bool bWritten = ApplyJsonValueUnheld(TargetContainer, Property, ValueField, OutError);
    return Before.Settle(Refs.Held(OutError) && bWritten);
}

bool ApplyJsonValueToAnyProperty(void* TargetContainer, FProperty* Property, const TSharedPtr<FJsonValue>& ValueField, FString& OutError)
{
    return ::ApplyJsonValueToProperty(TargetContainer, Property, ValueField, OutError);
}
}
