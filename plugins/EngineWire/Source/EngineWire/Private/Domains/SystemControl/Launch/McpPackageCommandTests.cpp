// Copyright (c) 2025 EngineWire Contributors
//
// package_project's command line: it names the editor that cooks. Without that a project without code of its own packages only
// as long as no plugin puts any into its game.

#include "Domains/SystemControl/McpSystemPackageCommand.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPackageCommandTest, "EngineWire.SystemControl.PackageCommand",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPackageCommandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Line = McpPackageCommand::BuildCommandLine(TEXT("D:/Proj/Proj.uproject"), TEXT("Win64"), TEXT("Development"), TEXT("D:/Proj/Packaged"),
		TEXT("/Game/L_A+/Game/L_B"), FString(), true, true, false, McpPackageCommand::FRelease());
	FString Editor;
	TestTrue(TEXT("the editor that cooks is named, and is there: ") + Line, FParse::Value(*Line, TEXT("-unrealexe="), Editor) && FPaths::FileExists(Editor));
	TestTrue(TEXT("with the maps and the archive"), Line.Contains(TEXT("-map=/Game/L_A+/Game/L_B")) && Line.Contains(TEXT("-archivedirectory=\"D:/Proj/Packaged\"")));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
