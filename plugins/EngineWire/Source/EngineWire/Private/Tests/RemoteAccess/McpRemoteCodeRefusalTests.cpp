// McpRemoteCodeRefusalTests.cpp — an app signed in from outside this machine never makes the editor compile or load
// native code: run_ubt and package_project refuse it before anything starts, and console_command refuses it Live Coding
// and Module commands. The same calls from this machine are not refused for that reason. Every call here names a
// target or platform the handler refuses, so a call that is let through still starts nothing.

#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/ConsoleCommand/McpConsolePolicy.generated.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"
#include "Domains/ConsoleCommand/McpConsoleRefusal.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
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

// describe_reflected_api's isConsoleFunction for each PlayerController function whose name holds Filter.
TMap<FString, bool> ConsoleFlags(UEngineWireSubsystem& Subsystem, const TCHAR* Filter)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("describe_reflected_api"));
	Body->SetStringField(TEXT("className"), TEXT("PlayerController"));
	Body->SetStringField(TEXT("filter"), Filter);
	const FString Id = TEXT("remote-code-refusal-describe");
	const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]() { Subsystem.RunHandlerInProcess(Id, TEXT("control_editor"), Body, nullptr); }, false);
	TMap<FString, bool> Flags;
	const TArray<TSharedPtr<FJsonValue>>* Functions = nullptr;
	if (Reply.bSuccess && Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("functions"), Functions))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Functions)
		{
			FString Name;
			bool bConsole = false;
			if (Each->AsObject()->TryGetStringField(TEXT("name"), Name) && Each->AsObject()->TryGetBoolField(TEXT("isConsoleFunction"), bConsole))
			{
				Flags.Add(Name, bConsole);
			}
		}
	}
	return Flags;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteCodeRefusalTest,
	"EngineWire.RemoteAccess.CodeRefusal.FromOutside",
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

// A command that runs text of its own as another console command (the player controller's ServerExec and SendToConsole,
// PlayerInput's SetBind) is held to the console's rules for that text, and a console function is not called by name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteForwardedCommandTest,
	"EngineWire.RemoteAccess.CodeRefusal.Forwarded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteForwardedCommandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteCodeRefusalTest;
	FString Forwarded;
	TestTrue(TEXT("SendToConsole hands on the rest of its line"), ConsoleCommandSecurity::ForwardedCommand(TEXT("SendToConsole stat fps"), Forwarded)
		&& Forwarded == TEXT("stat fps"));
	TestTrue(TEXT("one quoted word, without its quotes"), ConsoleCommandSecurity::ForwardedCommand(TEXT("serverexec \"py x\""), Forwarded)
		&& Forwarded == TEXT("py x"));
	TestTrue(TEXT("SetBind after its key"), ConsoleCommandSecurity::ForwardedCommand(TEXT("SetBind F1 Module load X"), Forwarded)
		&& Forwarded == TEXT("Module load X"));
	TestFalse(TEXT("a name that only starts like one hands on nothing"), ConsoleCommandSecurity::ForwardedCommand(TEXT("ServerExecute py"), Forwarded));

	const TCHAR* const Blocked[] = { TEXT("ServerExec exec cmds.txt"), TEXT("SendToConsole py print(1)"), TEXT("serverexec \"quit\""),
		TEXT("SetBind F1 exec cmds.txt"), TEXT("SendToConsole ServerExec crash") };
	for (const TCHAR* Command : Blocked)
	{
		TestTrue(FString::Printf(TEXT("'%s' is blocked"), Command), ConsoleCommandSecurity::IsBlockedCommand(Command));
	}
	const TCHAR* const Allowed[] = { TEXT("ServerExec stat fps"), TEXT("SendToConsole r.ScreenPercentage 100"), TEXT("SetBind F1 stat unit") };
	for (const TCHAR* Command : Allowed)
	{
		TestFalse(FString::Printf(TEXT("'%s' is not blocked"), Command), ConsoleCommandSecurity::IsBlockedCommand(Command));
	}
	FString Nested = TEXT("stat fps");
	for (int32 Each = 0; Each < McpGeneratedConsoleCommandPolicy::MAX_FORWARDS; ++Each)
	{
		Nested = FString(TEXT("ServerExec ")) + Nested;
	}
	TestFalse(TEXT("as many forwarders as the policy allows"), ConsoleCommandSecurity::IsBlockedCommand(Nested));
	TestTrue(TEXT("one more is refused"), ConsoleCommandSecurity::IsBlockedCommand(FString(TEXT("SendToConsole ")) + Nested));
	FString Deep;
	for (int32 Each = 0; Each < 100000; ++Each)
	{
		Deep += TEXT("serverexec ");
	}
	Deep += TEXT("stat fps");
	const double Start = FPlatformTime::Seconds();
	TestTrue(TEXT("a chain of 100,000 is refused"), ConsoleCommandSecurity::IsBlockedCommand(Deep));
	TestTrue(TEXT("at once"), FPlatformTime::Seconds() - Start < 1.0);
	const TCHAR* const Compiles[] = { TEXT("ServerExec Module load MyGame"), TEXT("SendToConsole LiveCoding.Compile"), TEXT("SetBind F2 livecoding") };
	const FMcpCapabilityPrincipal Remote = Caller(true);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Remote);
		for (const TCHAR* Command : Compiles)
		{
			TestEqual(FString::Printf(TEXT("'%s' is refused a remote app"), Command), ConsoleCode(Command), FString(TEXT("REMOTE_NOT_PERMITTED")));
		}
	}
	const FMcpCapabilityPrincipal Local = Caller(false);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Local);
		for (const TCHAR* Command : Compiles)
		{
			TestTrue(FString::Printf(TEXT("'%s' is not refused this machine"), Command), ConsoleCode(Command).IsEmpty());
		}
	}

	const UClass* Controller = APlayerController::StaticClass();
	TestFalse(TEXT("ServerExec is not called by name"), McpConsoleFunctionRefusal(Controller->FindFunctionByName(TEXT("ServerExec"))).IsEmpty());
	TestFalse(TEXT("nor SendToConsole"), McpConsoleFunctionRefusal(Controller->FindFunctionByName(TEXT("SendToConsole"))).IsEmpty());
	TestTrue(TEXT("a function that is no console command is"), McpConsoleFunctionRefusal(Controller->FindFunctionByName(TEXT("IsLocalController"))).IsEmpty());

	// describe_reflected_api says which functions those are, before a call is tried.
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Subsystem)
	{
		AddError(TEXT("No EngineWire subsystem."));
		return false;
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Local);
	const TMap<FString, bool> Flags = ConsoleFlags(*Subsystem, TEXT("ServerExec"));
	TestTrue(TEXT("describe_reflected_api marks ServerExec a console function"), Flags.Contains(TEXT("ServerExec")) && Flags.FindRef(TEXT("ServerExec")));
	TestTrue(TEXT("and not ServerExecRPC, a server call"), Flags.Contains(TEXT("ServerExecRPC")) && !Flags.FindRef(TEXT("ServerExecRPC")));
	return true;
}

#endif
