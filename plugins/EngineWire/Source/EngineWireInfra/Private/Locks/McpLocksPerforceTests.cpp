// Copyright (c) 2025 EngineWire Contributors

#include "Locks/McpLocks.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLocksTimeLimitTest, "EngineWire.Infra.Locks.TimeLimit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The p4 commands run under RunWithTimeLimit: a command that does not end in time (a Perforce server that does not
// answer) is ended at the limit instead of holding its caller for the network's own timeout.
bool FMcpLocksTimeLimitTest::RunTest(const FString& Parameters)
{
#if PLATFORM_WINDOWS
	const FString Shell = FPlatformMisc::GetEnvironmentVariable(TEXT("ComSpec"));
	const FString Quick = TEXT("/c echo answered");
	const FString Slow = TEXT("/c ping -n 30 127.0.0.1");
#else
	const FString Shell = TEXT("/bin/sh");
	const FString Quick = TEXT("-c \"echo answered\"");
	const FString Slow = TEXT("-c \"sleep 30\"");
#endif
	FString Out;
	int32 Code = -1;
	TestTrue(TEXT("a command that ends in time"), McpLocks::RunWithTimeLimit(Shell, Quick, 20.0, Out, Code));
	TestEqual(TEXT("answers its exit code"), Code, 0);
	TestTrue(TEXT("and its output"), Out.Contains(TEXT("answered")));

	Out.Reset();
	const double Started = FPlatformTime::Seconds();
	TestFalse(TEXT("a command still running at the limit is ended"), McpLocks::RunWithTimeLimit(Shell, Slow, 0.5, Out, Code));
	TestTrue(TEXT("at the limit, not when it would have ended"), FPlatformTime::Seconds() - Started < 10.0);
	TestEqual(TEXT("with no exit code"), Code, -1);
	return true;
}
#endif
