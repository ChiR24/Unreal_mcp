// McpCapabilitySwitchTests.cpp — availability.switches (MCP/Gateway/Availability/McpCapabilitySwitches.h): a record of
// an opt-in integration that is off is out of search and the describe listings and refused by execute, and comes back
// as soon as the switch is on. EpicMcp follows Use Epic's Unreal MCP unless ENGINEWIRE_EPIC_MCP decides.

#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "EngineWireSettings.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "McpEpicMcpProvider.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

namespace McpSwitchTestData
{
FMcpCapabilityRecord Record(const TCHAR* Switch)
{
	FMcpCapabilityRecord Out;
	Out.Id = TEXT("switch_test.probe");
	Out.Parent = TEXT("switch_test");
	Out.Availability = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Names;
	Names.Add(MakeShared<FJsonValueString>(Switch));
	Out.Availability->SetArrayField(TEXT("switches"), Names);
	return Out;
}

// The capability ids a search for Query returns, every row of the first page.
TArray<FString> Search(const TCHAR* Query)
{
	FMcpDiscoveryQuery Input;
	Input.Query = Query;
	Input.Limit = 25;
	const TSharedPtr<FJsonObject> Reply = McpGatewaySearchCapabilities(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
	TArray<FString> Ids;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Reply.IsValid() && Reply->TryGetArrayField(TEXT("results"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows) Ids.Add(Row->AsObject()->GetStringField(TEXT("capability")));
	}
	return Ids;
}

// The capability ids describe lists for the editor domain's command family.
TArray<FString> Family()
{
	FMcpDiscoveryQuery Input;
	Input.Domain = TEXT("editor");
	Input.bHasDomain = true;
	Input.Family = TEXT("command");
	Input.bHasFamily = true;
	const TSharedPtr<FJsonObject> Reply = McpGatewayDescribeBrowse(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
	TArray<FString> Ids;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Reply.IsValid() && Reply->TryGetArrayField(TEXT("capabilities"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows) Ids.Add(Row->AsObject()->GetStringField(TEXT("capability")));
	}
	return Ids;
}
} // namespace McpSwitchTestData

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCapabilitySwitchTest,
	"EngineWire.Gateway.SwitchGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCapabilitySwitchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSwitchTestData;
	FString Code;
	FString Message;

	const FMcpCapabilityRecord Unknown = Record(TEXT("NoSuchSwitch"));
	TestFalse(TEXT("a switch this build does not know is off"), McpIsListed(Unknown));
	TestFalse(TEXT("and refused"), McpCheckAvailabilityGate(Unknown, Code, Message));
	TestEqual(TEXT("with SWITCHED_OFF"), Code, FString(TEXT("SWITCHED_OFF")));
	TestTrue(TEXT("EpicMcp is a known switch"), McpCapabilitySwitches::Known().Contains(TEXT("EpicMcp")));

	FString Source;
	McpEpicMcp::IntegrationOn(&Source);
	if (Source == TEXT("environment"))
	{
		// ENGINEWIRE_EPIC_MCP decides for this editor: the setting cannot be flipped here, only agreed with.
		const bool bOn = McpEpicMcp::IntegrationOn();
		TestEqual(TEXT("the environment decides EpicMcp"), McpCapabilitySwitches::IsOn(TEXT("EpicMcp")), bOn);
		TestEqual(TEXT("and search follows it"), Search(TEXT("list epic toolsets")).Contains(TEXT("control_editor.list_editor_toolsets")), bOn);
		AddInfo(FString::Printf(TEXT("%s decides (%s): setting flips not run."), McpEpicMcp::IntegrationEnvVar(), bOn ? TEXT("on") : TEXT("off")));
		return true;
	}

	UEngineWireSettings* Settings = GetMutableDefault<UEngineWireSettings>();
	const bool bWas = Settings->bEnableEpicMcp;
	const FMcpCapabilityRecord Epic = Record(TEXT("EpicMcp"));

	Settings->bEnableEpicMcp = false;
	TestFalse(TEXT("off by the setting: not listed"), McpIsListed(Epic));
	TestEqual(TEXT("its availability reads switched_off"), McpCapabilityAvailabilityView(Epic, true)->GetStringField(TEXT("status")), FString(TEXT("switched_off")));
	TestTrue(TEXT("and says how to turn it on"), McpCapabilityAvailabilityView(Epic, true)->GetStringField(TEXT("howToTurnOn")).Contains(TEXT("ENGINEWIRE_EPIC_MCP")));
	TestFalse(TEXT("execute refuses it"), McpCheckAvailabilityGate(Epic, Code, Message));
	TestEqual(TEXT("with SWITCHED_OFF"), Code, FString(TEXT("SWITCHED_OFF")));
	TestFalse(TEXT("search leaves Epic's toolsets out"), Search(TEXT("list epic toolsets")).Contains(TEXT("control_editor.list_editor_toolsets")));
	TestFalse(TEXT("and the Epic tool call"), Search(TEXT("run epic tool")).Contains(TEXT("control_editor.call_editor_tool")));
	TestFalse(TEXT("describe's family listing too"), Family().Contains(TEXT("control_editor.call_editor_tool_destructive")));
	TestTrue(TEXT("epic_mcp_status stays: it reports the switch"), Family().Contains(TEXT("control_editor.epic_mcp_status")));

	Settings->bEnableEpicMcp = true;
	TestTrue(TEXT("on by the setting, at once: listed"), McpIsListed(Epic));
	TestTrue(TEXT("and passes the gate"), McpCheckAvailabilityGate(Epic, Code, Message));
	TestTrue(TEXT("search finds Epic's toolsets"), Search(TEXT("list epic toolsets")).Contains(TEXT("control_editor.list_editor_toolsets")));
	TestTrue(TEXT("describe lists the destructive door"), Family().Contains(TEXT("control_editor.call_editor_tool_destructive")));

	Settings->bEnableEpicMcp = bWas;
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
