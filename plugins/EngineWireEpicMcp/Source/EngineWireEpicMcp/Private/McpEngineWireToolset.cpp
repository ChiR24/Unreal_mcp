// Copyright (c) 2025 EngineWire Contributors

#include "McpEngineWireToolset.h"

#if MCP_EPIC_HAS_TOOLSET_REGISTRY
#include "EngineWireSettings.h"
#include "McpEpicMcpProvider.h"

#include "Dom/JsonValue.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/IPluginManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#if MCP_EPIC_HAS_REGISTRY_GET
#include "ToolsetRegistry/ToolsetRegistry.h"
#else
#include "Editor.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#endif

namespace
{
const TCHAR* const GatewayTool = TEXT("unreal");
const TCHAR* const ModernVersion = TEXT("2026-07-28");
// EngineWire answers a call still running at 27 s with a receipt naming its task, so a reply always comes well before.
constexpr float RequestTimeoutSeconds = 90.f;

FString Condensed(const TSharedRef<FJsonObject>& Object)
{
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Object, Writer);
	return Out;
}

TFuture<TValueOrError<FString, FString>> Fail(const FString& Error)
{
	return MakeFulfilledPromise<TValueOrError<FString, FString>>(MakeError(Error)).GetFuture();
}
} // namespace

UE::ToolsetRegistry::FToolsetRegistry* FMcpEngineWireToolset::LiveRegistry()
{
#if MCP_EPIC_HAS_REGISTRY_GET
	return UE::ToolsetRegistry::FToolsetRegistry::Get();
#else
	UToolsetRegistrySubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>() : nullptr;
	return Subsystem ? &Subsystem->ToolsetRegistry : nullptr;
#endif
}

FString FMcpEngineWireToolset::GetToolsetName() const
{
	return IMcpEpicMcpProvider::ToolsetName();
}

FString FMcpEngineWireToolset::GetToolsetVersion() const
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
	return Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : FString(TEXT("Unknown"));
}

FString FMcpEngineWireToolset::GetToolsetDescription() const
{
	return TEXT("EngineWire: native Unreal editor automation through one gateway tool. search finds a capability by plain "
		"words, describe returns its exact contract, execute runs it with validation, undo and a receipt. Each call runs "
		"under EngineWire's own scopes and consent.");
}

FMcpEngineWireToolset::FSchema FMcpEngineWireToolset::GetJsonSchemaInternal() const
{
	// The gateway tool as EngineWire's tools/list returns it, renamed Toolset.Tool as the registry names its tools.
	const TSharedPtr<FJsonObject> Gateway = McpEpicMcp::GatewayToolDefinition();
	TSharedPtr<FJsonObject> Tool = MakeShared<FJsonObject>();
	Tool->SetStringField(TEXT("name"), GetToolsetName() + TEXT(".") + GatewayTool);
	FString Description;
	const TSharedPtr<FJsonObject>* InputSchema = nullptr;
	if (Gateway.IsValid())
	{
		Gateway->TryGetStringField(TEXT("description"), Description);
		Gateway->TryGetObjectField(TEXT("inputSchema"), InputSchema);
	}
	Tool->SetStringField(TEXT("description"), Description);
	Tool->SetObjectField(TEXT("inputSchema"), InputSchema ? *InputSchema : MakeShared<FJsonObject>());

	TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("name"), GetToolsetName());
	Schema->SetStringField(TEXT("version"), GetToolsetVersion());
	Schema->SetStringField(TEXT("description"), GetToolsetDescription());
	Schema->SetArrayField(TEXT("tools"), {MakeShared<FJsonValueObject>(Tool)});
#if MCP_EPIC_HAS_TOOLSET_JSON_SCHEMA
	return FSchema(Schema);
#else
	return Condensed(Schema);
#endif
}

