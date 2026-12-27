// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Execute/McpNativeGatewayReceipt.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLoopGuardTest, "EngineWire.Gateway.LoopGuard", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A script that includes a file is the same call after each repair of the file. Its three errors were three different ones, and the
// fourth try, the right one, was refused unread.
bool FMcpLoopGuardTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedPtr<FMcpPageOwner> Call = MakeShared<FMcpPageOwner>();
	Call->Principal = TEXT("test:loop-guard");
	Call->Fingerprint = TEXT("one call");
	const auto Fails = [&Call](const TCHAR* Words) { McpLoopGuardNote(Call, false, TEXT("CODE_INVALID"), Words); };
	Fails(TEXT("Line 9: EngineOn"));
	Fails(TEXT("Line 10: Rotor"));
	Fails(TEXT("Line 7: ApplyMove"));
	TestTrue(TEXT("three errors, each another, are no loop"), McpLoopGuardRefusal(Call).IsEmpty());
	Fails(TEXT("Line 7: ApplyMove"));
	Fails(TEXT("Line 7: ApplyMove"));
	TestTrue(TEXT("the same one three times is"), McpLoopGuardRefusal(Call).Contains(TEXT("CODE_INVALID")));
	McpLoopGuardNote(Call, true, FString(), FString());
	TestTrue(TEXT("a success ends it"), McpLoopGuardRefusal(Call).IsEmpty());
	return true;
}
#endif
