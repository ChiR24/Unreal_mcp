// Decoding grammars for an execute call (see the header).

#include "MCP/Gateway/Grammar/McpGatewayGrammar.h"
#include "MCP/Gateway/Grammar/McpGatewayGrammarRules.h"

#include "Dom/JsonValue.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpGatewayGrammar
{
namespace
{
// The consent an execute call of Record carries: the policy's own (the call requires it), or else the strictest level
// a parameter raises it to (policy.consentRaisedBy: save_recipe's destructive), which the call carries only when it
// sends that parameter, so the grammar holds it optional. Empty when the call never carries one.
FString ConsentAcknowledge(const FMcpCapabilityRecord& Record, bool& bOutOptional)
{
	bOutOptional = false;
	FString Consent;
	if (!Record.Policy.IsValid()) return FString();
	if (Record.Policy->TryGetStringField(TEXT("consent"), Consent) && !Consent.IsEmpty() && Consent != TEXT("none")) return Consent;
	const TSharedPtr<FJsonObject>* RaisedBy = nullptr;
	FString Raised;
	if (Record.Policy->TryGetObjectField(TEXT("consentRaisedBy"), RaisedBy) && RaisedBy)
	{
		for (const auto& Pair : (*RaisedBy)->Values)
		{
			FString Mode;
			if (!Pair.Value.IsValid() || !Pair.Value->TryGetString(Mode)) Mode = TEXT("elevated"); // as the gate reads it
			if (Mode == TEXT("elevated") || (Mode == TEXT("explicit") && Raised.IsEmpty())) Raised = Mode;
		}
	}
	bOutOptional = !Raised.IsEmpty();
	return Raised;
}

// The params schema an execute call sends: the record's input schema without the envelope's action key or $schema.
TSharedPtr<FJsonObject> ParamsSchema(const FMcpCapabilityRecord& Record)
{
	TSharedPtr<FJsonObject> Params = McpStripActionFromInputSchema(Record.InputSchema);
	if (!Params.IsValid()) return MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> Copy = MakeShared<FJsonObject>();
	Copy->Values = Params->Values;
	Copy->RemoveField(TEXT("$schema"));
	return Copy;
}
} // namespace

FString ValueGbnf(const TSharedPtr<FJsonObject>& Schema)
{
	Detail::FGrammar Grammar;
	const FString Root = Grammar.Value(Schema, TEXT("v"));
	return Grammar.Text(Root);
}

FString ExecuteGbnf(const FMcpCapabilityRecord& Record)
{
	Detail::FGrammar Grammar;
	const FString Params = Grammar.Value(ParamsSchema(Record), TEXT("params"));
	const FString Id = Detail::Literal(TEXT("\"") + Record.Id + TEXT("\""));
	FString Envelope = FString::Printf(
		TEXT("\"{\" ws \"\\\"operation\\\"\" ws \":\" ws \"\\\"execute\\\"\" ws \",\" ws \"\\\"capability\\\"\" ws \":\" ws %s ws \",\" ws \"\\\"params\\\"\" ws \":\" ws %s"),
		*Id, *Params);
	bool bOptional = false;
	const FString Consent = ConsentAcknowledge(Record, bOptional);
	if (!Consent.IsEmpty())
	{
		const FString Acknowledge = Consent == TEXT("elevated") ? FString(TEXT("\"\\\"elevated\\\"\""))
			: FString(TEXT("\"\\\"explicit\\\"\" | \"\\\"elevated\\\"\""));
		const FString Grant = Grammar.Rule(TEXT("consent"), FString::Printf(
			TEXT("\"{\" ws \"\\\"capability\\\"\" ws \":\" ws %s ws \",\" ws \"\\\"acknowledge\\\"\" ws \":\" ws (%s) ws \",\" ws \"\\\"nonce\\\"\" ws \":\" ws string ws \"}\""),
			*Id, *Acknowledge));
		const FString Member = FString::Printf(TEXT("ws \",\" ws \"\\\"consent\\\"\" ws \":\" ws %s"), *Grant);
		Envelope += bOptional ? FString::Printf(TEXT(" (%s)?"), *Member) : TEXT(" ") + Member;
	}
	return Grammar.Text(Grammar.Rule(TEXT("call"), Envelope + TEXT(" ws \"}\"")));
}

TSharedPtr<FJsonObject> ExecuteJsonSchema(const FMcpCapabilityRecord& Record)
{
	auto Const = [](const FString& Value)
	{
		TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("const"), Value);
		return Out;
	};
	TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
	Properties->SetObjectField(TEXT("operation"), Const(TEXT("execute")));
	Properties->SetObjectField(TEXT("capability"), Const(Record.Id));
	Properties->SetObjectField(TEXT("params"), ParamsSchema(Record));
	TArray<FString> Required = {TEXT("operation"), TEXT("capability"), TEXT("params")};
	bool bOptional = false;
	const FString Consent = ConsentAcknowledge(Record, bOptional);
	if (!Consent.IsEmpty())
	{
		TSharedPtr<FJsonObject> Grant = MakeShared<FJsonObject>();
		Grant->SetStringField(TEXT("type"), TEXT("object"));
		TSharedPtr<FJsonObject> GrantProperties = MakeShared<FJsonObject>();
		GrantProperties->SetObjectField(TEXT("capability"), Const(Record.Id));
		TSharedPtr<FJsonObject> Acknowledge = MakeShared<FJsonObject>();
		TArray<FString> Levels = {TEXT("elevated")};
		if (Consent != TEXT("elevated")) Levels.Insert(TEXT("explicit"), 0);
		TArray<TSharedPtr<FJsonValue>> LevelValues;
		for (const FString& Level : Levels) LevelValues.Add(MakeShared<FJsonValueString>(Level));
		Acknowledge->SetArrayField(TEXT("enum"), LevelValues);
		GrantProperties->SetObjectField(TEXT("acknowledge"), Acknowledge);
		TSharedPtr<FJsonObject> Nonce = MakeShared<FJsonObject>();
		Nonce->SetStringField(TEXT("type"), TEXT("string"));
		GrantProperties->SetObjectField(TEXT("nonce"), Nonce);
		Grant->SetObjectField(TEXT("properties"), GrantProperties);
		TArray<TSharedPtr<FJsonValue>> GrantRequired;
		for (const TCHAR* Name : {TEXT("capability"), TEXT("acknowledge"), TEXT("nonce")}) GrantRequired.Add(MakeShared<FJsonValueString>(Name));
		Grant->SetArrayField(TEXT("required"), GrantRequired);
		Grant->SetBoolField(TEXT("additionalProperties"), false);
		Properties->SetObjectField(TEXT("consent"), Grant);
		if (!bOptional) Required.Add(TEXT("consent"));
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("$schema"), TEXT("https://json-schema.org/draft/2020-12/schema"));
	Out->SetStringField(TEXT("title"), FString::Printf(TEXT("execute %s"), *Record.Id));
	Out->SetStringField(TEXT("type"), TEXT("object"));
	Out->SetObjectField(TEXT("properties"), Properties);
	TArray<TSharedPtr<FJsonValue>> RequiredValues;
	for (const FString& Name : Required) RequiredValues.Add(MakeShared<FJsonValueString>(Name));
	Out->SetArrayField(TEXT("required"), RequiredValues);
	Out->SetBoolField(TEXT("additionalProperties"), false);
	return Out;
}
} // namespace McpGatewayGrammar
