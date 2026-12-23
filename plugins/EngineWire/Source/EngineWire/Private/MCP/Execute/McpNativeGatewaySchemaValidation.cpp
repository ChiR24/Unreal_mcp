#include "MCP/Execute/McpNativeGatewaySchemaValidation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
// McpNativeGatewaySchemaValidation.cpp — see header for the fail-closed contract.

#include "MCP/Execute/McpNativeGatewaySchemaKeywords.h"


namespace
{

bool ValidateObjectBody(
	const TSharedPtr<FJsonObject>& Object, const TSharedPtr<FJsonObject>& Schema,
	const FString& Pointer, FMcpSchemaViolationDetail& OutViolation);
}

const TCHAR* McpSchemaViolationCode(EMcpSchemaViolation Reason)
{
	switch (Reason)
	{
	case EMcpSchemaViolation::MissingRequired: return TEXT("MISSING_REQUIRED_PARAMETER");
	case EMcpSchemaViolation::RequiredOneOf: return TEXT("MISSING_REQUIRED_ONEOF");
	case EMcpSchemaViolation::Undeclared: return TEXT("UNDECLARED_PARAMETER");
	case EMcpSchemaViolation::Type: return TEXT("INVALID_PARAMETER_TYPE");
	case EMcpSchemaViolation::Enum: return TEXT("INVALID_PARAMETER_VALUE");
	case EMcpSchemaViolation::Range: return TEXT("OUT_OF_RANGE");
	case EMcpSchemaViolation::UnsupportedKeyword: return TEXT("UNSUPPORTED_SCHEMA_KEYWORD");
	default: return TEXT("VALIDATION_ERROR");
	}
}
bool McpSchemaDeclaresProperty(const TSharedPtr<FJsonObject>& Schema, const TCHAR* PropertyName)
{
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	return Schema.IsValid() && Schema->TryGetObjectField(TEXT("properties"), Properties) &&
		Properties && (*Properties)->HasField(PropertyName);
}

