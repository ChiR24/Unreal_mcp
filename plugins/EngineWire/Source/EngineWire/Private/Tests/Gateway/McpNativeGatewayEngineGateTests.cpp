// McpNativeGatewayEngineGateTests.cpp — a record whose engine role nothing plays on this engine, or whose compiled
// feature this build left out, reads unavailable in search and describe and is refused by execute's availability gate
// (McpNativeGatewayCatalog.cpp).

#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "Core/Compatibility/McpCompiledFeatures.h"
#include "Foundation/Reflect/McpEngineRoles.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "McpDomainPack.h"
#include "McpPlanarCutBridge.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

namespace
{
FMcpCapabilityRecord RoleGateTestRecord(std::initializer_list<const TCHAR*> Roles)
{
	FMcpCapabilityRecord Record;
	Record.Id = TEXT("role_gate_test.probe");
	Record.Parent = TEXT("role_gate_test");
	Record.Availability = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Names;
	for (const TCHAR* Role : Roles)
	{
		Names.Add(MakeShared<FJsonValueString>(Role));
	}
	if (Names.Num() > 0)
	{
		Record.Availability->SetArrayField(TEXT("roles"), Names);
	}
	return Record;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeRoleGateTest,
	"EngineWire.Gateway.RoleGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeRoleGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	McpEngineRoles::RefreshAll(); // what search and describe read, published as the editor's first tick does
	FString Code;
	FString Message;

	const FMcpCapabilityRecord Plain = RoleGateTestRecord({});
	TestTrue(TEXT("a record that names no role runs here"), McpRunsOnThisEngine(Plain));
	TestTrue(TEXT("and passes the gate"), McpCheckAvailabilityGate(Plain, Code, Message));

	const FMcpCapabilityRecord Missing = RoleGateTestRecord({TEXT("No.Such.Role")});
	const TSharedPtr<FJsonObject> View = McpCapabilityAvailabilityView(Missing, true);
	TestEqual(TEXT("a role nothing plays reads unavailable"), View->GetStringField(TEXT("status")), FString(TEXT("unavailable")));
	const TArray<TSharedPtr<FJsonValue>>* Reasons = nullptr;
	TestTrue(TEXT("for engine_role"), View->TryGetArrayField(TEXT("reasons"), Reasons) && Reasons &&
		Reasons->Num() == 1 && (*Reasons)[0]->AsString() == TEXT("engine_role"));
	TestEqual(TEXT("naming the role"), View->GetStringField(TEXT("missingRole")), FString(TEXT("No.Such.Role")));
	TestFalse(TEXT("saying why"), View->GetStringField(TEXT("missingRoleWhy")).IsEmpty());
	TestEqual(TEXT("a disabled tool still reads disabled"),
		McpCapabilityAvailabilityView(Missing, false)->GetStringField(TEXT("status")), FString(TEXT("disabled")));
	TestFalse(TEXT("its search row is not runnable"), McpSearchRow(Missing, true)->GetBoolField(TEXT("runnable")));
	TestFalse(TEXT("execute refuses it"), McpCheckAvailabilityGate(Missing, Code, Message));
	TestEqual(TEXT("with FEATURE_UNAVAILABLE"), Code, FString(TEXT("FEATURE_UNAVAILABLE")));
	TestTrue(TEXT("naming the role"), Message.Contains(TEXT("No.Such.Role")));

	TestFalse(TEXT("an empty role name fails closed"), McpRunsOnThisEngine(RoleGateTestRecord({TEXT("")})));
	return true;
}

// A record's availability.compiled names features this build must have compiled (MCP_COMPILED_FEATURE).
MCP_COMPILED_FEATURE(MCP_GATE_TEST_FEATURE)

namespace McpCompiledGateTestData
{
FMcpCapabilityRecord Record(std::initializer_list<const TCHAR*> Features)
{
	FMcpCapabilityRecord Out;
	Out.Id = TEXT("compiled_gate_test.probe");
	Out.Parent = TEXT("compiled_gate_test");
	Out.Availability = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Names;
	for (const TCHAR* Feature : Features)
	{
		Names.Add(MakeShared<FJsonValueString>(Feature));
	}
	Out.Availability->SetArrayField(TEXT("compiled"), Names);
	return Out;
}
} // namespace McpCompiledGateTestData

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeCompiledGateTest,
	"EngineWire.Gateway.CompiledGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeCompiledGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString Code;
	FString Message;
	const FMcpCapabilityRecord Built = McpCompiledGateTestData::Record({TEXT("MCP_GATE_TEST_FEATURE")});
	TestTrue(TEXT("a feature this build registered runs here"), McpRunsOnThisEngine(Built));
	TestEqual(TEXT("and reads available"), McpCapabilityAvailabilityView(Built, true)->GetStringField(TEXT("status")), FString(TEXT("available")));
	TestTrue(TEXT("and passes the gate"), McpCheckAvailabilityGate(Built, Code, Message));

