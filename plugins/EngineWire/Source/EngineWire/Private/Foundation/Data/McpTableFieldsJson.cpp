// Copyright (c) 2025 EngineWire Contributors
//
// McpTableFields (McpTableFields.h): rows as JSON, and the items a verifier reads, inline or from a Data Table.

#include "Foundation/Data/McpTableFields.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/DataTable.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "GameplayTagContainer.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace McpTableFields
{
namespace
{
TSharedPtr<FJsonObject> StructToJson(const UStruct* Struct, const void* Data);

TSharedPtr<FJsonValue> ValueToJson(const FProperty* Property, const void* Value)
{
    if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
    {
        return MakeShared<FJsonValueBoolean>(Bool->GetPropertyValue(Value));
    }
    const FNumericProperty* Numeric = CastField<FNumericProperty>(Property);
    if (Numeric && !Numeric->IsEnum())
    {
        return MakeShared<FJsonValueNumber>(Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Value) : double(Numeric->GetSignedIntPropertyValue(Value)));
    }
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
    {
        TArray<TSharedPtr<FJsonValue>> Items;
        FScriptArrayHelper Helper(Array, Value);
        for (int32 Index = 0; Index < Helper.Num(); ++Index)
        {
            Items.Add(ValueToJson(Array->Inner, Helper.GetRawPtr(Index)));
        }
        return MakeShared<FJsonValueArray>(Items);
    }
    if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
    {
        if (Struct->Struct == FGameplayTagContainer::StaticStruct())
        {
            TArray<TSharedPtr<FJsonValue>> Tags;
            for (const FGameplayTag& Tag : *static_cast<const FGameplayTagContainer*>(Value))
            {
                Tags.Add(MakeShared<FJsonValueString>(Tag.ToString()));
            }
            return MakeShared<FJsonValueArray>(Tags);
        }
        if (Struct->Struct != FGameplayTag::StaticStruct())
        {
            return MakeShared<FJsonValueObject>(StructToJson(Struct->Struct, Value));
        }
    }
    TArray<FString> Texts;
    AppendText(Property, Value, Texts);
    return MakeShared<FJsonValueString>(FString::Join(Texts, TEXT(",")));
}

TSharedPtr<FJsonObject> StructToJson(const UStruct* Struct, const void* Data)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        Out->SetField(It->GetAuthoredName(), ValueToJson(*It, It->ContainerPtrToValuePtr<void>(Data)));
    }
    return Out;
}
} // namespace

TSharedPtr<FJsonObject> ToJson(const FRow& Row)
{
    TSharedPtr<FJsonObject> Out = StructToJson(Row.Struct, Row.Data);
    if (!Get(Out, TEXT("name")).IsValid())
    {
        Out->SetStringField(TEXT("name"), Row.Name.ToString());
    }
    return Out;
}

bool ItemsFrom(const TSharedPtr<FJsonObject>& Payload, const FString& Field, TArray<TSharedPtr<FJsonObject>>& OutItems, FString& OutError,
               FString& OutCode)
{
    const TArray<TSharedPtr<FJsonValue>>* Inline = nullptr;
    if (Payload.IsValid() && Payload->TryGetArrayField(Field, Inline) && Inline)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Inline)
        {
            const TSharedPtr<FJsonObject>* Object = nullptr;
            if (Value.IsValid() && Value->TryGetObject(Object) && Object)
            {
                OutItems.Add(*Object);
            }
        }
        return true;
    }
    FString Path;
    if (!Payload.IsValid() || !Payload->TryGetStringField(TEXT("dataTable"), Path) || Path.IsEmpty())
    {
        OutError = FString::Printf(TEXT("Give %s (the items inline) or dataTable (a Data Table whose rows are the items)."), *Field);
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    FString Resolved;
    const UDataTable* Table = McpLoadCanonicalAsset<UDataTable>(Path, Resolved);
    if (!Table || !Table->GetRowStruct())
    {
        OutError = FString::Printf(TEXT("%s is not a Data Table."), *Path);
        OutCode = TEXT("ASSET_NOT_FOUND");
        return false;
    }
    for (const FRow& Row : Rows(*Table))
    {
        OutItems.Add(ToJson(Row));
    }
    return true;
}

TSharedPtr<FJsonValue> Get(const TSharedPtr<FJsonObject>& Object, const FString& Field)
{
    if (!Object.IsValid())
    {
        return nullptr;
    }
    for (const auto& Pair : Object->Values)
    {
        if (FString(Pair.Key).Equals(Field, ESearchCase::IgnoreCase))
        {
            return Pair.Value;
        }
    }
    return nullptr;
}

TArray<FString> GetList(const TSharedPtr<FJsonObject>& Object, const FString& Field)
{
    TArray<FString> Out;
    const TSharedPtr<FJsonValue> Value = Get(Object, Field);
    const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
    FString One;
    if (Value.IsValid() && Value->TryGetArray(Array) && Array)
    {
        for (const TSharedPtr<FJsonValue>& Item : *Array)
        {
            FString Text;
            if (Item.IsValid() && Item->TryGetString(Text) && !Text.IsEmpty())
            {
                Out.Add(Text);
            }
        }
    }
    else if (Value.IsValid() && Value->TryGetString(One) && !One.IsEmpty())
    {
        One.ParseIntoArray(Out, TEXT(","), true);
        for (FString& Item : Out)
        {
            Item.TrimStartAndEndInline();
        }
    }
    return Out;
}

FString GetText(const TSharedPtr<FJsonObject>& Object, const FString& Field)
{
    const TSharedPtr<FJsonValue> Value = Get(Object, Field);
    FString Text;
    return Value.IsValid() && Value->TryGetString(Text) ? Text : FString();
}

} // namespace McpTableFields
