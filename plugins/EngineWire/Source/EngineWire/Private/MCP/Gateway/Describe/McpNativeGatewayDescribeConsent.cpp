#include "MCP/Gateway/McpNativeGatewayDescribe.h"

#include "Core/Security/McpConsentLedger.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/Grammar/McpGatewayGrammar.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"

// The exact `consent` sibling execute demands for this capability, so a grant is
// discoverable BEFORE the first refusal — the gateway tool description points
// clients at `describe.consentGrant`. Absent when policy.consent is "none". Asked about a parameter that raises the
// consent (policy.consentRaisedBy: sample_motion's calls), the grant is at that raised level, so the call that sends
// it can run.
TSharedPtr<FJsonObject> McpDescribeConsentGrant(const FMcpCapabilityRecord& Record, const FString& Param)
{
	FString Consent;
	const TSharedPtr<FJsonObject>* RaisedBy = nullptr;
	if (!Record.Policy.IsValid()) return nullptr;
	if (!Record.Policy->TryGetStringField(TEXT("consent"), Consent)) return nullptr;
	TArray<FString> RaisingParams;
	if (Record.Policy->TryGetObjectField(TEXT("consentRaisedBy"), RaisedBy) && RaisedBy)
	{
		if (!Param.IsEmpty())
		{
			(*RaisedBy)->TryGetStringField(Param, Consent);
		}
		else if (Consent.Equals(TEXT("none"), ESearchCase::IgnoreCase))
		{
			// A capability that asks for nothing unless a parameter raises it (save_recipe's destructive): the grant at
			// the strictest raised level, naming those parameters, so a call that sends one has its grant from this
			// describe as a call of a capability that always asks does.
			for (const auto& Pair : (*RaisedBy)->Values)
			{
				FString Mode;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetString(Mode)) Mode = TEXT("elevated");
				RaisingParams.Add(FString(*Pair.Key));
				if (Mode.Equals(TEXT("elevated"), ESearchCase::IgnoreCase) || Consent.Equals(TEXT("none"), ESearchCase::IgnoreCase)) Consent = Mode;
			}
		}
	}
	if (Consent.Equals(TEXT("none"), ESearchCase::IgnoreCase)) return nullptr;
	const bool bElevated = Consent.Equals(TEXT("elevated"), ESearchCase::IgnoreCase);
	auto Grant = MakeShared<FJsonObject>();
	Grant->SetStringField(TEXT("capability"), Record.Id);
	Grant->SetStringField(TEXT("acknowledge"), bElevated ? TEXT("elevated") : TEXT("explicit"));
	if (RaisingParams.Num() > 0)
	{
		// Needed only by a call that sends one of these (an empty list or object sends none).
		Grant->SetArrayField(TEXT("onlyWith"), McpHandlerUtils::ToJsonStringArray(RaisingParams));
	}
	// Single-use binding: each describe mints a fresh nonce for this capability in
	// the consent ledger, and the prequeue gate burns it on first acceptance, so a
	// replayed grant is CONSENT_REUSED and one whose nonce this server did not mint
	// for the capability (made up, missing, too old) is CONSENT_NOT_ISSUED.
	Grant->SetStringField(TEXT("nonce"), FMcpConsentLedger::Get().Mint(Record.Id));
	return Grant;
}

TSharedPtr<FJsonObject> McpDescribeGrammar(const FMcpCapabilityRecord& Record, const FString& Grammar, const FString& Revision)
{
	const bool bGbnf = Grammar == TEXT("gbnf");
	if (!bGbnf && Grammar != TEXT("json-schema"))
	{
		TSharedPtr<FJsonObject> Error = GatewayError(TEXT("describe"), TEXT("UNKNOWN_GRAMMAR"),
			FString::Printf(TEXT("grammar is gbnf or json-schema, not '%s'."), *Grammar));
		const TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
		Next->SetStringField(TEXT("capability"), Record.Id);
		Next->SetStringField(TEXT("grammar"), TEXT("gbnf"));
		Error->SetObjectField(TEXT("nextCall"), Next);
		return Error;
	}
	auto Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("operation"), TEXT("describe"));
	Out->SetStringField(TEXT("scope"), TEXT("grammar"));
	Out->SetStringField(TEXT("capability"), Record.Id);
	Out->SetStringField(TEXT("catalogRevision"), Revision);
	Out->SetStringField(TEXT("format"), Grammar);
	if (bGbnf) Out->SetStringField(TEXT("grammar"), McpGatewayGrammar::ExecuteGbnf(Record));
	else Out->SetObjectField(TEXT("schema"), McpGatewayGrammar::ExecuteJsonSchema(Record));
	// The grammar fixes the grant's capability and level; the nonce is this one, minted as a full describe mints it.
	if (const TSharedPtr<FJsonObject> Grant = McpDescribeConsentGrant(Record)) Out->SetObjectField(TEXT("consentGrant"), Grant);
	Out->SetStringField(TEXT("message"), bGbnf
		? TEXT("A GBNF grammar (llama.cpp, XGrammar) whose every sentence is an execute call of this capability: hand it to a local runner to constrain the call it generates. Members come in one order: required ones first.")
		: TEXT("The JSON Schema of an execute call of this capability, for a runner that constrains output by schema (XGrammar, Outlines, vLLM, llama.cpp json_schema)."));
	return Out;
}
