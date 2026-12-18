// McpPluginBridgeTests.cpp — enable_plugin leaves an EngineWire bridge off when the bridge needs a plugin this engine
// install has not discovered (only required references count: an optional or disabled one does not, nor EngineWire),
// and the reply names the bridge and those plugins in bridgesLeftOff.

#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "PluginDescriptor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpPluginBridgeDependenciesTest,
	"EngineWire.SystemControl.PluginBridgeDependencies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPluginBridgeDependenciesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A plugin this editor has discovered, whichever it is, stands for one the install has.
	FString Present;
	for (const TSharedRef<IPlugin>& Each : IPluginManager::Get().GetDiscoveredPlugins())
	{
		if (Each->GetName() != TEXT("EngineWire"))
		{
			Present = Each->GetName();
			break;
		}
	}
	if (!TestFalse(TEXT("the editor has discovered a plugin besides EngineWire"), Present.IsEmpty()))
	{
		return false;
	}
	FPluginDescriptor Bridge;
	Bridge.Plugins.Add(FPluginReferenceDescriptor(TEXT("EngineWire"), true));
	Bridge.Plugins.Add(FPluginReferenceDescriptor(Present, true));
	Bridge.Plugins.Add(FPluginReferenceDescriptor(TEXT("McpNoSuchPlugin"), true));
	FPluginReferenceDescriptor Optional(TEXT("McpNoSuchOptionalPlugin"), true);
	Optional.bOptional = true;
	Bridge.Plugins.Add(Optional);
	Bridge.Plugins.Add(FPluginReferenceDescriptor(TEXT("McpNoSuchDisabledPlugin"), false));
	const TArray<FString> Missing = McpSystemControlHandlers::McpBridgeMissingPlugins(Bridge);
	TestTrue(FString::Printf(TEXT("only the required plugin the install lacks is missing (found: %s)"), *FString::Join(Missing, TEXT(", "))),
		Missing.Num() == 1 && Missing[0] == TEXT("McpNoSuchPlugin"));

	// The reply: the bridge left off and what it lacks, a sentence saying so, and no bridgePlugins when none switched.
	McpSystemControlHandlers::FMcpBridgeSwitch Switch;
	Switch.LeftOff.Emplace(TEXT("McpBridge"), Missing);
	FJsonObject Result;
	const FString Note = McpSystemControlHandlers::McpNoteBridges(Result, Switch);
	TestTrue(TEXT("the message says the bridge stays off"), Note.Contains(TEXT("McpBridge, which links it, stays off: it also needs McpNoSuchPlugin")));
	TestFalse(TEXT("no bridge reported as switched"), Result.HasField(TEXT("bridgePlugins")));
	const TArray<TSharedPtr<FJsonValue>>* LeftOff = nullptr;
	if (TestTrue(TEXT("bridgesLeftOff present"), Result.TryGetArrayField(TEXT("bridgesLeftOff"), LeftOff)) && TestEqual(TEXT("one bridge left off"), LeftOff->Num(), 1))
	{
		const TSharedPtr<FJsonObject> Row = (*LeftOff)[0]->AsObject();
		TestEqual(TEXT("the bridge named"), Row->GetStringField(TEXT("bridge")), FString(TEXT("McpBridge")));
		const TArray<TSharedPtr<FJsonValue>>& Names = Row->GetArrayField(TEXT("missingPlugins"));
		TestTrue(TEXT("the missing plugin named"), Names.Num() == 1 && Names[0]->AsString() == TEXT("McpNoSuchPlugin"));
	}
	return true;
}
#endif
