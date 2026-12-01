// Copyright (c) 2025 EngineWire Contributors

#include "Ugc/McpUgc.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUgcTest, "EngineWire.Online.UgcPack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpUgcTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("the game owns /Game"), McpUgc::OwnerPlugin(TEXT("/Game/Maps/Hub")), FString());
	TestEqual(TEXT("the engine owns /Script/Engine"), McpUgc::OwnerPlugin(TEXT("/Script/Engine")), FString());
	TestEqual(TEXT("this plugin owns its module"), McpUgc::OwnerPlugin(TEXT("/Script/EngineWireOnline")), FString(TEXT("EngineWire")));
	const TArray<TSharedRef<IPlugin>> WithContent = IPluginManager::Get().GetEnabledPluginsWithContent();
	const TSharedPtr<IPlugin> Content = WithContent.IsEmpty() ? TSharedPtr<IPlugin>() : TSharedPtr<IPlugin>(WithContent[0]);
	if (Content.IsValid())
	{
		TestEqual(TEXT("a plugin owns its mount"), McpUgc::OwnerPlugin(Content->GetMountedAssetPath() + TEXT("Some/Asset")), Content->GetName());
	}
	TestFalse(TEXT("an unknown plugin is not found"), McpUgc::ReadFacts(TEXT("NoSuchPack_Ugc")).bFound);

	McpUgc::FFacts Facts;
	Facts.Name = TEXT("ForestKit");
	Facts.Mount = TEXT("/ForestKit/");
	Facts.VersionName = TEXT("1.2");
	Facts.Findings = {{TEXT("code_module"), TEXT("ForestKitRuntime")}, {TEXT("no_release_base"), TEXT("Releases")}, {TEXT("undeclared_dependency"), TEXT("Niagara")}, {TEXT("undeclared_dependency"), TEXT("Niagara")}};
	const TSharedPtr<FJsonObject> Result = McpUgc::Verify(Facts);
	TestEqual(TEXT("problems"), Result->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	TestEqual(TEXT("two problem rows"), Result->GetArrayField(TEXT("problems")).Num(), 2);
	TestEqual(TEXT("one note"), Result->GetArrayField(TEXT("notes")).Num(), 1);
	TestEqual(TEXT("one place per plugin"), static_cast<int32>(Result->GetArrayField(TEXT("problems"))[1]->AsObject()->GetNumberField(TEXT("count"))), 1);
	TestEqual(TEXT("the release is the pack's version when there is none"), Result->GetStringField(TEXT("release")), FString(TEXT("1.2")));
	TestEqual(TEXT("a DLC cook of the pack"), Result->GetObjectField(TEXT("packageWith"))->GetStringField(TEXT("dlcName")), FString(TEXT("ForestKit")));
	TestEqual(TEXT("on the release"), Result->GetObjectField(TEXT("packageWith"))->GetStringField(TEXT("basedOnReleaseVersion")), FString(TEXT("1.2")));
	TestEqual(TEXT("and how to make the release"), Result->GetObjectField(TEXT("releaseWith"))->GetStringField(TEXT("releaseVersion")), FString(TEXT("1.2")));
	TestTrue(TEXT("1.9 is before 1.10"), McpUgc::ReleaseBefore(TEXT("1.9"), TEXT("1.10")));
	TestFalse(TEXT("1.10 is not before 1.9"), McpUgc::ReleaseBefore(TEXT("1.10"), TEXT("1.9")));
	TestTrue(TEXT("1.2 is before 1.2.1"), McpUgc::ReleaseBefore(TEXT("1.2"), TEXT("1.2.1")));
	TestTrue(TEXT("names without numbers as text"), McpUgc::ReleaseBefore(TEXT("alpha"), TEXT("beta")));
	Facts.Findings = {{TEXT("unsaved_assets"), TEXT("/ForestKit/Tree")}};
	Facts.Release = TEXT("1.0");
	TestEqual(TEXT("notes alone are ok"), McpUgc::Verify(Facts)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestFalse(TEXT("no release cook with a release"), McpUgc::Verify(Facts)->HasField(TEXT("releaseWith")));
	return true;
}
#endif