FString FMcpEngineWireToolset::ResolveProfileToken(FString& OutReason)
{
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const FString Profile = Settings->EpicMcpToolsetProfile.TrimStartAndEnd();
	if (Profile.IsEmpty())
	{
		OutReason = TEXT("no EngineWire Toolset Profile is set (Project Settings > Plugins > EngineWire > Advanced > Epic MCP): name "
			"the Scoped Tokens profile whose scopes Epic's clients get.");
		return FString();
	}
	const FMcpScopedCapabilityToken* Entry = Settings->ScopedCapabilityTokens.FindByPredicate(
		[&Profile](const FMcpScopedCapabilityToken& Candidate) { return Candidate.Profile.Equals(Profile, ESearchCase::CaseSensitive); });
	if (!Entry)
	{
		OutReason = FString::Printf(TEXT("the EngineWire Toolset Profile '%s' is not one of the Scoped Tokens profiles."), *Profile);
		return FString();
	}
	if (Entry->Token.IsEmpty())
	{
		OutReason = FString::Printf(TEXT("the Scoped Tokens profile '%s' has no token."), *Profile);
		return FString();
	}
	if (!Settings->bEnableNativeMCP)
	{
		OutReason = TEXT("EngineWire's native MCP server is off (Enable Native MCP Server), and the toolset runs through it.");
		return FString();
	}
	OutReason.Reset();
	return Entry->Token;
}

TValueOrError<FString, FString> FMcpEngineWireToolset::ReadToolResponse(const FString& Body, const FString& ContentType)
{
	// A streamed answer is SSE: the JSON-RPC response is the data of its last event that carries a result or an error.
	TSharedPtr<FJsonObject> Response;
	const auto TryParse = [&Response](const FString& Json)
	{
		TSharedPtr<FJsonObject> Parsed;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Parsed) && Parsed.IsValid() &&
			(Parsed->HasField(TEXT("result")) || Parsed->HasField(TEXT("error"))))
		{
			Response = Parsed;
		}
	};
	if (ContentType.Contains(TEXT("text/event-stream")))
	{
		TArray<FString> Lines;
		Body.ParseIntoArrayLines(Lines, false);
		FString Data;
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("data:")))
			{
				Data += Line.Mid(5).TrimStart();
			}
			else if (Line.IsEmpty() && !Data.IsEmpty())
			{
				TryParse(Data);
				Data.Reset();
			}
		}
		if (!Data.IsEmpty())
		{
			TryParse(Data);
		}
	}
	else
	{
		TryParse(Body);
	}
	if (!Response.IsValid())
	{
		return MakeError(FString::Printf(TEXT("EngineWire's /mcp answered with no JSON-RPC response: %s"), *Body.Left(400)));
	}
	const TSharedPtr<FJsonObject>* Error = nullptr;
	if (Response->TryGetObjectField(TEXT("error"), Error))
	{
		FString Message;
		(*Error)->TryGetStringField(TEXT("message"), Message);
		return MakeError(Message.IsEmpty() ? Condensed(Error->ToSharedRef()) : Message);
	}
	const TSharedPtr<FJsonObject>* Result = nullptr;
	Response->TryGetObjectField(TEXT("result"), Result);
	FString Text;
	const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
	if (Result && (*Result)->TryGetArrayField(TEXT("content"), Content))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Content)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString Type, ItemText;
			if (Item.IsValid() && Item->TryGetObject(Object) && (*Object)->TryGetStringField(TEXT("type"), Type) &&
				Type == TEXT("text") && (*Object)->TryGetStringField(TEXT("text"), ItemText))
			{
				Text += Text.IsEmpty() ? ItemText : TEXT("\n") + ItemText;
			}
		}
	}
	bool bIsError = false;
	if (Result)
	{
		(*Result)->TryGetBoolField(TEXT("isError"), bIsError);
	}
	const TSharedPtr<FJsonObject>* Structured = nullptr;
	if (bIsError)
	{
		// The refusal's own fields (errorCode, nextCall, consent) are what the caller acts on: keep them.
		return MakeError(Result && (*Result)->TryGetObjectField(TEXT("structuredContent"), Structured)
			? Condensed(Structured->ToSharedRef()) : Text);
	}
	if (Result && (*Result)->TryGetObjectField(TEXT("structuredContent"), Structured))
	{
		return MakeValue(Condensed(Structured->ToSharedRef()));
	}
	return MakeValue(Text);
}

#if MCP_EPIC_HAS_TOOL_CALL_CONTEXT
TFuture<TValueOrError<FString, FString>> FMcpEngineWireToolset::ExecuteToolInternal(const FString& ToolName, const FString& JsonInput,
	UE::ToolsetRegistry::FToolCallContext /*Context*/)
