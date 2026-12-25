#pragma once
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// A test that resets process-wide state must not run in an interactive editor, even via Session Frontend.
inline bool McpIsolatedTestHost()
{
    return FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("EngineWireIsolatedTests"));
}
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
inline bool McpRequireIsolatedTest(FAutomationTestBase& Test)
{
    if (McpIsolatedTestHost()) return true;
    Test.AddError(TEXT("This test resets shared state. Use a disposable project with -unattended -EngineWireIsolatedTests."));
    return false;
}
#endif
