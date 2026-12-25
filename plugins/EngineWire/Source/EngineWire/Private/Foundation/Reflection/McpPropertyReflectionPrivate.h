#pragma once

#include "Foundation/Reflection/McpPropertyReflection.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Internationalization/Text.h"
#include "Runtime/Launch/Resources/Version.h"
#if __has_include("UObject/StrProperty.h")
#include "UObject/StrProperty.h"
#endif
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace McpPropertyReflection
{
namespace Private
{
FString ExportTextToJsonString(const FText& TextValue);
FText ImportTextFromJsonString(const FString& TextValue);
// One container element as JSON; export text for a type ExportPropertyToJsonValue has no form for.
TSharedPtr<FJsonValue> ExportElementToJsonValue(FProperty* Inner, void* ElemPtr);
TSharedPtr<FJsonValue> ExportMapToJsonValue(void* TargetContainer, FMapProperty* MapProp);
TSharedPtr<FJsonValue> ExportSetToJsonValue(void* TargetContainer, FSetProperty* SetProp);
/** Data's fields as JSON by their authored names (bEditable: those the Details panel edits); null for a vector or a rotator, which are
 *  read as lists, for a struct with a text of its own, and for one with no field to show. */
TSharedPtr<FJsonObject> ExportStructFields(const UScriptStruct* Struct, void* Data, bool bEditable = false);
/** Value as the fields of a Struct: an object as it is, the list of a vector, a rotator or a colour ([r, g, b] or [r, g, b, a]) by
 *  its names; null for anything else. */
TSharedPtr<FJsonObject> StructFields(const TSharedPtr<FJsonValue>& Value, const UScriptStruct* Struct);
/** Sent as FJsonObjectConverter takes it: a vector or a rotator in it that is a list, as a read gives one, by its names, and an
 *  empty reference as None. */
TSharedRef<FJsonObject> StructJsonForEngine(const TSharedPtr<FJsonObject>& Sent, const UScriptStruct* Struct);
bool TryImportNormalizedColor(const TSharedPtr<FJsonObject>& Object, FColor& OutColor);
}
// ApplyJsonValueToProperty's write itself (McpPropertyReflectionImport.cpp); that function holds what it references.
bool ApplyJsonValueUnheld(void* TargetContainer, FProperty* Property, const TSharedPtr<FJsonValue>& ValueField, FString& OutError);
}
