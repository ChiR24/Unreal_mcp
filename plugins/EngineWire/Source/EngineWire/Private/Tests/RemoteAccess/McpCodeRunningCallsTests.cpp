// McpCodeRunningCallsTests.cpp — a Blueprint call that runs code of the caller's choosing (Execute Console Command,
// Launch URL, Launch External Url, Python's Execute Python Command, a console variable section's Set From String) is held to the rule for running that code directly: an app signed in
// from outside this machine, a caller held to paths and a caller without the Destructive scope are refused it, each
// with its own code; a caller on this machine with that scope, and the editor's own work, are not. Other calls are
// never refused, and only a node's inputs count as feeding it. Python's settings are held to the same rule, and a remote
// app may not set Live Coding's console variables through a settings write either.

#include "Core/Security/McpCodeRunningCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

namespace McpCodeRunningCallsTest
{
FMcpCapabilityPrincipal Caller(bool bRemote, TArray<EMcpCapabilityScope> Scopes, bool bPathLimited = false)
{
	FMcpCapabilityPrincipal Principal;
	Principal.Identity = bRemote ? TEXT("oauth:code-running-test") : TEXT("scoped:code-running-test");
	Principal.Scopes = MoveTemp(Scopes);
	Principal.bAuthenticated = true;
	Principal.bRemote = bRemote;
	if (bPathLimited)
	{
		Principal.AllowedPathPrefixes = { TEXT("/Game/TeamA") };
	}
	return Principal;
}

UK2Node_CallFunction* Call(UEdGraph& Graph, const UFunction* Function)
{
	FGraphNodeCreator<UK2Node_CallFunction> Creator(Graph);
	UK2Node_CallFunction* Node = Creator.CreateNode();
	Node->SetFromFunction(Function);
	Creator.Finalize();
	return Node;
}

// The code Refuse gives Node under Principal (null: no request active); empty when it is let through.
FString Code(const FMcpCapabilityPrincipal* Principal, const UEdGraphNode* Node)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Principal);
	FString Why, Refused;
	return McpCodeRunningCalls::Refuse(Node, Why, Refused) ? Refused : FString();
}

FString SettingCode(const FMcpCapabilityPrincipal& Principal, const TCHAR* Section, const TCHAR* Key)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
	FString Why, Refused;
	return McpCodeRunningCalls::RefuseSetting(Section, Key, Why, Refused) ? Refused : FString();
}

