#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"
#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPluginForTheGameTest, "EngineWire.SystemControl.PluginForTheGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A plugin the editor has through EngineWire alone: enable_plugin puts it into the project file, and with it into the packaged
// game; disable_plugin takes it out again. The editor keeps it both times, so neither asks for a restart.
bool FMcpPluginForTheGameTest::RunTest(const FString&)
{
	const FString Name = TEXT("SmartObjects");
	const auto InTheGame = [&Name] { return McpShipReadiness::InTheGame(*IProjectManager::Get().GetCurrentProject()).Contains(Name); };
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	FString Before;
	if (InTheGame() || !FFileHelper::LoadFileToString(Before, *File))
	{
		AddInfo(TEXT("this project has it in its game already"));
		return true;
	}
	UEngineWireSubsystem* Self = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
	const auto Ask = [&](const TCHAR* Action)
	{
		const FString Id = TEXT("plugin-for-the-game");
		const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("pluginName"), Name);
		const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { McpSystemControlHandlers::HandleManagePlugins(Self, Id, Action, Args, nullptr); }, false);
		bool bRestart = true, bChanged = false;
		TestTrue(FString::Printf(TEXT("%s: %s"), Action, *Reply.Message), Reply.bSuccess && Reply.Result.IsValid() &&
			Reply.Result->TryGetBoolField(TEXT("changed"), bChanged) && bChanged && Reply.Result->TryGetBoolField(TEXT("restartRequired"), bRestart) && !bRestart);
		return Reply.Message;
	};
	Ask(TEXT("enable_plugin"));
	TestTrue(TEXT("the packaged game has it"), InTheGame());
	TestTrue(TEXT("the reply says who loses it"), Ask(TEXT("disable_plugin")).Contains(TEXT("a packaged game goes without it")));
	TestFalse(TEXT("the packaged game goes without it"), InTheGame());
	TestTrue(TEXT("the project file is as it was"), FFileHelper::SaveStringToFile(Before, *File) && IProjectManager::Get().LoadProjectFile(File));
	return true;
}
#endif
