#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"

// One reading of a content path with no leading slash, shared by every handler: the shared sanitizer used to root
// it at "/" while the others rooted it at /Game/, so add_foliage_instances placed /Engine/BasicShapes/Sphere for
// "Engine/BasicShapes/Sphere" and add_foliage refused the same value as /Game/Engine/BasicShapes/Sphere.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRootedContentPathTest, "EngineWire.Foundation.RootedContentPath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRootedContentPathTest::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("SanitizeProjectRelativePath: Rejected"), EAutomationExpectedErrorFlags::Contains, 0); // each refused path is logged
	(void)Parameters;
	const TPair<const TCHAR*, const TCHAR*> Cases[] = {
		{TEXT("Engine/BasicShapes/Sphere"), TEXT("/Engine/BasicShapes/Sphere")},
		{TEXT("Game/Maps/Arena"), TEXT("/Game/Maps/Arena")},
		{TEXT("Game"), TEXT("/Game")},
		{TEXT("Props/Crate"), TEXT("/Game/Props/Crate")},
		{TEXT("Crate"), TEXT("/Game/Crate")},
		{TEXT("NoSuchMount/Thing"), TEXT("/Game/NoSuchMount/Thing")},
		{TEXT("etc/passwd"), TEXT("/Game/etc/passwd")},
		{TEXT("/Game/Engine/Thing"), TEXT("/Game/Engine/Thing")},
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Cases)
	{
		TestEqual(FString::Printf(TEXT("'%s' is rooted at its mount or /Game"), Case.Key), McpRootedContentPath(Case.Key), FString(Case.Value));
		// The shared sanitizer reads a value as the handlers do, so an asset path means one thing in every tool.
		TestEqual(FString::Printf(TEXT("the sanitizer agrees on '%s'"), Case.Key), SanitizeProjectRelativePath(Case.Key), FString(Case.Value));
	}
	TestEqual(TEXT("the canonicalizer roots the same way"),
		McpCanonicalizeContentPath(TEXT("Engine/BasicShapes/Sphere"), /*bAssumeGameRoot=*/true), FString(TEXT("/Engine/BasicShapes/Sphere")));
	TestTrue(TEXT("traversal stays refused"), SanitizeProjectRelativePath(TEXT("Game/../Secret")).IsEmpty());
	return true;
}

#endif
