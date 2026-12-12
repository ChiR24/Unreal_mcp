// Copyright (c) 2025 EngineWire Contributors

#include "McpEngineWireToolset.h"

#if MCP_EPIC_HAS_TOOLSET_REGISTRY && WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "EngineWireSettings.h"
#include "Features/IModularFeatures.h"
#include "McpEpicMcpProvider.h"
#include "Misc/AutomationTest.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEngineWireToolsetResponseTest, "EngineWire.EpicMcp.ToolsetResponses",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a toolset call answers for each shape /mcp replies in: a JSON body or an SSE stream (its progress events
// skipped), structured content over text, a refusal kept whole so its nextCall reaches the caller, a JSON-RPC error.
bool FMcpEngineWireToolsetResponseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Value = [](const TValueOrError<FString, FString>& Result) { return Result.HasValue() ? Result.GetValue() : FString(); };
	const auto Error = [](const TValueOrError<FString, FString>& Result) { return Result.HasError() ? Result.GetError() : FString(); };

	const TValueOrError<FString, FString> Plain = FMcpEngineWireToolset::ReadToolResponse(
		TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"ok\"}],\"structuredContent\":{\"success\":true}}}"),
		TEXT("application/json"));
	TestEqual(TEXT("structured content is the answer"), Value(Plain), FString(TEXT("{\"success\":true}")));

	const TValueOrError<FString, FString> Streamed = FMcpEngineWireToolset::ReadToolResponse(
		TEXT("event: message\ndata: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\",\"params\":{\"progress\":1}}\n\n")
		TEXT("event: message\ndata: {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"spawned\"}]}}\n\n"),
		TEXT("text/event-stream"));
	TestEqual(TEXT("the stream's response event is read, not its progress"), Value(Streamed), FString(TEXT("spawned")));

	const TValueOrError<FString, FString> Refused = FMcpEngineWireToolset::ReadToolResponse(
		TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"isError\":true,\"content\":[{\"type\":\"text\",\"text\":\"needs consent\"}],")
		TEXT("\"structuredContent\":{\"errorCode\":\"CONSENT_REQUIRED\",\"nextCall\":{\"operation\":\"describe\"}}}}"),
		TEXT("application/json"));
	TestTrue(TEXT("a refusal is an error"), Refused.HasError());
	TestTrue(TEXT("a refusal keeps its nextCall"), Error(Refused).Contains(TEXT("\"nextCall\"")));

	const TValueOrError<FString, FString> RpcError = FMcpEngineWireToolset::ReadToolResponse(
		TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"code\":-32001,\"message\":\"Unauthorized\"}}"), TEXT("application/json"));
	TestEqual(TEXT("a JSON-RPC error is its message"), Error(RpcError), FString(TEXT("Unauthorized")));

	TestTrue(TEXT("a body with no response is an error"),
		FMcpEngineWireToolset::ReadToolResponse(TEXT("<html>"), TEXT("text/html")).HasError());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEngineWireToolsetSchemaTest, "EngineWire.EpicMcp.ToolsetSchema",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The toolset lists one tool, EngineWire.unreal, under the gateway's own input schema.
bool FMcpEngineWireToolsetSchemaTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpEngineWireToolset Toolset;
	TSharedPtr<FJsonObject> Schema;
#if MCP_EPIC_HAS_TOOLSET_JSON_SCHEMA
	Schema = Toolset.GetJsonSchema().GetJsonObject();
	TestTrue(TEXT("the schema is a JSON object"), Schema.IsValid());