FString InputCode(const FMcpCapabilityPrincipal& Principal, const UEdGraphPin* Pin)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Principal);
	FString Why, Refused;
	return McpCodeRunningCalls::RefuseInput(Pin, Why, Refused) ? Refused : FString();
}
} // namespace McpCodeRunningCallsTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCodeRunningCallsTest,
	"EngineWire.RemoteAccess.CodeRunningCalls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCodeRunningCallsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpCodeRunningCallsTest;
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpCodeRunningCalls_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_McpCodeRunning"), BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
	if (!TestNotNull(TEXT("an actor Blueprint with an event graph"), Events))
	{
		return false;
	}
	const UClass* System = UKismetSystemLibrary::StaticClass();
	UK2Node_CallFunction* Console = Call(*Events, System->FindFunctionByName(TEXT("ExecuteConsoleCommand")));
	UK2Node_CallFunction* Launch = Call(*Events, System->FindFunctionByName(TEXT("LaunchURL")));
	UK2Node_CallFunction* Print = Call(*Events, System->FindFunctionByName(TEXT("PrintString")));
	UK2Node_CallFunction* After = Call(*Events, System->FindFunctionByName(TEXT("PrintString")));
	UK2Node_CallFunction* External = Call(*Events, System->FindFunctionByName(TEXT("LaunchExternalUrl")));
	const UClass* PythonLibrary = FindObject<UClass>(nullptr, TEXT("/Script/PythonScriptPlugin.PythonScriptLibrary"));
	UK2Node_CallFunction* Python = PythonLibrary ? Call(*Events, PythonLibrary->FindFunctionByName(TEXT("ExecutePythonCommand"))) : nullptr;
	const UClass* VariableSection = FindObject<UClass>(nullptr, TEXT("/Script/MovieSceneTracks.MovieSceneCVarSection"));
	UFunction* NameVariables = VariableSection ? VariableSection->FindFunctionByName(TEXT("SetFromString")) : nullptr;
	UK2Node_CallFunction* Variables = NameVariables ? Call(*Events, NameVariables) : nullptr;
	const UClass* VariablePreset = FindObject<UClass>(nullptr, TEXT("/Script/ConsoleVariablesEditorRuntime.ConsoleVariablesAsset"));
	const auto FillPreset = [&Events, VariablePreset](const TCHAR* Name)
	{
		UFunction* Function = VariablePreset ? VariablePreset->FindFunctionByName(Name) : nullptr;
		return Function ? Call(*Events, Function) : nullptr;
	};
	UK2Node_CallFunction* Replace = FillPreset(TEXT("ReplaceSavedCommands"));
	UK2Node_CallFunction* AddOne = FillPreset(TEXT("AddOrSetConsoleObjectSavedData"));
	UK2Node_CallFunction* CopyAll = FillPreset(TEXT("CopyFrom"));
	UK2Node_CallFunction* AddAll = FillPreset(TEXT("AddFrom"));

	TestTrue(TEXT("Execute Console Command runs code"), McpCodeRunningCalls::IsCodeRunningNode(Console));
	TestTrue(TEXT("Launch URL runs code"), McpCodeRunningCalls::IsCodeRunningNode(Launch));
	TestFalse(TEXT("Print String runs no code"), McpCodeRunningCalls::IsCodeRunningNode(Print));
	if (Python)
	{
		TestTrue(TEXT("Execute Python Command runs code"), McpCodeRunningCalls::IsCodeRunningNode(Python));
	}

	using EScope = EMcpCapabilityScope;
	const FMcpCapabilityPrincipal Remote = Caller(true, { EScope::Read, EScope::Write, EScope::Destructive });
	const FMcpCapabilityPrincipal RemoteAdmin = Caller(true, { EScope::Admin });
	const FMcpCapabilityPrincipal PathLimited = Caller(false, { EScope::Read, EScope::Write, EScope::Destructive }, true);
	const FMcpCapabilityPrincipal WriteOnly = Caller(false, { EScope::Read, EScope::Write });
	const FMcpCapabilityPrincipal Local = Caller(false, { EScope::Read, EScope::Write, EScope::Destructive });
	const FMcpCapabilityPrincipal LocalAdmin = Caller(false, { EScope::Admin });
	const FString RemoteCode = TEXT("REMOTE_NOT_PERMITTED");
	const FString PathCode = McpAuthorizationCodes::PathNotPermitted;
	const FString ScopeCode = McpAuthorizationCodes::ScopeNotGranted;

	for (const UK2Node_CallFunction* Node : { Console, Launch, External, Python, Variables, Replace, AddOne, CopyAll, AddAll })
	{
		if (!Node)
		{
			continue;
		}
		const FString Name = Node->GetTargetFunction()->GetName();
		TestEqual(*FString::Printf(TEXT("%s: a remote app is refused"), *Name), Code(&Remote, Node), RemoteCode);
		TestEqual(*FString::Printf(TEXT("%s: a remote app is refused even with admin"), *Name), Code(&RemoteAdmin, Node), RemoteCode);
		TestEqual(*FString::Printf(TEXT("%s: a caller held to paths is refused"), *Name), Code(&PathLimited, Node), PathCode);
		TestEqual(*FString::Printf(TEXT("%s: a caller without Destructive is refused"), *Name), Code(&WriteOnly, Node), ScopeCode);
		TestEqual(*FString::Printf(TEXT("%s: a local caller with Destructive may"), *Name), Code(&Local, Node), FString());
		TestEqual(*FString::Printf(TEXT("%s: a local admin may"), *Name), Code(&LocalAdmin, Node), FString());
		TestEqual(*FString::Printf(TEXT("%s: the editor's own work may"), *Name), Code(nullptr, Node), FString());
	}
	TestEqual(TEXT("Print String is never refused, even to a remote app"), Code(&Remote, Print), FString());
	TestEqual(TEXT("nothing to refuse for no node"), Code(&Remote, nullptr), FString());

	FString Why, Refused;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Remote);
		McpCodeRunningCalls::Refuse(Console, Why, Refused);
	}
	TestTrue(TEXT("the refusal names the call"), Why.Contains(TEXT("ExecuteConsoleCommand")));
	TestTrue(TEXT("the refusal says nothing was changed"), Why.Contains(TEXT("Nothing was changed")));

	UEdGraphPin* Command = Console->FindPin(TEXT("Command"));
	UEdGraphPin* Then = Console->GetThenPin();
	UEdGraphPin* PrintText = Print->FindPin(TEXT("InString"));
	if (TestNotNull(TEXT("Execute Console Command has its Command input"), Command) && TestNotNull(TEXT("and its then output"), Then)
		&& TestNotNull(TEXT("Print String has its text input"), PrintText))
	{
		TestEqual(TEXT("a value or wire into the command is refused"), InputCode(Remote, Command), RemoteCode);
		TestEqual(TEXT("the call's exec input counts as feeding it"), InputCode(Remote, Console->GetExecPin()), RemoteCode);
		TestEqual(TEXT("its output does not"), InputCode(Remote, Then), FString());
		TestEqual(TEXT("another node's input does not"), InputCode(Remote, PrintText), FString());
		TestEqual(TEXT("a local caller with Destructive may feed it"), InputCode(Local, Command), FString());
	}

	// Settings that choose code the editor runs: Python's own, and the console variables the console refuses a remote app.
	const TCHAR* const PythonSettings = TEXT("/Script/PythonScriptPlugin.PythonScriptPluginSettings");
	TestEqual(TEXT("Python's startup scripts: a remote app is refused"), SettingCode(Remote, PythonSettings, TEXT("StartupScripts")), RemoteCode);
	TestEqual(TEXT("Python's remote execution: a caller held to paths is refused"), SettingCode(PathLimited, PythonSettings, TEXT("bRemoteExecution")), PathCode);
	TestEqual(TEXT("Python's script folders: a caller without Destructive is refused"), SettingCode(WriteOnly, PythonSettings, TEXT("AdditionalPaths")), ScopeCode);
	TestEqual(TEXT("Python's settings: a local caller with Destructive may"), SettingCode(Local, PythonSettings, TEXT("StartupScripts")), FString());
	TestEqual(TEXT("Live Coding's program in [ConsoleVariables]: a remote app is refused"), SettingCode(Remote, TEXT("ConsoleVariables"), TEXT("LiveCoding.ConsolePath")), RemoteCode);
	TestEqual(TEXT("Live Coding's program: a local caller may"), SettingCode(WriteOnly, TEXT("ConsoleVariables"), TEXT("LiveCoding.ConsolePath")), FString());
	TestEqual(TEXT("a rendering setting: a remote app may"), SettingCode(Remote, TEXT("/Script/Engine.RendererSettings"), TEXT("r.ScreenPercentage")), FString());

	// One edit's new nodes: a node wired into the call's inputs feeds it; a node it leads to does not.
	if (Print->GetThenPin() && Then && After->GetExecPin())
	{
		Print->GetThenPin()->MakeLinkTo(Console->GetExecPin());
		Then->MakeLinkTo(After->GetExecPin());
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Remote);
		const UEdGraphNode* Brought = nullptr;
		TestTrue(TEXT("a new node wired into the call is refused"), McpCodeRunningCalls::RefuseMade({ After, Print }, Why, Refused, Brought));
		TestEqual(TEXT("and named as the node that fed it"), Brought, static_cast<const UEdGraphNode*>(Print));
		TestFalse(TEXT("a new node the call leads to is not"), McpCodeRunningCalls::RefuseMade({ After }, Why, Refused, Brought));
		TestTrue(TEXT("the call itself among the new nodes is"), McpCodeRunningCalls::RefuseMade({ After, Console }, Why, Refused, Brought));
	}

	McpLetGoBlueprint(Blueprint);
	Package->MarkAsGarbage();
	return true;
}
#endif
