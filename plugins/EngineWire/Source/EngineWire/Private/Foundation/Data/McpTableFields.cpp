// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Data/McpTableFields.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace McpTableFields
{
namespace
{
const FProperty* Find(const UScriptStruct* Struct, const FString& Field)
{
    if (!Struct)
    {
        return nullptr;
    }
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        // A Blueprint struct's fields carry a suffix (Name_12_ABCD...): match the authored name before it.
        const FString Authored = It->GetAuthoredName();
        if (Authored.Equals(Field, ESearchCase::IgnoreCase) || It->GetName().Equals(Field, ESearchCase::IgnoreCase))
        {
            return *It;
        }
    }
    return nullptr;
}

} // namespace

void AppendText(const FProperty* Property, const void* Value, TArray<FString>& Out)
{
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
    {
        FScriptArrayHelper Helper(Array, Value);
        for (int32 Index = 0; Index < Helper.Num(); ++Index)
        {
            AppendText(Array->Inner, Helper.GetRawPtr(Index), Out);
        }
        return;
    }
    if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
    {
        if (Struct->Struct == FGameplayTag::StaticStruct())
        {
            const FGameplayTag& Tag = *static_cast<const FGameplayTag*>(Value);
            if (Tag.IsValid())
            {
                Out.Add(Tag.ToString());
            }
            return;
        }
        if (Struct->Struct == FGameplayTagContainer::StaticStruct())
        {
            for (const FGameplayTag& Tag : *static_cast<const FGameplayTagContainer*>(Value))
            {
                Out.Add(Tag.ToString());
            }
            return;
        }
    }
    if (const FNameProperty* Name = CastField<FNameProperty>(Property))
    {
        const FName Text = Name->GetPropertyValue(Value);
        if (!Text.IsNone())
        {
            Out.Add(Text.ToString());
        }
        return;
    }
    if (const FStrProperty* Str = CastField<FStrProperty>(Property))
    {
        if (!Str->GetPropertyValue(Value).IsEmpty())
        {
            Out.Add(Str->GetPropertyValue(Value));
        }
        return;
    }
    if (const FTextProperty* Text = CastField<FTextProperty>(Property))
    {
        if (!Text->GetPropertyValue(Value).IsEmpty())
        {
            Out.Add(Text->GetPropertyValue(Value).ToString());
        }
        return;
    }
    FString Exported;
    MCP_PROPERTY_EXPORT_TEXT(Property, Exported, Value, nullptr, nullptr, PPF_None);
    if (!Exported.IsEmpty() && Exported != TEXT("None"))
    {
        Out.Add(Exported);
    }
}
bool FRow::Has(const FString& Field) const
{
    return Find(Struct, Field) != nullptr;
}

TArray<FString> FRow::List(const FString& Field) const
{
    TArray<FString> Out;
    if (const FProperty* Property = Find(Struct, Field))
    {
        AppendText(Property, Property->ContainerPtrToValuePtr<void>(Data), Out);
    }
    return Out;
}

FString FRow::Text(const FString& Field) const
{
    return FString::Join(List(Field), TEXT(","));
}

TOptional<double> FRow::Number(const FString& Field) const
{
    const FProperty* Property = Find(Struct, Field);
    if (!Property)
    {
        return TOptional<double>();
    }
    const void* Value = Property->ContainerPtrToValuePtr<void>(Data);
    if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
    {
        return TOptional<double>(Bool->GetPropertyValue(Value) ? 1.0 : 0.0);
    }
    if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
    {
        return TOptional<double>(Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Value) : double(Numeric->GetSignedIntPropertyValue(Value)));
    }
    const FString Text = FRow::Text(Field);
    return Text.IsNumeric() ? TOptional<double>(FCString::Atod(*Text)) : TOptional<double>();
}

TArray<FRow> Rows(const UDataTable& Table)
{
    TArray<FRow> Out;
    for (const TPair<FName, uint8*>& Pair : Table.GetRowMap())
    {
        Out.Add({Pair.Key, Table.GetRowStruct(), Pair.Value});
    }
    return Out;
}

TArray<FString> FieldNames(const UScriptStruct& Struct)
{
    TArray<FString> Out;
    for (TFieldIterator<FProperty> It(&Struct); It; ++It)
    {
        Out.Add(It->GetAuthoredName());
    }
    return Out;
}
} // namespace McpTableFields