#else
	TestTrue(TEXT("the schema is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Toolset.GetJsonSchema()), Schema) && Schema.IsValid());
#endif
	if (!Schema.IsValid())
	{
		return false;
	}
	TestEqual(TEXT("named EngineWire"), Schema->GetStringField(TEXT("name")), FString(TEXT("EngineWire")));
	const TArray<TSharedPtr<FJsonValue>>& Tools = Schema->GetArrayField(TEXT("tools"));
	TestEqual(TEXT("one tool"), Tools.Num(), 1);
	if (Tools.Num() == 1)
	{
		const TSharedPtr<FJsonObject> Tool = Tools[0]->AsObject();
		TestEqual(TEXT("Toolset.Tool name"), Tool->GetStringField(TEXT("name")), FString(TEXT("EngineWire.unreal")));
		const TSharedPtr<FJsonObject>* Input = nullptr;
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		TestTrue(TEXT("the gateway's input schema, operation and all"), Tool->TryGetObjectField(TEXT("inputSchema"), Input) &&
			(*Input)->TryGetObjectField(TEXT("properties"), Properties) && (*Properties)->HasField(TEXT("operation")));
	}
	TestEqual(TEXT("its tool names"), Toolset.ListToolNames(), TArray<FString>{TEXT("EngineWire.unreal")});
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEngineWireToolsetSwitchTest, "EngineWire.EpicMcp.SwitchRegistration",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Use Epic's Unreal MCP decides whether the EngineWire toolset is in Epic's registry, the moment it changes in Project
// Settings: off takes it out even with a profile whose token is set, on puts it back. Where ENGINEWIRE_EPIC_MCP decides,
// the setting changes nothing.
bool FMcpEngineWireToolsetSwitchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UE::ToolsetRegistry::FToolsetRegistry* Registry = FMcpEngineWireToolset::LiveRegistry();
	IModularFeatures& Features = IModularFeatures::Get();
	if (!Registry || !Features.IsModularFeatureAvailable(IMcpEpicMcpProvider::FeatureName()))
	{
		AddInfo(TEXT("The Toolset Registry is not running in this editor: nothing to register."));
		return true;
	}
	const IMcpEpicMcpProvider& Provider = Features.GetModularFeature<IMcpEpicMcpProvider>(IMcpEpicMcpProvider::FeatureName());
	const auto InRegistry = [Registry]() { return Registry->Find(IMcpEpicMcpProvider::ToolsetName()).IsValid(); };

	UEngineWireSettings* Settings = GetMutableDefault<UEngineWireSettings>();
	const bool bWasOn = Settings->bEnableEpicMcp;
	const FString WasProfile = Settings->EpicMcpToolsetProfile;
	const TArray<FMcpScopedCapabilityToken> WasTokens = Settings->ScopedCapabilityTokens;
	// As the details panel does: change the value, then announce it.
	const auto Set = [Settings](bool bOn)
	{
		Settings->bEnableEpicMcp = bOn;
		FPropertyChangedEvent Event(FindFProperty<FProperty>(UEngineWireSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UEngineWireSettings, bEnableEpicMcp)));
		Settings->OnSettingChanged().Broadcast(Settings, Event);
	};

	FMcpScopedCapabilityToken Token;
	Token.Profile = TEXT("EpicSwitchTest");
	Token.Token = FGuid::NewGuid().ToString(EGuidFormats::Digits) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Token.Scopes = {EMcpCapabilityScope::Read};
	Settings->ScopedCapabilityTokens.Add(Token);
	Settings->EpicMcpToolsetProfile = Token.Profile;

	FString Source;
	McpEpicMcp::IntegrationOn(&Source);
	if (Source == TEXT("environment"))
	{
		const bool bOn = McpEpicMcp::IntegrationOn();
		Set(!bOn);
		TestEqual(TEXT("the environment decides, whatever the setting says"), InRegistry(), bOn);
		TestEqual(TEXT("and the provider agrees"), Provider.GetToolsetState().bRegistered, bOn);
		AddInfo(FString::Printf(TEXT("%s decides: %s."), McpEpicMcp::IntegrationEnvVar(), bOn ? TEXT("on") : TEXT("off")));
	}
	else
	{
		Set(false);
		TestFalse(TEXT("off: not in Epic's registry, though the profile has a token"), InRegistry());
		TestFalse(TEXT("off: the provider reports it unregistered"), Provider.GetToolsetState().bRegistered);
		TestTrue(TEXT("off: and says the integration is why"), Provider.GetToolsetState().Reason.Contains(TEXT("integration is off")));
		Set(true);
		TestTrue(TEXT("on, at once: in Epic's registry"), InRegistry());
		TestTrue(TEXT("on: the provider reports it registered"), Provider.GetToolsetState().bRegistered);
		Set(false);
		TestFalse(TEXT("off again: taken out at once"), InRegistry());
	}

	Settings->ScopedCapabilityTokens = WasTokens;
	Settings->EpicMcpToolsetProfile = WasProfile;
	Set(bWasOn);
	return true;
}
#endif
