// McpWorldAssetTests.cpp — a level is known by its class on every engine: the asset registry names the class by its full
// path from 5.1 on and by its bare name on 5.0, and both are a level; a class that only starts with World is not.

#include "Safety/McpSafeOperationsAssetClassification.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpWorldAssetTest,
	"EngineWire.Safety.WorldAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWorldAssetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestTrue(TEXT("full class path (5.1 on)"), McpSafeOperations::IsWorldClassName(TEXT("/Script/Engine.World")));
	TestTrue(TEXT("bare class name (5.0)"), McpSafeOperations::IsWorldClassName(TEXT("World")));
	TestTrue(TEXT("case is ignored"), McpSafeOperations::IsWorldClassName(TEXT("world")));
	TestFalse(TEXT("World Settings is not a level"), McpSafeOperations::IsWorldClassName(TEXT("/Script/Engine.WorldSettings")));
	TestFalse(TEXT("bare World Settings is not a level"), McpSafeOperations::IsWorldClassName(TEXT("WorldSettings")));
	TestFalse(TEXT("a Blueprint is not a level"), McpSafeOperations::IsWorldClassName(TEXT("/Script/Engine.Blueprint")));
	TestFalse(TEXT("no class is not a level"), McpSafeOperations::IsWorldClassName(FString()));

	// The open level's asset data, with the class named as the engine this runs on names it.
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (TestNotNull(TEXT("the editor's level"), World))
	{
		TestTrue(TEXT("the open level's asset data"), McpSafeOperations::IsWorldAsset(FAssetData(World)));
		TestFalse(TEXT("its World Settings' asset data"), McpSafeOperations::IsWorldAsset(FAssetData(World->GetWorldSettings())));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
