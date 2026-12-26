#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
// McpNativeGatewayExecuteValidationTests.cpp — in-editor run of the suite
//
// The cases are built from the canonical records, one set per capability.
//
// Rule -> outcome matrix:
//   valid                      -> accepted
//   undeclared-param           -> UNDECLARED_PARAMETER
//   missing-required           -> MISSING_REQUIRED_PARAMETER
//   wrong-type                 -> INVALID_PARAMETER_TYPE
//   enum                       -> INVALID_PARAMETER_VALUE
//   range                      -> OUT_OF_RANGE
//   unsupported-option         -> UNSUPPORTED_OPTION
//   gateway-control-in-params  -> UNSUPPORTED_OPTION
//   unsupported-keyword        -> UNSUPPORTED_SCHEMA_KEYWORD

#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Execute/McpNativeGatewayExecuteRequest.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewaySchemaValidation.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/McpNativeGatewayExecuteValidationSampleValues.h"

namespace McpNativeGatewayExecuteSuite
{
TSharedPtr<FJsonObject> PropertiesOf(const TSharedPtr<FJsonObject>& Schema)
{
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (Schema.IsValid() && Schema->TryGetObjectField(TEXT("properties"), Properties) && Properties)
	{
		return *Properties;
	}
	return nullptr;
}

TArray<FString> RequiredOf(const TSharedPtr<FJsonObject>& Schema)
{
	TArray<FString> Names;
	const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
	if (Schema.IsValid() && Schema->TryGetArrayField(TEXT("required"), Required) && Required)
	{
		for (const TSharedPtr<FJsonValue>& Entry : *Required)
		{
			FString Name;
			if (Entry.IsValid() && McpHandlerUtils::TryGetJsonValueString(Entry, Name) && Name != TEXT("action"))
			{
				Names.Add(Name);
			}
		}
	}
	return Names;
}


TSharedPtr<FJsonObject> MinimalValidParams(const TSharedPtr<FJsonObject>& InputSchema)
{
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> Properties = PropertiesOf(InputSchema);

	TArray<FString> Names = RequiredOf(InputSchema);

	// `required` alone does not describe a minimal valid request. 22 records
	// declare an empty `required` plus a `requiredOneOf` group -- add_notify, for
	// instance, takes either notifyClass or notifyName -- so building only from
	// `required` produced {} and the validator rejected it. That read as a
	// schema/validator disagreement when the two in fact agreed: the sample was
	// the thing that was wrong. One member per group is what "minimal" means.
	const TArray<TSharedPtr<FJsonValue>>* OneOf = nullptr;
	if (InputSchema.IsValid() &&
		InputSchema->TryGetArrayField(TEXT("requiredOneOf"), OneOf) && OneOf)
	{
		for (const TSharedPtr<FJsonValue>& Entry : *OneOf)
		{
			FString Name;
			if (Entry.IsValid() && McpHandlerUtils::TryGetJsonValueString(Entry, Name) && !Name.IsEmpty())
			{
				Names.AddUnique(Name);
				break;
			}
		}
	}

	for (const FString& Name : Names)
	{
		const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
		if (Properties.IsValid())
		{
			Properties->TryGetObjectField(Name, PropertySchema);
		}
		Params->SetField(Name, SampleValue(PropertySchema ? *PropertySchema : nullptr));
	}
	return Params;
}

FString ValidateAndReportCode(
	const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Schema)
{
	FMcpSchemaViolationDetail Violation;
	if (McpValidateObjectAgainstCanonicalSchema(Params, Schema, Violation))
	{
		return FString();
	}
	return McpSchemaViolationCode(Violation.Reason);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeGatewayExecuteSuiteTest,
	"EngineWire.NativeGateway.ExecuteValidationSuite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeGatewayExecuteSuiteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpNativeGatewayExecuteSuite;

	const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
	TestTrue(TEXT("canonical record index loaded"), Index.IsLoaded());
	if (!Index.IsLoaded())
	{
		AddError(FString::Printf(TEXT("index load error: %s"), *Index.GetLoadError()));
		return false;
	}

	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	TestEqual(TEXT("every canonical record is resolvable"), Index.Num(), Store.GetRecords().Num());

	int32 ValidAccepted = 0;
	int32 UndeclaredRejected = 0;
	int32 MissingRequiredRejected = 0;

	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		const TSharedPtr<FJsonObject> Schema = Record.InputSchema;
		TSharedPtr<FJsonObject> Valid = MinimalValidParams(Schema);
		if (McpSchemaDeclaresProperty(Schema, TEXT("action")))
		{
			Valid->SetStringField(TEXT("action"), Index.GetLegacyActionForCapability(Record.Id));
		}

		const FString ValidCode = ValidateAndReportCode(
			McpApplyCanonicalSchemaDefaults(Valid, Schema), Schema);
		if (!ValidCode.IsEmpty())
		{
			AddError(FString::Printf(
				TEXT("%s: minimal valid request rejected with %s"), *Record.Id, *ValidCode));
			continue;
		}
		++ValidAccepted;

		TSharedPtr<FJsonObject> Undeclared = MakeShared<FJsonObject>();
		Undeclared->Values = Valid->Values;
		Undeclared->SetBoolField(TEXT("mcpUndeclaredParameter"), true);
		if (ValidateAndReportCode(Undeclared, Schema) == TEXT("UNDECLARED_PARAMETER"))
		{
			++UndeclaredRejected;
		}
		else
		{
			AddError(FString::Printf(TEXT("%s: undeclared parameter was not rejected"), *Record.Id));
		}

		const TSharedPtr<FJsonObject> Properties = PropertiesOf(Schema);
		for (const FString& Key : RequiredOf(Schema))
		{
			const TSharedPtr<FJsonObject>* DroppedSchema = nullptr;
			if (Properties.IsValid() && Properties->TryGetObjectField(Key, DroppedSchema) && (*DroppedSchema)->HasField(TEXT("default")))
			{
				continue; // left out, it is filled in
			}
			TSharedPtr<FJsonObject> Missing = MakeShared<FJsonObject>();
			Missing->Values = Valid->Values;
			Missing->RemoveField(Key);
			if (ValidateAndReportCode(Missing, Schema) == TEXT("MISSING_REQUIRED_PARAMETER"))
			{
				++MissingRequiredRejected;
			}
			else
			{
				AddError(FString::Printf(TEXT("%s: missing required '%s' was not rejected"), *Record.Id, *Key));
			}
		}
	}

