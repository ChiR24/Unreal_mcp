// McpPathGateConsoleTests.cpp — console_command's reply as Team A (held to its folder and the open level's) and the owner
// get it: what the command printed itself (`output`), and the lines its run logged (`log`).

#include "Domains/Log/McpLogReaders.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/ConsoleCommand/McpConsoleNamedSetting.h"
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateConsoleVariablesTest, "EngineWire.PathGate.ConsoleVariables",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateConsole // named: a unity blob merges files, and anonymous helper names collide
{
struct FConsoleReply
{
	bool bRan = false;
	FString Code;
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
	Reply.Code = Captured.ErrorCode;
	if (Captured.Result.IsValid())
	{
		Captured.Result->TryGetStringField(TEXT("output"), Reply.Output);
		Captured.Result->TryGetStringField(TEXT("log"), Reply.Log);
	}
	return Reply;
}

// configure_display's SubAction (set_cvar, set_quality) as Caller, its reply captured.
FMcpCapturedResponse Display(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& SubAction,
                             const TSharedPtr<FJsonObject>& Payload, const FString& RequestId)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(RequestId,
		[&]() { McpUiHandlers::HandleSystemExtrasAction(Subsystem, RequestId, SubAction, Payload, nullptr); }, false);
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
	// Team A sets a variable only as a display setting an action names (McpConsoleNamedSetting.h): this one stands in.
	const FString SetForA = Name + TEXT(" TeamAValue") + Id;
	const FMcpConsoleNamedSetting Named(SetForA);
	const FConsoleReply SetByA = Run(*Subsystem, &OpenToA, SetForA, TEXT("pathgate-console-set-a-") + Id);
	IConsoleManager::Get().UnregisterConsoleObject(Variable, false);
	TestTrue(TEXT("the owner's log keeps the line EngineWire logged while its command ran"), SetByOwner.bRan && SetByOwner.Log.Contains(Tag));
	TestTrue(TEXT("so does Team A's, its own line naming nothing outside its paths"), SetByA.bRan && SetByA.Log.Contains(Tag));
	return true;
}

// Team A (held to its folder) reads any console variable but sets none by the name it gives, through console_command or
// configure_display's set_cvar: a variable is every caller's setting, and some name the files, programs or hosts the
// editor then uses (a GPU dump folder, the RenderDoc library). The console sets one whenever text follows its name
// unless that text is ?, so "?x" and "\"\"" set it too. A display setting configure_display names itself (a quality group)
// stays Team A's to change, as the variable it gives stays the owner's to set.
bool FMcpPathGateConsoleVariablesTest::RunTest(const FString& Parameters)
{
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
	// A held caller's command runs only in a world it may see: Team A is given the open level's own package, as the
	// Console test gives it, so what refuses its sets below is the variable rule, and its reads run.
	FMcpCapabilityPrincipal OpenToA = Fixture.A;
	OpenToA.AllowedPathPrefixes.Add(Open->GetOutermost()->GetName());
	const FString Name = TEXT("McpPathGateConsoleSetting") + Id;
	IConsoleVariable* Variable = IConsoleManager::Get().RegisterConsoleVariable(*Name, FString(TEXT("Start")), TEXT("A path gate test's setting."), ECVF_Default);
	if (!TestNotNull(TEXT("the test's console variable is registered"), Variable))
	{
		return false;
	}
	const auto Refused = [&](const FString& Command, const TCHAR* What)
	{
		const FConsoleReply Reply = Run(*Subsystem, &OpenToA, Command, TEXT("pathgate-cvar-a-") + FGuid::NewGuid().ToString());
		TestTrue(What, !Reply.bRan && Reply.Code == TEXT("PATH_NOT_PERMITTED") && Variable->GetString() == TEXT("Start"));
	};
	Refused(Name + TEXT(" /tmp/TeamA") + Id, TEXT("Team A's console_command that sets a variable is refused, the variable unchanged"));
	Refused(Name + TEXT(" ?x"), TEXT("so is one whose value only starts with ?"));
	Refused(Name + TEXT(" \"\""), TEXT("and one that sets it to nothing"));
	const TSharedPtr<FJsonObject> SetCvar = MakeShared<FJsonObject>();
	SetCvar->SetStringField(TEXT("name"), Name);
	SetCvar->SetStringField(TEXT("value"), TEXT("TeamA") + Id);
	const FMcpCapturedResponse ByDisplay = Display(*Subsystem, &OpenToA, TEXT("set_cvar"), SetCvar, TEXT("pathgate-cvar-display-a-") + Id);
	TestTrue(TEXT("Team A's configure_display set_cvar is refused, the variable unchanged"),
		ByDisplay.bCaptured && !ByDisplay.bSuccess && ByDisplay.ErrorCode == TEXT("PATH_NOT_PERMITTED") && Variable->GetString() == TEXT("Start"));
	{
		// A command an action named is Team A's to run, word for word: another beside it is not.
		const FMcpConsoleNamedSetting Other(Name + TEXT(" Named"));
		Refused(Name + TEXT(" NotNamed"), TEXT("a command no running action named is refused while another is named"));
	}

	const FConsoleReply Read = Run(*Subsystem, &OpenToA, Name, TEXT("pathgate-cvar-read-a-") + Id);
	const FConsoleReply Help = Run(*Subsystem, &OpenToA, Name + TEXT(" ?"), TEXT("pathgate-cvar-help-a-") + Id);
	TestTrue(TEXT("positive control: Team A reads the variable, by name and with ?"), Read.bRan && Read.Output.Contains(TEXT("Start")) && Help.bRan);
	const FConsoleReply ByOwner = Run(*Subsystem, nullptr, Name + TEXT(" Owner") + Id, TEXT("pathgate-cvar-owner-") + Id);
	TestTrue(TEXT("positive control: the owner sets it"), ByOwner.bRan && Variable->GetString() == TEXT("Owner") + Id);
	IConsoleManager::Get().UnregisterConsoleObject(Variable, false);
	// The console sets a read-only variable for nobody, and says only "is read only!": such a set is refused by its name.
	const IConsoleVariable* Static = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowStaticLighting"));
	if (Static && Static->TestFlags(ECVF_ReadOnly))
	{
		const FConsoleReply ReadOnly = Run(*Subsystem, nullptr, TEXT("r.AllowStaticLighting ?1"), TEXT("pathgate-cvar-readonly-") + Id);
		TestEqual(TEXT("a value that only starts with ? sets a read-only variable too, so it is refused as one"), ReadOnly.Code, FString(TEXT("CVAR_READ_ONLY")));
	}

	IConsoleVariable* Shadow = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.ShadowQuality"));
	if (TestNotNull(TEXT("the engine has its shadow quality group"), Shadow))
	{
		const int32 Was = Shadow->GetInt();
		const int32 Other = Was == 2 ? 1 : 2;
		const TSharedPtr<FJsonObject> Quality = MakeShared<FJsonObject>();
		Quality->SetStringField(TEXT("category"), TEXT("shadow"));
		Quality->SetNumberField(TEXT("level"), Other);
		const FMcpCapturedResponse ByA = Display(*Subsystem, &OpenToA, TEXT("set_quality"), Quality, TEXT("pathgate-cvar-quality-a-") + Id);
		TestTrue(TEXT("positive control: Team A changes a quality group through configure_display"), ByA.bSuccess && Shadow->GetInt() == Other);
		Shadow->Set(Was, ECVF_SetByConsole);
	}
	return true;
}
#endif
