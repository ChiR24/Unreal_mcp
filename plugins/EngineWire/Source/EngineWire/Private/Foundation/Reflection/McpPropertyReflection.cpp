#include "Foundation/Reflection/McpPropertyReflection.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/Reflection/McpPropertyReflectionPrivate.h"

namespace McpPropertyReflection
{
// A JSON number holds every whole number below 2^53: a larger one is read as text, as a write takes it, not with other last digits.
template <typename T>
static TSharedPtr<FJsonValue> WholeNumber(T Value)
{
    const double Number = static_cast<double>(Value);
    return FMath::Abs(Number) < 9007199254740992.0 ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueNumber>(Number)) : MakeShared<FJsonValueString>(LexToString(Value));
}

TSharedPtr<FJsonValue> ExportPropertyToJsonValue(void* TargetContainer, FProperty* Property)
{
    if (!TargetContainer || !Property) return nullptr;

    if (FStrProperty* Str = CastField<FStrProperty>(Property))
    {
        return MakeShared<FJsonValueString>(Str->GetPropertyValue_InContainer(TargetContainer));
    }
    if (FNameProperty* NameProp = CastField<FNameProperty>(Property))
    {
        return MakeShared<FJsonValueString>(NameProp->GetPropertyValue_InContainer(TargetContainer).ToString());
    }
    if (FTextProperty* TextProp = CastField<FTextProperty>(Property))
    {
        return MakeShared<FJsonValueString>(Private::ExportTextToJsonString(TextProp->GetPropertyValue_InContainer(TargetContainer)));
    }
    if (FBoolProperty* BoolProp = CastField<FBoolProperty>(Property))
    {
        return MakeShared<FJsonValueBoolean>(BoolProp->GetPropertyValue_InContainer(TargetContainer));
    }
    if (FFloatProperty* FloatProp = CastField<FFloatProperty>(Property))
    {
        return MakeShared<FJsonValueNumber>(McpHandlerUtils::ReadableFloat(FloatProp->GetPropertyValue_InContainer(TargetContainer)));
    }
    if (FDoubleProperty* DoubleProp = CastField<FDoubleProperty>(Property))
    {
        return MakeShared<FJsonValueNumber>(DoubleProp->GetPropertyValue_InContainer(TargetContainer));
    }
    if (FIntProperty* IntProp = CastField<FIntProperty>(Property))
    {
        return MakeShared<FJsonValueNumber>(static_cast<double>(IntProp->GetPropertyValue_InContainer(TargetContainer)));
    }
    if (FInt64Property* Int64Prop = CastField<FInt64Property>(Property))
    {
        return WholeNumber<int64>(Int64Prop->GetPropertyValue_InContainer(TargetContainer));
    }
    // The other integer widths (int8, int16, uint16, uint32, uint64); a byte is read below, with its enum.
    if (FNumericProperty* Numeric = CastField<FNumericProperty>(Property); Numeric && Numeric->IsInteger() && !Numeric->IsEnum() && !Property->IsA<FByteProperty>())
    {
        const void* Value = Numeric->ContainerPtrToValuePtr<void>(TargetContainer);
        return Property->IsA<FUInt64Property>() ? WholeNumber<uint64>(Numeric->GetUnsignedIntPropertyValue(Value)) : WholeNumber<int64>(Numeric->GetSignedIntPropertyValue(Value));
    }

    if (FByteProperty* ByteProp = CastField<FByteProperty>(Property))
    {
        const uint8 ByteVal = ByteProp->GetPropertyValue_InContainer(TargetContainer);
        if (UEnum* Enum = ByteProp->Enum)
        {
            const FString EnumName = Enum->GetNameStringByValue(ByteVal);
            if (!EnumName.IsEmpty()) return MakeShared<FJsonValueString>(EnumName);
        }
        return MakeShared<FJsonValueNumber>(static_cast<double>(ByteVal));
    }

    if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
    {
        if (UEnum* Enum = EnumProp->GetEnum())
        {
            void* ValuePtr = EnumProp->ContainerPtrToValuePtr<void>(TargetContainer);
            if (FNumericProperty* UnderlyingProp = EnumProp->GetUnderlyingProperty())
            {
                const int64 EnumVal = UnderlyingProp->GetSignedIntPropertyValue(ValuePtr);
                const FString EnumName = Enum->GetNameStringByValue(EnumVal);
                if (!EnumName.IsEmpty())
                {
                    return MakeShared<FJsonValueString>(EnumName);
                }
                return MakeShared<FJsonValueNumber>(static_cast<double>(EnumVal));
            }
        }
        return MakeShared<FJsonValueNumber>(0.0);
    }

    // Also FSoftClassProperty, which derives from FSoftObjectProperty.
    if (FSoftObjectProperty* SoftObjectProp = CastField<FSoftObjectProperty>(Property))
    {
        const FSoftObjectPtr* SoftObject = static_cast<const FSoftObjectPtr*>(SoftObjectProp->ContainerPtrToValuePtr<void>(TargetContainer));
        if (SoftObject && !SoftObject->IsNull())
        {
            return MakeShared<FJsonValueString>(SoftObject->ToSoftObjectPath().ToString());
        }
        return MakeShared<FJsonValueNull>();
    }
    // The base also reads weak and lazy pointers (a skeletal mesh's LeaderPoseComponent), which came back as an
    // unsupported type; soft ones were answered above with their path, unloaded.
    if (FObjectPropertyBase* ObjectProp = CastField<FObjectPropertyBase>(Property))
    {
        UObject* Object = ObjectProp->GetObjectPropertyValue_InContainer(TargetContainer);
        if (Object)
        {
            return MakeShared<FJsonValueString>(Object->GetPathName());
        }
        return MakeShared<FJsonValueNull>();
    }

    if (FStructProperty* StructProp = CastField<FStructProperty>(Property))
    {
        const FString TypeName = StructProp->Struct ? StructProp->Struct->GetName() : FString();
        if (TypeName.Equals(TEXT("Vector"), ESearchCase::IgnoreCase))
        {
            return MakeShared<FJsonValueArray>(McpHandlerUtils::VectorToJsonArray(*StructProp->ContainerPtrToValuePtr<FVector>(TargetContainer)));
        }
        if (TypeName.Equals(TEXT("Rotator"), ESearchCase::IgnoreCase))
        {
            return MakeShared<FJsonValueArray>(McpHandlerUtils::RotatorToJsonArray(*StructProp->ContainerPtrToValuePtr<FRotator>(TargetContainer)));
        }

        if (const TSharedPtr<FJsonObject> Fields = Private::ExportStructFields(StructProp->Struct, StructProp->ContainerPtrToValuePtr<void>(TargetContainer)))
        {
            return MakeShared<FJsonValueObject>(Fields);
        }
        // The value as its own defaults writes every field: with no defaults the export compares each field
        // to zero and leaves zeros out, so a damping set to 0 (struct default 1) read as never set.
        FString Exported;
        const void* StructValue = StructProp->ContainerPtrToValuePtr<void>(TargetContainer);
        StructProp->Struct->ExportText(Exported, StructValue, StructValue, nullptr, 0, nullptr, true);
        return MakeShared<FJsonValueString>(Exported);
    }

    if (FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
    {
        return MakeShared<FJsonValueArray>(ExportArrayToJson(TargetContainer, ArrayProp));
    }
    if (FMapProperty* MapProp = CastField<FMapProperty>(Property))
    {
        return Private::ExportMapToJsonValue(TargetContainer, MapProp);
    }
    if (FSetProperty* SetProp = CastField<FSetProperty>(Property))
    {
        return Private::ExportSetToJsonValue(TargetContainer, SetProp);
    }

    return nullptr;
}

TSharedPtr<FJsonValue> ExportPropertyToJsonValueOrText(void* TargetContainer, FProperty* Property)
{
    TSharedPtr<FJsonValue> Json = ExportPropertyToJsonValue(TargetContainer, Property);
    if (!Json.IsValid() && TargetContainer && Property)
    {
        FString Text;
        const void* Value = Property->ContainerPtrToValuePtr<void>(TargetContainer);
        MCP_PROPERTY_EXPORT_TEXT(Property, Text, Value, Value, nullptr, PPF_None);
        Json = MakeShared<FJsonValueString>(Text);
    }
    return Json;
}

// Runtime state a reader wants (a pontoon's LocalForce, CenterLocation, WaterHeight ...) is not what a caller wrote:
// four written pontoons echoed 4 KB of it. Reads keep the full export.
TSharedPtr<FJsonValue> ExportWrittenValueToJson(void* TargetContainer, FProperty* Property)
{
    FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property);
    FStructProperty* StructProp = CastField<FStructProperty>(ArrayProp ? ArrayProp->Inner : Property);
    if (!TargetContainer || !StructProp || !StructProp->Struct) return ExportPropertyToJsonValue(TargetContainer, Property);
    if (!ArrayProp)
    {
        const TSharedPtr<FJsonObject> Fields = Private::ExportStructFields(StructProp->Struct, StructProp->ContainerPtrToValuePtr<void>(TargetContainer), true);
        return Fields.IsValid() ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(Fields)) : ExportPropertyToJsonValue(TargetContainer, Property);
    }
    TArray<TSharedPtr<FJsonValue>> Out;
    FScriptArrayHelper Helper(ArrayProp, ArrayProp->ContainerPtrToValuePtr<void>(TargetContainer));
    for (int32 Index = 0; Index < Helper.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Fields = Private::ExportStructFields(StructProp->Struct, Helper.GetRawPtr(Index), true);
        Out.Add(Fields.IsValid() ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(Fields)) : Private::ExportElementToJsonValue(ArrayProp->Inner, Helper.GetRawPtr(Index)));
    }
    return MakeShared<FJsonValueArray>(Out);
}
}