	TestEqual(TEXT("every capability accepted its minimal valid request"),
		ValidAccepted, Store.GetRecords().Num());
	TestEqual(TEXT("every capability rejected an undeclared parameter"),
		UndeclaredRejected, Store.GetRecords().Num());
	TestTrue(TEXT("missing-required cases were exercised"), MissingRequiredRejected > 0);

	// The parameters wrapped in a second params object are named for what they are, not as one more unknown name.
	const TSharedPtr<FJsonObject> WrapSchema = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> WrapProperties = MakeShared<FJsonObject>();
	WrapProperties->SetObjectField(TEXT("assetPath"), MakeShared<FJsonObject>());
	WrapSchema->SetStringField(TEXT("type"), TEXT("object"));
	WrapSchema->SetObjectField(TEXT("properties"), WrapProperties);
	WrapSchema->SetBoolField(TEXT("additionalProperties"), false);
	const TSharedPtr<FJsonObject> Wrapped = MakeShared<FJsonObject>();
	Wrapped->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
	FMcpSchemaViolationDetail WrapViolation;
	TestFalse(TEXT("params inside params is refused"),
		McpValidateObjectAgainstCanonicalSchema(Wrapped, WrapSchema, WrapViolation));
	TestTrue(TEXT("params inside params says to move its keys up"), WrapViolation.Message.Contains(TEXT("one level up")));
	// A value past its limit is told both as they were written, not as 1000.000000.
	const TSharedPtr<FJsonObject> WrapLimit = MakeShared<FJsonObject>(), WrapOver = MakeShared<FJsonObject>();
	WrapLimit->SetNumberField(TEXT("maximum"), 1000.0);
	WrapProperties->SetObjectField(TEXT("maxSteps"), WrapLimit);
	WrapOver->SetNumberField(TEXT("maxSteps"), 5000.0);
	McpValidateObjectAgainstCanonicalSchema(WrapOver, WrapSchema, WrapViolation);
	TestTrue(TEXT("a value past its limit is told both: ") + WrapViolation.Message, WrapViolation.Message.Contains(TEXT("<= 1000, and is 5000")));
	// The refusal's next call is that call with the keys moved up; a key that would replace one beside it is left alone.
	const TSharedPtr<FJsonObject> WrapInner = MakeShared<FJsonObject>();
	WrapInner->SetStringField(TEXT("assetPath"), TEXT("/Game/A"));
	const TSharedPtr<FJsonObject> WrapSent = MakeShared<FJsonObject>();
	WrapSent->SetStringField(TEXT("lookup"), TEXT("exists"));
	WrapSent->SetObjectField(TEXT("params"), WrapInner);
	FMcpCapabilityRecord WrapRecord;
	WrapRecord.InputSchema = WrapSchema;
	const auto WrapNext = [&WrapRecord, &WrapSent]()
	{
		return GatewaySchemaViolationGuidance(TEXT("manage_asset"), TEXT("query_asset"), TEXT("/params"), WrapRecord, WrapSent)->GetObjectField(TEXT("nextCall"));
	};
	const TSharedPtr<FJsonObject> WrapMoved = WrapNext()->HasField(TEXT("params")) ? WrapNext()->GetObjectField(TEXT("params")) : MakeShared<FJsonObject>();
	TestTrue(TEXT("the next call runs the params unwrapped"), WrapNext()->GetStringField(TEXT("operation")) == TEXT("execute") &&
		WrapMoved->GetStringField(TEXT("assetPath")) == TEXT("/Game/A") && WrapMoved->GetStringField(TEXT("lookup")) == TEXT("exists") && !WrapMoved->HasField(TEXT("params")));
	WrapInner->SetStringField(TEXT("lookup"), TEXT("other"));
	TestEqual(TEXT("a moved key that would replace one keeps the describe"), WrapNext()->GetStringField(TEXT("operation")), FString(TEXT("describe")));
	// A refusal of a family's member names that member's parameters, not the ones its siblings read.
	WrapRecord.DispatchBySelector = TEXT("lookup");
	WrapRecord.DispatchByActions.Add(TEXT("exists"), TEXT("asset_exists"));
	WrapRecord.DispatchByActions.Add(TEXT("size"), TEXT("asset_size"));
	WrapRecord.DispatchByDeclaredBy.Add(TEXT("assetPath"), TArray<FString>{TEXT("size")});
	const auto WrapAllowed = [&WrapRecord](const TCHAR* Action)
	{
		return GatewaySchemaViolationGuidance(TEXT("manage_asset"), Action, TEXT("/assetPat"), WrapRecord)->GetArrayField(TEXT("allowedParameters")).Num();
	};
	TestTrue(TEXT("a member's refusal lists what that member reads"), WrapAllowed(TEXT("asset_size")) == WrapAllowed(TEXT("asset_exists")) + 1);
	// A choice the family has not got is searched for with the family's noun; a slip of one of its own is described.
	WrapRecord.Id = TEXT("asset.query_asset");
	const auto WrapSearched = [&WrapRecord](const TCHAR* Choice)
	{
		const TSharedPtr<FJsonObject> Sent = MakeShared<FJsonObject>();
		Sent->SetStringField(TEXT("lookup"), Choice);
		FString Query;
		GatewaySchemaViolationGuidance(TEXT("manage_asset"), TEXT("query_asset"), TEXT("/lookup"), WrapRecord, Sent)
			->GetObjectField(TEXT("nextCall"))->TryGetStringField(TEXT("query"), Query);
		return Query;
	};
	TestEqual(TEXT("a choice it has not got is searched for"), WrapSearched(TEXT("used_by")), FString(TEXT("asset used by")));
	TestEqual(TEXT("a slip of its own is not"), WrapSearched(TEXT("exist")), FString());
	// A word that names a field one of its choices answers with is read by that choice, in a family that only reads.
	WrapRecord.DispatchByOutputsBy.Add(TEXT("bytes"), TArray<FString>{TEXT("size")});
	WrapRecord.Effect = TEXT("write");
	TestEqual(TEXT("no next call changes what nobody asked to change"), WrapSearched(TEXT("bytes")), FString(TEXT("asset bytes")));
	WrapRecord.Effect = TEXT("read");
	WrapSent->SetStringField(TEXT("lookup"), TEXT("bytes"));
	const TSharedPtr<FJsonObject> WrapRead = GatewaySchemaViolationGuidance(TEXT("manage_asset"), TEXT("query_asset"), TEXT("/lookup"), WrapRecord, WrapSent)->GetObjectField(TEXT("nextCall"));
	TestTrue(TEXT("a field's name is read by the choice that answers with it"), WrapRead->HasField(TEXT("options")) &&
		WrapRead->GetObjectField(TEXT("params"))->GetStringField(TEXT("lookup")) == TEXT("size") && WrapSent->GetStringField(TEXT("lookup")) == TEXT("bytes"));
	// The right choice under a name the contract has not got is the choice, by its word or by its member's old action.
	const TSharedPtr<FJsonObject> WrapMisnamed = MakeShared<FJsonObject>();
	WrapMisnamed->SetStringField(TEXT("inspect"), TEXT("asset_size"));
	McpInferParams(WrapRecord, WrapMisnamed);
	TestTrue(TEXT("a choice under another name counts"), WrapMisnamed->HasField(TEXT("lookup")) && WrapMisnamed->GetStringField(TEXT("lookup")) == TEXT("size") && !WrapMisnamed->HasField(TEXT("inspect")));
	// So does a parameter under a neighbour of its name, one value for a list as the list; a name that only holds it does not.
	const auto Inferred = [&Store](const TCHAR* Id, const TCHAR* Name)
	{
		const TSharedPtr<FJsonObject> Sent = MakeShared<FJsonObject>();
		Sent->SetStringField(Name, TEXT("X"));
		const FMcpCapabilityRecord* const Record = Store.GetRecords().FindByPredicate([Id](const FMcpCapabilityRecord& Each) { return Each.Id == Id; });
		McpInferParams(Record ? *Record : FMcpCapabilityRecord(), Sent);
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		return FString::Printf(TEXT("%d%d%d%d"), Sent->HasField(TEXT("variable")), Sent->HasField(TEXT("propertyName")), Sent->HasField(Name),
			Sent->TryGetArrayField(TEXT("classNames"), List) && List->Num() == 1);
	};
	TestEqual(TEXT("variableName is slice_variable's variable"), Inferred(TEXT("blueprint.slice_variable"), TEXT("variableName")), FString(TEXT("1000")));
	TestEqual(TEXT("property is get_property's propertyName"), Inferred(TEXT("inspect.get_property"), TEXT("property")), FString(TEXT("0100")));
	TestEqual(TEXT("path is where a new Blueprint is saved"), Inferred(TEXT("blueprint.create"), TEXT("path")), FString(TEXT("0000")));
	TestEqual(TEXT("a widget is named by its Blueprint's path"), Inferred(TEXT("blueprint.get_widget_info"), TEXT("blueprintPath")), FString(TEXT("0000")));
	TestEqual(TEXT("one className is a list of one"), Inferred(TEXT("asset.query_asset"), TEXT("className")), FString(TEXT("0001")));
	TestEqual(TEXT("excludeFilter is no filter"), Inferred(TEXT("control_actor.list"), TEXT("excludeFilter")), FString(TEXT("0010")));
	TestEqual(TEXT("and actionName does not say what runs"), Inferred(TEXT("blueprint.add_behaviour"), TEXT("actionName")), FString(TEXT("0010")));

