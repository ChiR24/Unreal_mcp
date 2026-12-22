#include "UI/McpOwnerOnly.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EngineWireRemoteAccessSettings.h"
#include "GeneralProjectSettings.h"
#include "IDetailRootObjectCustomization.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UI/SMcpConnectAppsPanel.h"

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
	}
	return true;
}
#endif