	const FMcpCapabilityRecord Left = McpCompiledGateTestData::Record({TEXT("MCP_GATE_TEST_FEATURE"), TEXT("MCP_NEVER_REGISTERED")});
	const TSharedPtr<FJsonObject> View = McpCapabilityAvailabilityView(Left, true);
	TestEqual(TEXT("one this build left out reads unavailable"), View->GetStringField(TEXT("status")), FString(TEXT("unavailable")));
	TestEqual(TEXT("naming the feature"), View->GetStringField(TEXT("missingFeature")), FString(TEXT("MCP_NEVER_REGISTERED")));
	const TArray<TSharedPtr<FJsonValue>>* Reasons = nullptr;
	TestTrue(TEXT("for not_compiled"), View->TryGetArrayField(TEXT("reasons"), Reasons) && Reasons &&
		Reasons->Num() == 1 && (*Reasons)[0]->AsString() == TEXT("not_compiled"));
	TestFalse(TEXT("its search row is not runnable"), McpSearchRow(Left, true)->GetBoolField(TEXT("runnable")));
	TestFalse(TEXT("execute refuses it"), McpCheckAvailabilityGate(Left, Code, Message));
	TestEqual(TEXT("with FEATURE_UNAVAILABLE"), Code, FString(TEXT("FEATURE_UNAVAILABLE")));
	TestTrue(TEXT("naming the feature"), Message.Contains(TEXT("MCP_NEVER_REGISTERED")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAdapterDiscoveryTest, "EngineWire.Gateway.AdapterDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAdapterDiscoveryTest::RunTest(const FString& Parameters)
{
	// These expectations belong to the host, never to the adapter's build guard or the registration snapshot.
	const auto Expect = [this](const TCHAR* Key, bool bDefault) {
		FString Mode;
		if (!FParse::Value(FCommandLine::Get(), Key, Mode) || Mode == TEXT("auto")) return bDefault;
		TestTrue(Key, Mode == TEXT("on") || Mode == TEXT("off"));
		return Mode == TEXT("on");
	};
	FModuleManager& Modules = FModuleManager::Get();
	const bool bGroom = Expect(TEXT("EngineWireExpectGroom="), MCP_HAS_GROOM_EDIT_API && Modules.IsModuleLoaded(TEXT("HairStrandsCore")));
	const bool bCut = Expect(TEXT("EngineWireExpectPlanarCut="), MCP_HAS_PLANARCUT_API && MCP_HAS_GC_STRUCTURE && Modules.IsModuleLoaded(TEXT("PlanarCut")));
	const auto Check = [this, &Modules](const TCHAR* Tool, const TCHAR* Action, const TCHAR* Provider, bool bExpected) {
		const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
		const FMcpCapabilityRecord* Record = Store.FindByParentAction(Tool, Action);
		const IMcpDomainPack* Pack = IMcpDomainPack::Find(FName(Tool), Action);
		if (!TestTrue(Action, Record && Pack)) return;
		TestTrue(TEXT("the action is routed even when its provider is off"), Pack->Claims(Action));
		TestEqual(Action, McpRunsOnThisEngine(*Record), bExpected);
		FMcpDiscoveryQuery Input;
		Input.Tool = Tool;
		Input.Action = Action;
		Input.bHasAction = true;
		const auto Contract = McpGatewayDescribeCapability(Input, Store, [](const FString&) { return true; });
		const auto Availability = Contract->GetObjectField(TEXT("availability"));
		TestEqual(TEXT("describe status"), Availability->GetStringField(TEXT("status")), FString(bExpected ? TEXT("available") : TEXT("unavailable")));
		TestEqual(TEXT("describe runnable"), Contract->GetBoolField(TEXT("runnable")), bExpected);
		TestEqual(TEXT("an execute step only for a real handler"), Contract->HasField(TEXT("nextCall")), bExpected);
		const auto Search = McpSearchRow(*Record, true);
		if (bExpected)
		{
			TestTrue(TEXT("the implementation's module is loaded"), Modules.IsModuleLoaded(FName(Provider)));
			TestFalse(TEXT("search does not mark the handler unavailable"), Search->HasField(TEXT("runnable")));
		}
		else
		{
			FString Missing;
			TestTrue(TEXT("names the missing adapter"), Availability->TryGetStringField(TEXT("missingAdapter"), Missing) && Missing == Provider);
			bool bRuns = true;
			TestTrue(TEXT("search flags the fallback"), Search->TryGetBoolField(TEXT("runnable"), bRuns) && !bRuns);
		}
	};
	for (const TCHAR* Action : {TEXT("verify_groom"), TEXT("make_groom"), TEXT("bind_groom")})
	{
		Check(TEXT("animation_physics"), Action, TEXT("EngineWireGroom"), bGroom);
	}
	Check(TEXT("manage_sequence"), TEXT("verify_dmx_library"), TEXT("EngineWireDMX"), Modules.IsModuleLoaded(TEXT("EngineWireDMX")));
	if (bGroom) TestTrue(TEXT("the routed groom test is registered"), FAutomationTestFramework::Get().ContainsTest(TEXT("FMcpGroomUndoTest")));
	TestEqual(TEXT("cutter matches the host expectation"), IMcpPlanarCut::Get() != nullptr, bCut);
	if (bCut && MCP_HAS_GC_DAMAGE_MODEL && MCP_HAS_GC_CONTACT_AREA_METHOD)
	{
		TestTrue(TEXT("the fracture test is registered"), FAutomationTestFramework::Get().ContainsTest(TEXT("FMcpDestructionReadTest")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
