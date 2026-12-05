// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class UDataTable;
class UScriptStruct;

// A Data Table read as plain rows (Foundation/Data): the game-specific tables the verifiers judge (quests, dialogue,
// trades) have no engine type, so each row's fields are read by name as text, a list of texts or a number, whatever
// the field's own type (FName, FString, FText, a Gameplay Tag or Tag Container, a soft or hard object reference, an
// enum, a number, a bool, or an array of any of these). A field the row struct does not have reads as absent.
namespace McpTableFields
{
struct FRow
{
    FName Name;
    const UScriptStruct* Struct = nullptr;
    const uint8* Data = nullptr;

    bool Has(const FString& Field) const;
    /** The field as one text (an array's elements joined by commas); empty when absent. */
    FString Text(const FString& Field) const;
    /** The field as a list: an array's elements, a tag container's tags, or a single value as one entry. */
    TArray<FString> List(const FString& Field) const;
    /** The field as a number (a bool as 0 or 1); unset when absent or not numeric. */
    TOptional<double> Number(const FString& Field) const;
};

/** Every row of Table, in its order. */
TArray<FRow> Rows(const UDataTable& Table);

/** A row as JSON: each field under its authored name (a number or bool as itself, an array as an array, a tag
 *  container as an array of tags, any other struct as an object, anything else as text), and "name" the row's name
 *  unless the row has a field of that name. */
TSharedPtr<FJsonObject> ToJson(const FRow& Row);

/** The JSON items to judge: the inline array Field of Payload, else the rows of the Data Table at Payload's dataTable.
 *  False with OutError (a dataTable that is not a Data Table, neither given) when there is nothing to read. */
bool ItemsFrom(const TSharedPtr<FJsonObject>& Payload, const FString& Field, TArray<TSharedPtr<FJsonObject>>& OutItems, FString& OutError,
               FString& OutCode);

/** Field of Object, its key matched without regard to case; null when absent. */
TSharedPtr<FJsonValue> Get(const TSharedPtr<FJsonObject>& Object, const FString& Field);
/** Get as a list of texts: an array's strings, or one string as one entry. */
TArray<FString> GetList(const TSharedPtr<FJsonObject>& Object, const FString& Field);
FString GetText(const TSharedPtr<FJsonObject>& Object, const FString& Field);

/** Value's text, as FRow::List reads it, appended to Out (a name, string, text or tag as itself; else exported). */
void AppendText(const FProperty* Property, const void* Value, TArray<FString>& Out);

/** The fields of Struct by name, for a reply that says which fields a table has. */
TArray<FString> FieldNames(const UScriptStruct& Struct);
} // namespace McpTableFields
