#include "MCP/Execute/Request/McpNativeGatewayReservedParams.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "MCP/Execute/McpNativeGatewayExecuteRequest.h"
#include "MCP/Gateway/McpNativeGatewayDefinition.h"

void McpTidyCall(const TSharedPtr<FJsonObject>& Call)
{
	if (!Call.IsValid()) return;
	if (!Call->HasField(TEXT("operation")) && Call->HasTypedField<EJson::Object>(TEXT("params")) &&
		(Call->HasField(TEXT("capability")) || Call->HasField(TEXT("tool"))))
	{
		Call->SetStringField(TEXT("operation"), TEXT("execute"));
	}
	FString Operation;
	if (!Call->TryGetStringField(TEXT("operation"), Operation) || Operation != TEXT("execute")) return;
	static const TSharedPtr<FJsonObject> Own = McpHandlerUtils::GetObjectFieldOrNull(
		McpHandlerUtils::GetObjectFieldOrNull(BuildUnrealGatewayToolDefinition(), TEXT("inputSchema")), TEXT("properties"));
	const auto Sent = Call->Values; // a copy: params and options may be added below
	for (const auto& Field : Sent)
	{
		const FString Name = McpJsonKey(Field.Key);
		// Consent under another name is no consent and no parameter: the refusal that asks for it says how it is sent.
		if (!Own.IsValid() || Own->HasField(Name) || Name.StartsWith(TEXT("consent")) || Name.StartsWith(TEXT("_"))) continue;
		const TCHAR* const Home = McpExecutionOptionKeys().Contains(Name) ? TEXT("options") : TEXT("params");
		const TSharedPtr<FJsonValue> Held = Call->TryGetField(Home);
		if (!Held.IsValid() || Held->IsNull()) Call->SetObjectField(Home, MakeShared<FJsonObject>());
		const TSharedPtr<FJsonObject> Into = McpHandlerUtils::GetObjectFieldOrNull(Call, Home);
		if (Into.IsValid() && !Into->HasField(Name)) Into->SetField(Name, Field.Value);
	}
}

bool McpRejectReservedParams(
	const TSharedPtr<FJsonObject>& Params, const FString& GatewayAction, FMcpSemanticError& OutError)
{
	const auto RefuseOverride = [&OutError]()
	{
		OutError = McpValidationError(TEXT("INVALID_PARAMS"),
			TEXT("params must not override action or subAction. "
				"Supply the selected action at the gateway level."));
		return false;
	};
	FString ParamsAction;
	if (Params->TryGetStringField(TEXT("action"), ParamsAction))
	{
		// Describe examples echo the gateway action inside params, so a verbatim
		// copy-paste used to die here with INVALID_PARAMS even though it names
		// exactly the action being executed. A matching value carries no new
		// information: strip it and proceed. A conflicting value is still a
		// smuggling attempt and is refused.
		if (!ParamsAction.IsEmpty() && ParamsAction.Equals(GatewayAction, ESearchCase::CaseSensitive))
		{
			Params->RemoveField(TEXT("action"));
		}
		else
		{
			return RefuseOverride();
		}
	}
	if (Params->HasField(TEXT("subAction")))
	{
		return RefuseOverride();
	}
	for (const FString& Control : McpExecutionOptionKeys())
	{
		if (Params->HasField(Control))
		{
			OutError = McpOptionError(Control, McpExecutionOptionKeys(),
				FString::Printf(TEXT("Gateway control '%s' must not appear in action params"), *Control));
			return false;
		}
	}
	return true;
}
