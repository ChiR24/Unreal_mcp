// McpPathGateConsoleTests.cpp — console_command's reply as Team A (held to its folder and the open level's) and the owner
// get it: what the command printed itself (`output`), and the lines its run logged (`log`).

#include "Domains/Log/McpLogReaders.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Ui/McpUiPrivate.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireLog.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateConsoleTest, "EngineWire.PathGate.Console",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateConsole // named: a unity blob merges files, and anonymous helper names collide
{
struct FConsoleReply
{
	bool bRan = false;
	FString Output;
	FString Log;
};

// console_command Command as Caller (none: the owner's in-process call), its reply captured.
FConsoleReply Run(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& Command, const FString& RequestId)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("command"), Command);
	const FMcpCapturedResponse Captured = McpCaptureResponse(RequestId,
		[&]() { FMcpUiHandlerAccess::ConsoleCommand(Subsystem, RequestId, Payload, nullptr); }, false);
	FConsoleReply Reply;
	Reply.bRan = Captured.bCaptured && Captured.bSuccess;
	if (Captured.Result.IsValid())
	{
		Captured.Result->TryGetStringField(TEXT("output"), Reply.Output);
		Captured.Result->TryGetStringField(TEXT("log"), Reply.Log);
	}
	return Reply;
}
} // namespace McpPathGateConsole

// A string console variable holds the bare name of Team B's material (set by the owner, say): Team A reading it is not
// told that name in `output`, though it is told its own material's name there and the owner is told both, so a caller
// held to paths learns no other team's content from what a command prints, judged as the command's log lines are. A
// line EngineWire itself logs while the command runs (here the variable's change callback) stays in `log` for the owner,
// as console_command always quoted it, and for Team A as one of its own lines naming nothing outside its paths.
bool FMcpPathGateConsoleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateConsole;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	const UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Subsystem || !Open)
	{
		AddError(TEXT("No EngineWire subsystem, or no level open: a console command runs in a world."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FMcpCapabilityPrincipal OpenToA = Fixture.A;
	// The open level's own package, not its folder: a level at /Game/Main would give Team A all of /Game, Team B's included.
	OpenToA.AllowedPathPrefixes.Add(Open->GetOutermost()->GetName());
	const FString SecretName = TEXT("PM_ConsoleSecret") + Id;
	const FString MineName = TEXT("PM_ConsoleMine") + Id;
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, SecretName);
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, MineName);
	// One word each, so no other object in memory shares a word of the lines they make.
	const FString Name = TEXT("McpPathGateConsoleName") + Id;
	IConsoleVariable* Variable = IConsoleManager::Get().RegisterConsoleVariable(*Name, FString(), TEXT("A path gate test's name."), ECVF_Default);
	if (!TestNotNull(TEXT("the test's console variable is registered"), Variable))
	{
		return false;
	}

	Variable->Set(*SecretName, ECVF_SetByCode);
	const FConsoleReply SecretToA = Run(*Subsystem, &OpenToA, Name, TEXT("pathgate-console-secret-a-") + Id);
	const FConsoleReply SecretToOwner = Run(*Subsystem, nullptr, Name, TEXT("pathgate-console-secret-owner-") + Id);
	TestTrue(TEXT("Team A and the owner read the variable"), SecretToA.bRan && SecretToOwner.bRan);
	TestFalse(TEXT("Team A is not told Team B's material's name in output"), SecretToA.Output.Contains(SecretName));
	TestTrue(TEXT("the owner is"), SecretToOwner.Output.Contains(SecretName));

	Variable->Set(*MineName, ECVF_SetByCode);
	const FConsoleReply MineToA = Run(*Subsystem, &OpenToA, Name, TEXT("pathgate-console-mine-a-") + Id);
	TestTrue(TEXT("Team A is told its own material's name in output"), MineToA.bRan && MineToA.Output.Contains(MineName));

	const FString Tag = TEXT("McpConsoleOwnLine") + Id;
	Variable->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([Tag](IConsoleVariable* Changed)
	{
		UE_LOG(LogEngineWireSubsystem, Display, TEXT("%s set to %s"), *Tag, *Changed->GetString());
	}));
	const FConsoleReply SetByOwner = Run(*Subsystem, nullptr, Name + TEXT(" OwnerValue") + Id, TEXT("pathgate-console-set-owner-") + Id);
	const FConsoleReply SetByA = Run(*Subsystem, &OpenToA, Name + TEXT(" TeamAValue") + Id, TEXT("pathgate-console-set-a-") + Id);
	IConsoleManager::Get().UnregisterConsoleObject(Variable, false);
	TestTrue(TEXT("the owner's log keeps the line EngineWire logged while its command ran"), SetByOwner.bRan && SetByOwner.Log.Contains(Tag));
	TestTrue(TEXT("so does Team A's, its own line naming nothing outside its paths"), SetByA.bRan && SetByA.Log.Contains(Tag));
	return true;
}
#endif
