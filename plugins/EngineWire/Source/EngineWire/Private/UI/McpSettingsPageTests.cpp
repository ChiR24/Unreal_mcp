#include "UI/SMcpSettingsHome.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "EngineWireRemoteAccessSettings.h"
#include "EngineWireSettings.h"
#include "EngineWireWriteContractsSettings.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Input/SCheckBox.h"

// EngineWire has one page in Project Settings, and every setting stands on it once.

namespace McpSettingsPageTest
{
// The page as Project Settings lays it out: its categories in the order shown.
TArray<TSharedRef<IDetailTreeNode>> Categories(const TSharedRef<IPropertyRowGenerator>& Page)
{
	Page->SetObjects({ GetMutableDefault<UEngineWireSettings>() });
	return Page->GetRootTreeNodes();
}

TSharedRef<IPropertyRowGenerator> NewPage()
{
	return FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
}

TArray<TSharedRef<IDetailTreeNode>> Below(const TSharedRef<IDetailTreeNode>& Node)
{
	TArray<TSharedRef<IDetailTreeNode>> Rows;
	Node->GetChildren(Rows);
	return Rows;
}

// The settings under a node, each named with its class; a setting's own parts (an array's entries) are not gone into.
void Collect(const TSharedRef<IDetailTreeNode>& Node, TArray<FString>& Out)
{
	const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
	const FProperty* Property = Handle ? Handle->GetProperty() : nullptr;
	if (Property)
	{
		Out.Add(Property->GetPathName());
		return;
	}
	for (const TSharedRef<IDetailTreeNode>& Row : Below(Node))
	{
		Collect(Row, Out);
	}
}

// The first check box in a widget.
TSharedPtr<SCheckBox> FirstCheckBox(const TSharedRef<SWidget>& In)
{
	if (In->GetType() == TEXT("SCheckBox"))
	{
		return StaticCastSharedRef<SCheckBox>(In);
	}
	for (int32 Index = 0; Index < In->GetChildren()->Num(); ++Index)
	{
		if (const TSharedPtr<SCheckBox> Found = FirstCheckBox(In->GetChildren()->GetChildAt(Index)))
		{
			return Found;
		}
	}
	return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSettingsPageOnceTest, "EngineWire.Settings.Page.EverySettingOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSettingsPageOnceTest::RunTest(const FString& Parameters)
{
	TArray<FString> Pages;
	for (TObjectIterator<UClass> Class; Class; ++Class)
	{
		if (Class->IsChildOf<UDeveloperSettings>() && Class->GetPathName().StartsWith(TEXT("/Script/EngineWire"))
			&& Class->GetDefaultObject<UDeveloperSettings>()->SupportsAutoRegistration())
		{
			Pages.Add(Class->GetName());
		}
	}
	TestEqual(TEXT("one page in Project Settings"), FString::Join(Pages, TEXT(", ")), FString(TEXT("EngineWireSettings")));

	const TSharedRef<IPropertyRowGenerator> Page = McpSettingsPageTest::NewPage();
	const TArray<TSharedRef<IDetailTreeNode>> Categories = McpSettingsPageTest::Categories(Page);
	TestEqual(TEXT("three parts, in this order"), FString::JoinBy(Categories, TEXT(", "),
		[](const TSharedRef<IDetailTreeNode>& Node) { return Node->GetNodeName().ToString(); }), FString(TEXT("Connect, Notes for your AI, Advanced")));
	if (Categories.Num() != 3)
	{
		return false;
	}
	const TArray<TSharedRef<IDetailTreeNode>> First = McpSettingsPageTest::Below(Categories[0]);
	const TSharedPtr<SWidget> Home = First.Num() == 1 ? First[0]->CreateNodeWidgets().WholeRowWidget : nullptr;
	TestTrue(TEXT("it opens with the ways in"), Home && Home->GetType() == TEXT("SMcpSettingsHome"));
	TestTrue(TEXT("Advanced is closed until the user opens it"), Categories[2]->GetInitiallyCollapsed());

	TArray<FString> Shown;
	for (const TSharedRef<IDetailTreeNode>& Category : Categories)
	{
		McpSettingsPageTest::Collect(Category, Shown);
	}
	TArray<FName> NoRow = { GET_MEMBER_NAME_CHECKED(UEngineWireSettings, bEnableNativeMCP),
		GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients) }; // the switches on the cards
	if (!GetDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClientsThisRun)
	{
		NoRow.Add(GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClientsThisRun)); // hides itself while off
	}
	int32 Settings = 0;
	for (const UClass* Class : { UEngineWireSettings::StaticClass(), UEngineWireRemoteAccessSettings::StaticClass(), UEngineWireWriteContractsSettings::StaticClass() })
	{
		for (TFieldIterator<FProperty> It(Class); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Edit))
			{
				++Settings;
				const FString Path = It->GetPathName();
				TestEqual(FString::Printf(TEXT("rows of %s"), *Path),
					Shown.FilterByPredicate([&Path](const FString& Each) { return Each == Path; }).Num(), NoRow.Contains(It->GetFName()) ? 0 : 1);
				// A row brought in from another settings object is not told when one it locks on changes: it would stay locked.
				TestTrue(FString::Printf(TEXT("%s locks on no other setting"), *Path), Class == UEngineWireSettings::StaticClass()
					|| !It->HasMetaData(TEXT("EditCondition")) || It->GetMetaData(TEXT("EditCondition")) == It->GetName());
			}
		}
	}
	TestEqual(TEXT("and nothing else has a row"), Shown.Num(), Settings - NoRow.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSettingsPageSwitchTest, "EngineWire.Settings.Page.MainSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSettingsPageSwitchTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false; // it saves the setting, twice
	const TSharedRef<IPropertyRowGenerator> Page = McpSettingsPageTest::NewPage();
	const TArray<TSharedRef<IDetailTreeNode>> First = McpSettingsPageTest::Below(McpSettingsPageTest::Categories(Page)[0]);
	const TSharedPtr<SWidget> Home = First.Num() == 1 ? First[0]->CreateNodeWidgets().WholeRowWidget : nullptr;
	const TSharedPtr<SCheckBox> Switch = Home ? McpSettingsPageTest::FirstCheckBox(Home.ToSharedRef()) : nullptr;
	if (!TestTrue(TEXT("the first line has a switch"), Switch.IsValid()))
	{
		return false;
	}
	const bool bWas = GetDefault<UEngineWireSettings>()->bEnableNativeMCP;
	const int32 Edits = UEngineWireSettings::GetEditGeneration();
	TestEqual(TEXT("it shows Enable Native MCP Server"), Switch->IsChecked(), bWas);
	Switch->ToggleCheckedState();
	TestEqual(TEXT("switched, the setting is the other way round"), GetDefault<UEngineWireSettings>()->bEnableNativeMCP, !bWas);
	TestTrue(TEXT("and what follows the settings hears of it"), UEngineWireSettings::GetEditGeneration() > Edits);
	Switch->ToggleCheckedState();
	TestEqual(TEXT("switched back, it is as it was"), GetDefault<UEngineWireSettings>()->bEnableNativeMCP, bWas);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSettingsPageFirstLineTest, "EngineWire.Settings.Page.FirstLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSettingsPageFirstLineTest::RunTest(const FString& Parameters)
{
	const auto DescribeServer = &SMcpSettingsHome::DescribeServer;
	const FString Restart(TEXT("Restart the editor"));
	TestEqual(TEXT("running"), DescribeServer(true, 3000, 3000, 0).Detail, FString(TEXT("Open on port 3000. No app is connected.")));
	TestEqual(TEXT("one connection"), DescribeServer(true, 3000, 3000, 1).Detail, FString(TEXT("Open on port 3000. 1 connection.")));
	TestEqual(TEXT("several"), DescribeServer(true, 3000, 3000, 4).Detail, FString(TEXT("Open on port 3000. 4 connections.")));
	TestTrue(TEXT("another port waits for a restart"), DescribeServer(true, 3000, 3005, 0).Detail.Contains(Restart));
	TestTrue(TEXT("so does a port of the project's own"), DescribeServer(true, 3000, 0, 0).Detail.Contains(Restart));
	TestFalse(TEXT("which, once served, waits for nothing"), DescribeServer(true, 51234, 0, 0).Detail.Contains(Restart));
	TestEqual(TEXT("on, but nothing listens"), DescribeServer(true, 0, 3000, 0).Title, FString(TEXT("Native MCP is not running")));
	TestEqual(TEXT("switched off while it still runs"), DescribeServer(false, 3000, 3000, 2).Title, FString(TEXT("Native MCP is still on")));
	TestEqual(TEXT("the switch controls native MCP only"), DescribeServer(false, 0, 3000, 0).Title, FString(TEXT("Native MCP is off")));
	TestTrue(TEXT("the bridge ports are reported independently"), SMcpSettingsHome::DescribeBridge({8090, 8091}).Contains(TEXT("8090, 8091")));
	TestTrue(TEXT("no WebSocket listener"), SMcpSettingsHome::DescribeBridge({}).Contains(TEXT("not listening")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSettingsPageSetupTest, "EngineWire.Settings.Page.CopiedSetup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSettingsPageSetupTest::RunTest(const FString& Parameters)
{
	const FString Key(TEXT("0123456789abcdef"));
	TestEqual(TEXT("the command for Claude Code"), SMcpSettingsHome::SetupForClaudeCode(3196, Key),
		FString(TEXT("claude mcp add --transport http unreal-engine http://127.0.0.1:3196/mcp --header \"X-MCP-Capability-Token: 0123456789abcdef\"")));
	TestEqual(TEXT("without a key where none is asked for"), SMcpSettingsHome::SetupForClaudeCode(3196, FString()),
		FString(TEXT("claude mcp add --transport http unreal-engine http://127.0.0.1:3196/mcp")));

	const auto Entry = [](const FString& Setup)
	{
		TSharedPtr<FJsonObject> Json;
		const bool bRead = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Setup), Json) && Json.IsValid();
		const TSharedPtr<FJsonObject>* Servers = nullptr;
		const TSharedPtr<FJsonObject>* Ours = nullptr;
		return bRead && Json->TryGetObjectField(TEXT("mcpServers"), Servers) && (*Servers)->TryGetObjectField(TEXT("unreal-engine"), Ours) ? *Ours : TSharedPtr<FJsonObject>();
	};
	const TSharedPtr<FJsonObject> WithKey = Entry(SMcpSettingsHome::SetupForOthers(3196, Key));
	const TSharedPtr<FJsonObject>* Headers = nullptr;
	if (TestTrue(TEXT("the entry for other apps is JSON"), WithKey.IsValid()))
	{
		TestEqual(TEXT("with the address"), WithKey->GetStringField(TEXT("url")), FString(TEXT("http://127.0.0.1:3196/mcp")));
		TestTrue(TEXT("and the key"), WithKey->TryGetObjectField(TEXT("headers"), Headers) && (*Headers)->GetStringField(TEXT("X-MCP-Capability-Token")) == Key);
	}
	const TSharedPtr<FJsonObject> NoKey = Entry(SMcpSettingsHome::SetupForOthers(3196, FString()));
	TestTrue(TEXT("and still JSON without one"), NoKey.IsValid() && !NoKey->HasField(TEXT("headers")));

	// A key typed by hand can hold what a terminal would run: it is never put into what is pasted there.
	const FString Odd(TEXT("a\"; calc; \""));
	for (const FString& Setup : { SMcpSettingsHome::SetupForClaudeCode(3196, Odd), SMcpSettingsHome::SetupForOthers(3196, Odd) })
	{
		TestTrue(TEXT("a key with quotes in it is left for the user to put in"), Setup.Contains(TEXT("<token>")) && !Setup.Contains(TEXT("calc")));
	}
	return true;
}
#endif