bool McpValidateAgainstCanonicalSchema(
	const TSharedPtr<FJsonValue>& Value, const TSharedPtr<FJsonObject>& Schema,
	FMcpSchemaViolationDetail& OutViolation)
{
	if (!Schema.IsValid() || !Value.IsValid())
	{
		OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::Type, McpSchemaKeywords::PointerOrRoot(OutViolation.Pointer),
			TEXT("value or schema is missing"));
		return false;
	}

	const FString Pointer = OutViolation.Pointer;
	for (const auto& Keyword : Schema->Values)
	{
		if (!McpSchemaKeywords::IsSupportedKeyword(FString(*Keyword.Key)))
		{
			OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::UnsupportedKeyword, McpSchemaKeywords::PointerOrRoot(Pointer),
				FString::Printf(TEXT("Schema keyword '%s' at %s is not implemented by the canonical validator"),
					*Keyword.Key, *McpSchemaKeywords::PointerOrRoot(Pointer)));
			return false;
		}
	}

	const TArray<FString> Types = McpSchemaKeywords::DeclaredTypes(Schema);
	if (Types.Num() > 0)
	{
		bool bMatched = false;
		for (const FString& Declared : Types)
		{
			if (McpSchemaKeywords::ValueMatchesType(Value, Declared))
			{
				bMatched = true;
				break;
			}
		}
		if (!bMatched)
		{
			OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::Type, McpSchemaKeywords::PointerOrRoot(Pointer),
				FString::Printf(TEXT("%s must be of type %s%s"), *McpSchemaKeywords::PointerOrRoot(Pointer), *FString::Join(Types, TEXT(" | ")),
					// {x, y, z} is taken for [x, y, z], but only whole (McpNativeGatewayVectorCoercion.cpp): {x} alone read as the wrong form.
					Value->Type == EJson::Object && Schema->HasField(TEXT("maxItems")) ? TEXT(" (or an object with every part of it, such as {x, y, z})") : TEXT("")));
			return false;
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Allowed = nullptr;
	if (Schema->TryGetArrayField(TEXT("enum"), Allowed) && Allowed)
	{
		bool bAllowed = false;
		for (const TSharedPtr<FJsonValue>& Candidate : *Allowed)
		{
			if (McpSchemaKeywords::JsonValuesEqual(Candidate, Value))
			{
				bAllowed = true;
				break;
			}
		}
		if (!bAllowed)
		{
				const FString AllowedText = McpSchemaKeywords::DescribeAllowedValues(*Allowed, 12);
				OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::Enum, McpSchemaKeywords::PointerOrRoot(Pointer),
				FString::Printf(TEXT("%s is not an allowed value (received '%s'; allowed: %s)"), *McpSchemaKeywords::PointerOrRoot(Pointer),
					*McpHandlerUtils::JsonValueToString(Value), *AllowedText));
			return false;
		}
	}

	if (!McpSchemaKeywords::CheckBounds(Value, Schema, McpSchemaKeywords::PointerOrRoot(Pointer), OutViolation))
	{
		return false;
	}

	if (Value->Type == EJson::Object)
	{
		return ValidateObjectBody(Value->AsObject(), Schema, Pointer, OutViolation);
	}

	if (Value->Type == EJson::Array)
	{
		const TSharedPtr<FJsonObject>* ItemSchema = nullptr;
		if (Schema->TryGetObjectField(TEXT("items"), ItemSchema) && ItemSchema)
		{
			const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				FMcpSchemaViolationDetail ItemViolation;
				ItemViolation.Pointer = McpSchemaKeywords::JoinPointer(Pointer, FString::FromInt(Index));
				if (!McpValidateAgainstCanonicalSchema(Items[Index], *ItemSchema, ItemViolation))
				{
					OutViolation = ItemViolation;
					return false;
				}
			}
		}
	}

	OutViolation = FMcpSchemaViolationDetail();
	return true;
}

namespace
{
bool ValidateObjectBody(
	const TSharedPtr<FJsonObject>& Object, const TSharedPtr<FJsonObject>& Schema,
	const FString& Pointer, FMcpSchemaViolationDetail& OutViolation)
{
	// A reflection boundary is an intentionally open object: its interior
	// is arbitrary Unreal property data, so interior keys are not whitelisted.
	bool bReflectionBoundary = false;
	if (Schema->TryGetBoolField(TEXT("x-unreal-reflection-boundary"), bReflectionBoundary) &&
		bReflectionBoundary)
	{
		OutViolation = FMcpSchemaViolationDetail();
		return true;
	}

	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const bool bHasProperties =
		Schema->TryGetObjectField(TEXT("properties"), Properties) && Properties;

	// A key the action does not take, sent beside a missing one, is usually that field misnamed (path for savePath,
	// assetPath for meshPath): the refusal named only the missing field, and the stray key looked accepted.
	TArray<FString> Stray;
	bool bOpen = true;
	if (bHasProperties && Schema->TryGetBoolField(TEXT("additionalProperties"), bOpen) && !bOpen)
	{
		for (const auto& Entry : Object->Values) { if (!(*Properties)->HasField(FString(*Entry.Key))) Stray.Add(FString(*Entry.Key)); }
	}
	const FString StrayNote = Stray.Num() == 0 ? FString() : FString::Printf(TEXT("; sent %s, which this action does not take"), *FString::Join(Stray, TEXT(", ")));

	const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
	if (Schema->TryGetArrayField(TEXT("required"), Required) && Required)
	{
		TArray<FString> Missing;
		for (const TSharedPtr<FJsonValue>& RequiredValue : *Required)
		{
			FString Name;
			if (RequiredValue.IsValid() && McpHandlerUtils::TryGetJsonValueString(RequiredValue, Name) &&
				!Object->HasField(Name))
			{
				Missing.Add(Name);
			}
		}
		// Refusing on the first missing field alone turned a two-field call into
		// one round trip per field. Name the whole set so a single reply is
		// enough to build a valid request.
		if (Missing.Num() > 0)
		{
			const FString Message = Missing.Num() == 1
				? McpSchemaKeywords::DescribeMissingParameter(Missing[0], bHasProperties ? *Properties : nullptr)
				: FString::Printf(TEXT("Missing required parameters: %s"), *FString::Join(Missing, TEXT(", ")));
			OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::MissingRequired,
				McpSchemaKeywords::JoinPointer(Pointer, Missing[0]), Message + StrayNote);
			return false;
		}
	}