#else
TFuture<TValueOrError<FString, FString>> FMcpEngineWireToolset::ExecuteToolInternal(const FString& ToolName, const FString& JsonInput)
#endif
{
	if (!ToolName.Equals(GatewayTool, ESearchCase::IgnoreCase))
	{
		return Fail(FString::Printf(TEXT("Tool '%s' not found: the EngineWire toolset has one tool, %s.%s."),
			*ToolName, *GetToolsetName(), GatewayTool));
	}
	// Checked on every call, not only when the toolset was registered: a call arriving after the integration was
	// turned off is refused, not run under the profile's authority.
	if (!McpEpicMcp::IntegrationOn())
	{
		return Fail(FString::Printf(TEXT("EngineWire refuses the call: its Epic MCP integration is off (Use Epic's Unreal MCP, or %s=1 in the editor's environment)."),
			McpEpicMcp::IntegrationEnvVar()));
	}
	FString Reason;
	const FString Token = ResolveProfileToken(Reason);
	if (Token.IsEmpty())
	{
		return Fail(TEXT("EngineWire refuses the call: ") + Reason);
	}
	const int32 Port = McpEpicMcp::NativeListenPort();
	if (Port <= 0)
	{
		return Fail(TEXT("EngineWire's native MCP server is not listening in this editor."));
	}
	TSharedPtr<FJsonObject> Arguments;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonInput.IsEmpty() ? FString(TEXT("{}")) : JsonInput), Arguments) ||
		!Arguments.IsValid())
	{
		return Fail(TEXT("The input is not a JSON object."));
	}

	// MCP 2026-07-28: no initialize and no session; the version rides in _meta and is mirrored into headers.
	TSharedRef<FJsonObject> Meta = MakeShared<FJsonObject>();
	Meta->SetStringField(TEXT("io.modelcontextprotocol/protocolVersion"), ModernVersion);
	Meta->SetObjectField(TEXT("io.modelcontextprotocol/clientCapabilities"), MakeShared<FJsonObject>());
	TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("name"), GatewayTool);
	Params->SetObjectField(TEXT("arguments"), Arguments);
	Params->SetObjectField(TEXT("_meta"), Meta);
	TSharedRef<FJsonObject> Rpc = MakeShared<FJsonObject>();
	Rpc->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	Rpc->SetNumberField(TEXT("id"), 1);
	Rpc->SetStringField(TEXT("method"), TEXT("tools/call"));
	Rpc->SetObjectField(TEXT("params"), Params);

	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), Port));
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json, text/event-stream"));
	Request->SetHeader(TEXT("MCP-Protocol-Version"), ModernVersion);
	Request->SetHeader(TEXT("Mcp-Method"), TEXT("tools/call"));
	Request->SetHeader(TEXT("Mcp-Name"), GatewayTool);
	Request->SetHeader(TEXT("X-MCP-Capability-Token"), Token);
	Request->SetContentAsString(Condensed(Rpc));
	Request->SetTimeout(RequestTimeoutSeconds);

	const TSharedRef<TPromise<TValueOrError<FString, FString>>> Promise = MakeShared<TPromise<TValueOrError<FString, FString>>>();
	TFuture<TValueOrError<FString, FString>> Future = Promise->GetFuture();
	Request->OnProcessRequestComplete().BindLambda(
		[Promise](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			if (!bConnected || !Response.IsValid())
			{
				Promise->SetValue(MakeError(FString(TEXT("EngineWire's /mcp could not be reached on loopback."))));
				return;
			}
			if (Response->GetResponseCode() >= 400 && Response->GetContentAsString().IsEmpty())
			{
				Promise->SetValue(MakeError(FString::Printf(TEXT("EngineWire's /mcp answered HTTP %d."), Response->GetResponseCode())));
				return;
			}
			Promise->SetValue(ReadToolResponse(Response->GetContentAsString(), Response->GetContentType()));
		});
	if (!Request->ProcessRequest())
	{
		return Fail(TEXT("The loopback request to EngineWire's /mcp could not be started."));
	}
	return Future;
}
#endif
