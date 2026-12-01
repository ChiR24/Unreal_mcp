// Copyright (c) 2025 EngineWire Contributors

#include "LiveOps/McpHotfix.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHotfixTest, "EngineWire.Online.Hotfix", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool HfFound(const McpHotfix::FInspection& Inspection, const TCHAR* Check)
{
	return Inspection.Findings.ContainsByPredicate([Check](const McpHotfix::FFinding& Each) { return Each.Check == Check; });
}
} // namespace

bool FMcpHotfixTest::RunTest(const FString& Parameters)
{
	const TArray<McpHotfix::FLine> Lines = McpHotfix::Parse(TEXT("; a comment\n[/Script/EngineSettings.GeneralProjectSettings]\nProjectVersion=2.1\n+Nope=1\n\n[ConsoleVariables]\nr.ScreenPercentage=80\n"));
	TestEqual(TEXT("comments and blanks skipped"), Lines.Num(), 3);
	TestEqual(TEXT("the section carried"), Lines[0].Section, FString(TEXT("/Script/EngineSettings.GeneralProjectSettings")));
	TestEqual(TEXT("the operator split off"), Lines[1].Op, FString(TEXT("+")));
	TestEqual(TEXT("DefaultGame.ini is Game"), McpHotfix::BranchName(TEXT("DefaultGame.ini")), FString(TEXT("Game")));
	TestEqual(TEXT("WindowsEngine.ini is Engine"), McpHotfix::BranchName(TEXT("WindowsEngine.ini")), FString(TEXT("Engine")));

	McpHotfix::FInspection Game = McpHotfix::Inspect(TEXT("DefaultGame.ini"), Lines);
	TestEqual(TEXT("a Game setting and a cvar"), Game.Settings + Game.Cvars, 3);
	TestTrue(TEXT("a key naming no property"), HfFound(Game, TEXT("unknown_property")));
	TestFalse(TEXT("ProjectVersion takes 2.1"), HfFound(Game, TEXT("bad_value")));
	TestTrue(TEXT("Game is a branch"), Game.bKnownBranch);

	TestTrue(TEXT("a Game class in the Engine file"), HfFound(McpHotfix::Inspect(TEXT("DefaultEngine.ini"), Lines), TEXT("wrong_file")));
	const TArray<McpHotfix::FLine> Wrong = McpHotfix::Parse(TEXT("[/Script/Engine.NoSuchClass]\nA=1\n[/Script/Engine.DataTable]\nB=1\n[/Script/EngineSettings.GeneralProjectSettings]\nProjectID=notaguid\n[ConsoleVariables]\nx.NoSuchCvar=1\nr.ForwardShading=1\n[AssetHotfix]\n+DataTable=/Game/Nowhere/DT_None;RowUpdate;Row;Col;1\n+DataTable=/Game/X;Bogus\n+Mesh=/Game/X;RowUpdate;A;B;C\n"));
	McpHotfix::FInspection Bad = McpHotfix::Inspect(TEXT("DefaultGame.ini"), Wrong);
	for (const TCHAR* Check : {TEXT("unknown_class"), TEXT("not_config_class"), TEXT("bad_value"), TEXT("unknown_cvar"), TEXT("cvar_read_only"), TEXT("asset_not_found"), TEXT("bad_line")})
	{
		TestTrue(FString::Printf(TEXT("finds %s"), Check), HfFound(Bad, Check));
	}
	TestTrue(TEXT("[AssetHotfix] outside Game"), HfFound(McpHotfix::Inspect(TEXT("DefaultEngine.ini"), Wrong), TEXT("asset_hotfix_not_game")));
	TestFalse(TEXT("a plugin's file is no branch"), McpHotfix::Inspect(TEXT("MyFeature.ini"), Lines).bKnownBranch);
	TestTrue(TEXT("problems"), McpHotfix::IsProblem(TEXT("bad_value")));
	TestFalse(TEXT("and notes"), McpHotfix::IsProblem(TEXT("plugin_file")));
	TestEqual(TEXT("verdict"), McpHotfix::Verify(Bad)->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	return true;
}
#endif
