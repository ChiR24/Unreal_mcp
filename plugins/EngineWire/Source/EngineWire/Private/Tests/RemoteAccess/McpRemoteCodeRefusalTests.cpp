// McpRemoteCodeRefusalTests.cpp — an app signed in from outside this machine never makes the editor compile or load
// native code: run_ubt and package_project refuse it before anything starts, and console_command refuses it Live Coding
// and Module commands. The same calls from this machine are not refused for that reason. Every call here names a
// target or platform the handler refuses, so a call that is let through still starts nothing.

#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/ConsoleCommand/McpConsoleRefusal.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"

namespace McpRemoteCodeRefusalTest
{
FMcpCapabilityPrincipal Caller(bool bRemote)
{
	FMcpCapabilityPrincipal Principal;
	Principal.Identity = bRemote ? TEXT("oauth:code-refusal-test") : TEXT("scoped:code-refusal-test");
	Principal.Scopes = { EMcpCapabilityScope::Read, EMcpCapabilityScope::Write, EMcpCapabilityScope::Destructive };
	Principal.bAuthenticated = true;
	Principal.bRemote = bRemote;
	return Principal;
}

// run_ubt for a target name UBT would never be given.
FMcpCapturedResponse RunUbt(UEngineWireSubsystem* Subsystem)
{
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("target"), TEXT("No target!"));
	const FString Id = TEXT("remote-code-refusal-run-ubt");
	return McpCaptureResponse(Id, [&]() { McpSystemControlHandlers::HandleRunUbt(Subsystem, Id, Payload, nullptr); }, false);
}

// package_project for a platform the Automation Tool would never be given.
FMcpCapturedResponse PackageProject(UEngineWireSubsystem* Subsystem)
{
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("platform"), TEXT("NoPlatform"));
	const FString Id = TEXT("remote-code-refusal-package");
	return McpCaptureResponse(Id, [&]() { McpSystemControlHandlers::HandlePackageProject(Subsystem, Id, Payload, nullptr); }, false);
}

FString ConsoleCode(const TCHAR* Command)
{
	FString Why, Code;
	McpConsoleRefusal(Command, Why, Code);
	return Code;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteCodeRefusalTest,
	"EngineWire.RemoteAccess.CodeRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteCodeRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteCodeRefusalTest;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Subsystem)
	{
		AddError(TEXT("No EngineWire subsystem."));
		return false;
	}
	const FString Refused = TEXT("REMOTE_NOT_PERMITTED");
	const TCHAR* const Compiles[] = { TEXT("LiveCoding.Compile"), TEXT("livecoding"), TEXT("  LiveCoding.ConsolePath C:/Tools/x.exe"),
		TEXT("Module Recompile MyGame"), TEXT("module load MyGame") };
	const TCHAR* const Others[] = { TEXT("stat fps"), TEXT("r.ScreenPercentage 100"), TEXT("ModuleList"), TEXT("LiveCodingLog") };

	const FMcpCapabilityPrincipal Remote = Caller(true);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Remote);
		const FMcpCapturedResponse Ubt = RunUbt(Subsystem);
		TestTrue(TEXT("run_ubt answers a remote app"), Ubt.bCaptured && !Ubt.bSuccess);
		TestEqual(TEXT("run_ubt refuses a remote app before its arguments"), Ubt.ErrorCode, Refused);
		const FMcpCapturedResponse Package = PackageProject(Subsystem);
		TestTrue(TEXT("package_project answers a remote app"), Package.bCaptured && !Package.bSuccess);
		TestEqual(TEXT("package_project refuses a remote app before its arguments"), Package.ErrorCode, Refused);
		for (const TCHAR* Command : Compiles)
		{
			TestEqual(FString::Printf(TEXT("'%s' is refused a remote app"), Command), ConsoleCode(Command), Refused);
		}
		for (const TCHAR* Command : Others)
		{
			TestNotEqual(FString::Printf(TEXT("'%s' is not refused a remote app for compiling"), Command), ConsoleCode(Command), Refused);
		}
	}

	const FMcpCapabilityPrincipal Local = Caller(false);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Local);
		const FMcpCapturedResponse Ubt = RunUbt(Subsystem);
		TestTrue(TEXT("run_ubt from this machine reaches its arguments"), Ubt.bCaptured && Ubt.ErrorCode == TEXT("INVALID_ARGUMENT"));
		const FMcpCapturedResponse Package = PackageProject(Subsystem);
		TestTrue(TEXT("package_project from this machine reaches its arguments"), Package.bCaptured && !Package.bSuccess
			&& Package.ErrorCode != Refused);
		for (const TCHAR* Command : Compiles)
		{
			TestNotEqual(FString::Printf(TEXT("'%s' is not refused this machine for compiling"), Command), ConsoleCode(Command), Refused);
		}
	}
	return true;
}

#endif
