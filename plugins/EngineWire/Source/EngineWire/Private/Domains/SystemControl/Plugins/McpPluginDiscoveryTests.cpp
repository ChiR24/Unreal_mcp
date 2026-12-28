#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/AutomationTest.h"
#include "PluginDescriptor.h"
#include "ProjectDescriptor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPluginDiscoveryTest, "EngineWire.SystemControl.PluginDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPluginDiscoveryTest::RunTest(const FString&)
{
	using namespace McpSystemControlHandlers;
	UEngineWireSubsystem* Self = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
	const auto Find = [Self](const FString& Filter, const FString& Name, bool bEnabledOnly)
	{
		const FString Id = TEXT("plugin-discovery-list");
		const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("filter"), Filter);
		Args->SetBoolField(TEXT("enabledOnly"), bEnabledOnly);
		const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
		{
			HandleManagePlugins(Self, Id, TEXT("list_plugins"), Args, nullptr);
		}, false);
		if (Reply.bSuccess && Reply.Result.IsValid())
		{
			for (const auto& Value : Reply.Result->GetArrayField(TEXT("plugins")))
			{
				const TSharedPtr<FJsonObject> Row = Value->AsObject();
				if (Row->GetStringField(TEXT("name")) == Name) return Row;
			}
		}
		return TSharedPtr<FJsonObject>();
	};

	// Exercise an actual display label distinct from both the module name and the category on this engine.
	bool bFoundLabel = false;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		const FPluginDescriptor& D = Plugin->GetDescriptor();
		if (!D.FriendlyName.Contains(TEXT(" ")) || Plugin->GetName().Contains(D.FriendlyName) ||
			D.Category.Contains(D.FriendlyName) || D.Description.Contains(D.FriendlyName)) continue;
		bFoundLabel = Find(D.FriendlyName.ToLower(), Plugin->GetName(), false).IsValid();
		TestEqual(TEXT("enabledOnly still filters a display label"),
			Find(D.FriendlyName, Plugin->GetName(), true).IsValid(), Plugin->IsEnabled());
		break;
	}
	TestTrue(TEXT("the Plugins browser label finds the descriptor name"), bFoundLabel);
	const FString Name = TEXT("EngineWire");
	const TSharedPtr<IPlugin> Owner = IPluginManager::Get().FindPlugin(Name);
	if (!TestTrue(TEXT("own descriptor is present"), Owner.IsValid())) return false;
	const TSharedPtr<FJsonObject> Listed = Find(Owner->GetDescriptor().Description.ToLower(), Name, true);
	if (!TestTrue(TEXT("description search finds a loaded plugin"), Listed.IsValid())) return false;
	const FString Id = TEXT("plugin-discovery-info");
	const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("pluginName"), Name);
	const FMcpCapturedResponse Info = McpCaptureResponse(Id, [&] { HandlePluginInfo(Self, Id, Args, nullptr); }, false);
	if (!TestTrue(TEXT("plugin info reads"), Info.bSuccess && Info.Result.IsValid())) return false;
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	const FPluginReferenceDescriptor* Ref = Project ? Project->Plugins.FindByPredicate(
		[&Name](const FPluginReferenceDescriptor& Each) { return Each.Name == Name; }) : nullptr;
	for (const TSharedPtr<FJsonObject>& Row : {Listed, Info.Result})
	{
		TestTrue(TEXT("running editor state"), Row->GetBoolField(TEXT("enabled")));
		TestEqual(TEXT("implicit enablement is not a project reference"), Row->HasField(TEXT("projectEnabled")), Ref != nullptr);
		if (Ref) TestEqual(TEXT("project switch"), Row->GetBoolField(TEXT("projectEnabled")), Ref->bEnabled);
		const int32 Count = Ref ? Ref->TargetAllowList.Num() : 0;
		TestEqual(TEXT("only explicit allow-lists are shown"), Row->HasField(TEXT("projectTargets")), Count > 0);
		if (Count) TestEqual(TEXT("all targets returned"), Row->GetArrayField(TEXT("projectTargets")).Num(), Count);
	}
	return true;
}
#endif
