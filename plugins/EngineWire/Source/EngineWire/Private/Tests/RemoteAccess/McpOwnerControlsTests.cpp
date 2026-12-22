#include "UI/McpOwnerOnly.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineWireRemoteAccessSettings.h"
#include "GeneralProjectSettings.h"
#include "IDetailRootObjectCustomization.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UI/SMcpConnectAppsPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

// The owner's controls for remote access: first on both of EngineWire's settings pages, and never pressed by a tool
// call's simulated click or key, which any other settings page still takes.

namespace McpOwnerControlsTest
{
// Project Settings keeps every page's object in one panel and hides all but the page chosen, as this does; with none
// chosen it lists every page (All Settings).
class FChosenPage final : public IDetailRootObjectCustomization
{
public:
	const UClass* Chosen = nullptr;

	virtual bool AreObjectsVisible(const FDetailsObjectSet& Objects) const override
	{
		return !Chosen || (Objects.RootObjects.Num() > 0 && Objects.RootObjects[0]->GetClass() == Chosen);
	}
};

// Every widget of a type in a panel, in the order shown.
TArray<TSharedRef<SWidget>> All(const TSharedRef<SWidget>& In, FName Type)
{
	TArray<TSharedRef<SWidget>> Found;
	if (In->GetType() == Type)
	{
		Found.Add(In);
	}
	for (int32 Index = 0; Index < In->GetChildren()->Num(); ++Index)
	{
		Found.Append(All(In->GetChildren()->GetChildAt(Index), Type));
	}
	return Found;
}

// Whether a panel shows a text that holds these words.
bool Says(const TSharedRef<SWidget>& In, const TCHAR* Words)
{
	In->SlatePrepass(1.f);
	return All(In, "STextBlock").ContainsByPredicate([Words](const TSharedRef<SWidget>& Text)
		{ return StaticCastSharedRef<STextBlock>(Text)->GetText().ToString().Contains(Words); });
}

// A folder that stands in for Saved/MCP, so no test changes whether remote access is switched on on this machine.
FString NewMachine()
{
	return FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("McpOwnerControls"), FGuid::NewGuid().ToString());
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOwnerControlsPressTest, "EngineWire.RemoteAccess.OwnerControls.NotPressedByTools",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpOwnerControlsPressTest::RunTest(const FString& Parameters)
{
	const TSharedRef<SMcpConnectAppsPanel> Panel = SNew(SMcpConnectAppsPanel);
	TestTrue(TEXT("what is in Connect AI Apps is the owner's"), McpOwnerOnly::Holds(Panel->GetChildren()->GetChildAt(0)));

	FDetailsViewArgs Args;
	Args.bAllowMultipleTopLevelObjects = true;
	const TSharedRef<IDetailsView> View = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(Args);
	const TSharedRef<McpOwnerControlsTest::FChosenPage> Page = MakeShared<McpOwnerControlsTest::FChosenPage>();
	View->SetRootObjectCustomizationInstance(Page);
	const TSharedRef<SWidget> Inside = View->GetChildren()->GetChildAt(0);
	const TArray<UObject*> Pages = { GetMutableDefault<UEngineWireSettings>(), GetMutableDefault<UEngineWireRemoteAccessSettings>(),
		GetMutableDefault<UGeneralProjectSettings>() };
	const auto IsOwners = [&](const UClass* Chosen)
	{
		Page->Chosen = Chosen;
		View->SetObjects(Pages, true);
		return McpOwnerOnly::Holds(Inside);
	};
	TestTrue(TEXT("so is EngineWire's settings page"), IsOwners(UEngineWireSettings::StaticClass()));
	TestTrue(TEXT("and its Remote Access page"), IsOwners(UEngineWireRemoteAccessSettings::StaticClass()));
	TestFalse(TEXT("but not the project's own page in the same panel"), IsOwners(UGeneralProjectSettings::StaticClass()));
	TestTrue(TEXT("while a list of every page is, since it shows EngineWire's"), IsOwners(nullptr));
	TestFalse(TEXT("a point over no widget is no one's"), McpOwnerOnly::Holds(nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOwnerControlsPagesTest, "EngineWire.RemoteAccess.OwnerControls.FirstOnSettingsPages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpOwnerControlsPagesTest::RunTest(const FString& Parameters)
{
	const TSharedRef<IPropertyRowGenerator> Page = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor")
		.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	const TArray<UObject*> Pages = { GetMutableDefault<UEngineWireSettings>(), GetMutableDefault<UEngineWireRemoteAccessSettings>() };
	for (UObject* Settings : Pages)
	{
		Page->SetObjects({ Settings });
		TArray<TSharedRef<IDetailTreeNode>> Rows;
		if (Page->GetRootTreeNodes().Num() > 0)
		{
			Page->GetRootTreeNodes()[0]->GetChildren(Rows);
		}
		const TSharedPtr<SWidget> First = Rows.Num() > 0 ? Rows[0]->CreateNodeWidgets().WholeRowWidget : nullptr;
		TestTrue(FString::Printf(TEXT("%s opens with Connect AI Apps"), *Settings->GetClass()->GetName()),
			First.IsValid() && First->GetType() == TEXT("SMcpConnectAppsPanel"));
		if (Settings->IsA<UEngineWireRemoteAccessSettings>())
		{
			const auto HasRow = [&Rows](FName Name) { return Rows.ContainsByPredicate([Name](const TSharedRef<IDetailTreeNode>& Row) { return Row->GetNodeName() == Name; }); };
			TestTrue(TEXT("its other settings follow"), HasRow(TEXT("bUseBuiltInTunnel")));
			TestFalse(TEXT("but not a second switch beside the panel's"), HasRow(TEXT("bAllowRemoteClients")));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOwnerControlsFolderTest, "EngineWire.RemoteAccess.OwnerControls.MistypedFolderSwitchesNothingOn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// From off, one click on the panel switches remote access on and makes a link, but not for a folder that is no folder.
bool FMcpOwnerControlsFolderTest::RunTest(const FString& Parameters)
{
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	const bool bWas = Settings->bAllowRemoteClients;
	const bool bWasThisRun = Settings->bAllowRemoteClientsThisRun;
	const McpRemoteConfig::FMachineFolderScope Elsewhere(McpOwnerControlsTest::NewMachine());
	Settings->bAllowRemoteClients = Settings->bAllowRemoteClientsThisRun = false;
	const TSharedRef<SMcpConnectAppsPanel> Panel = SNew(SMcpConnectAppsPanel);
	StaticCastSharedRef<SEditableTextBox>(McpOwnerControlsTest::All(Panel, "SEditableTextBox")[0])->SetText(FText::FromString(TEXT("Game/Levels")));
	StaticCastSharedRef<SButton>(McpOwnerControlsTest::All(Panel, "SButton")[0])->SimulateClick();
	const bool bSwitchedOn = Settings->AllowsRemoteClients();
	Settings->bAllowRemoteClients = bWas;
	Settings->bAllowRemoteClientsThisRun = bWasThisRun;
	if (!TestFalse(TEXT("a mistyped folder switches nothing on"), bSwitchedOn))
	{
		Settings->TryUpdateDefaultConfigFile(); // the click wrote it on
	}
	TestTrue(TEXT("and the panel says which folder"), McpOwnerControlsTest::Says(Panel, TEXT("Game/Levels")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOwnerControlsMachineTest, "EngineWire.RemoteAccess.OwnerControls.SaysNotSwitchedOnHere",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A teammate's checkout: the project's settings allow remote clients, but nobody switched them on on this machine. The
// panel says so and offers to switch it on, rather than a link that never comes.
bool FMcpOwnerControlsMachineTest::RunTest(const FString& Parameters)
{
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	const bool bWas = Settings->bAllowRemoteClients;
	const bool bWasThisRun = Settings->bAllowRemoteClientsThisRun;
	{
		const McpRemoteStore::FTestScope Isolated; // off here ends open links: a test's store, not the owner's
		const McpRemoteConfig::FMachineFolderScope Elsewhere(McpOwnerControlsTest::NewMachine());
		Settings->bAllowRemoteClients = true;
		Settings->bAllowRemoteClientsThisRun = false;
		McpRemoteConfig::NoteSettingsEdited();
		const TSharedRef<SMcpConnectAppsPanel> Panel = SNew(SMcpConnectAppsPanel);
		TestTrue(TEXT("the panel says it was not switched on here"), McpOwnerControlsTest::Says(Panel, TEXT("not switched on on this machine")));
		TestTrue(TEXT("and its button switches it on"), McpOwnerControlsTest::Says(Panel, TEXT("Switch on and make a one-time link")));
	}
	Settings->bAllowRemoteClients = bWas;
	Settings->bAllowRemoteClientsThisRun = bWasThisRun;
	McpRemoteConfig::NoteSettingsEdited();
	return true;
}
#endif