	if (!McpSchemaKeywords::CheckRequiredOneOf(Object, Schema, Pointer, OutViolation))
	{
		OutViolation.Message += StrayNote;
		return false;
	}

	bool bAdditionalProperties = true;
	const bool bClosed =
		Schema->TryGetBoolField(TEXT("additionalProperties"), bAdditionalProperties) &&
		!bAdditionalProperties;
	if (bClosed && bHasProperties)
	{
		for (const auto& Entry : Object->Values)
		{
			if (!(*Properties)->HasField(FString(*Entry.Key)))
			{
				OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::Undeclared,
					McpSchemaKeywords::JoinPointer(Pointer, FString(*Entry.Key)),
					McpSchemaKeywords::DescribeUndeclaredParameter(FString(*Entry.Key), *Properties));
				return false;
			}
		}
	}

	if (bHasProperties)
	{
		for (const auto& Entry : Object->Values)
		{
			const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
			if (!(*Properties)->TryGetObjectField(FString(*Entry.Key), PropertySchema) || !PropertySchema)
			{
				continue;
			}
			FMcpSchemaViolationDetail PropertyViolation;
			PropertyViolation.Pointer = McpSchemaKeywords::JoinPointer(Pointer, FString(*Entry.Key));
			if (!McpValidateAgainstCanonicalSchema(Entry.Value, *PropertySchema, PropertyViolation))
			{
				OutViolation = PropertyViolation;
				return false;
			}
		}
	}

	OutViolation = FMcpSchemaViolationDetail();
	return true;
}
}

bool McpValidateObjectAgainstCanonicalSchema(
	const TSharedPtr<FJsonObject>& Object, const TSharedPtr<FJsonObject>& Schema,
	FMcpSchemaViolationDetail& OutViolation)
{
	OutViolation = FMcpSchemaViolationDetail();
	if (!Object.IsValid() || !Schema.IsValid())
	{
		OutViolation = McpSchemaKeywords::MakeViolation(EMcpSchemaViolation::Type, TEXT("/"),
			TEXT("arguments could not be validated"));
		return false;
	}
	return McpValidateAgainstCanonicalSchema(MakeShared<FJsonValueObject>(Object), Schema, OutViolation);
}

TSharedPtr<FJsonObject> McpApplyCanonicalSchemaDefaults(
	const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Schema)
{
	TSharedPtr<FJsonObject> WithDefaults = MakeShared<FJsonObject>();
	if (Params.IsValid())
	{
		WithDefaults->Values = Params->Values;
	}
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!Schema.IsValid() || !Schema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
	{
		return WithDefaults;
	}
	for (const auto& Property : (*Properties)->Values)
	{
		if (WithDefaults->HasField(FString(*Property.Key)) || !Property.Value.IsValid() ||
			Property.Value->Type != EJson::Object)
		{
			continue;
		}
		const TSharedPtr<FJsonObject>& PropertySchema = Property.Value->AsObject();
		const TSharedPtr<FJsonValue> Default = PropertySchema->TryGetField(TEXT("default"));
		if (Default.IsValid())
		{
			WithDefaults->SetField(FString(*Property.Key), Default);
		}
	}
	return WithDefaults;
}