	// Fail-closed: a keyword this validator does not implement must be refused.
	TSharedPtr<FJsonObject> ConditionalSchema = MakeShared<FJsonObject>();
	ConditionalSchema->SetStringField(TEXT("type"), TEXT("object"));
	ConditionalSchema->SetObjectField(TEXT("if"), MakeShared<FJsonObject>());
	TestEqual(TEXT("unimplemented schema keyword fails closed"),
		ValidateAndReportCode(MakeShared<FJsonObject>(), ConditionalSchema),
		FString(TEXT("UNSUPPORTED_SCHEMA_KEYWORD")));

	// Options are bounded to the key set.
	FMcpSemanticError OptionError;
	TSharedPtr<FJsonObject> BadOptions = MakeShared<FJsonObject>();
	BadOptions->SetBoolField(TEXT("mcpNotAnOption"), true);
	TestFalse(TEXT("unsupported option rejected"),
		McpValidateExecutionOptions(BadOptions, OptionError));
	TestEqual(TEXT("unsupported option is a typed option error"),
		OptionError.Code, FString(TEXT("UNSUPPORTED_OPTION")));

	FMcpSemanticError TimeoutError;
	TSharedPtr<FJsonObject> BadTimeout = MakeShared<FJsonObject>();
	BadTimeout->SetNumberField(TEXT("timeoutMs"), McpMaxExecutionTimeoutMs + 1);
	TestFalse(TEXT("out-of-range timeout rejected"),
		McpValidateExecutionOptions(BadTimeout, TimeoutError));
	TestEqual(TEXT("out-of-range timeout is a typed range error"),
		TimeoutError.Code, FString(TEXT("OUT_OF_RANGE")));

	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
