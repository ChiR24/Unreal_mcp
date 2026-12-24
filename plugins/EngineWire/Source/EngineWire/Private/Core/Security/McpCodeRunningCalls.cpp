// Copyright (c) 2025 EngineWire Contributors

#include "Core/Security/McpCodeRunningCalls.h"

#include "Domains/ConsoleCommand/McpConsoleRefusal.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "K2Node_CallFunction.h"
#include "UObject/Class.h"

namespace McpCodeRunningCalls
{
namespace
{
struct FCodeRunningFunction
{
	const TCHAR* Owner;
	const TCHAR* Name;
	// What the call does, as the refusal puts it after "which".
	const TCHAR* Does;
};

constexpr const TCHAR* RunsPython = TEXT("runs Python");
constexpr const TCHAR* RunsConsole = TEXT("runs any console command, Python's py among them,");
constexpr const TCHAR* SetsConsoleVariable = TEXT("sets any console variable, Live Coding's program path among them,");
constexpr const TCHAR* FillsPreset = TEXT("gives a preset the console variables a Level Sequence or a render sets from it,");
constexpr const TCHAR* OpensProgram = TEXT("opens a program or file");

// Matched by name: the plugins that hold most of them may be switched off in a project.
constexpr FCodeRunningFunction Functions[] = {
	{TEXT("PythonScriptLibrary"), TEXT("ExecutePythonCommand"), RunsPython},
	{TEXT("PythonScriptLibrary"), TEXT("ExecutePythonCommandEx"), RunsPython},
	{TEXT("PythonScriptLibrary"), TEXT("ExecutePythonScript"), RunsPython},
	{TEXT("PythonScriptLibrary"), TEXT("ForceEnablePythonAtRuntime"), RunsPython},
	{TEXT("KismetSystemLibrary"), TEXT("ExecuteConsoleCommand"), RunsConsole},
	{TEXT("KismetSystemLibrary"), TEXT("LaunchURL"), OpensProgram},
	{TEXT("KismetSystemLibrary"), TEXT("LaunchExternalUrl"), OpensProgram},
	{TEXT("ConsoleVariablesAsset"), TEXT("ExecuteSavedCommands"), RunsConsole},
	{TEXT("ConsoleVariablesAsset"), TEXT("ReplaceSavedCommands"), FillsPreset},
	{TEXT("ConsoleVariablesAsset"), TEXT("AddOrSetConsoleObjectSavedData"), FillsPreset},
	{TEXT("ConsoleVariablesAsset"), TEXT("CopyFrom"), FillsPreset},
	{TEXT("ConsoleVariablesAsset"), TEXT("AddFrom"), FillsPreset},
	{TEXT("ConsoleVariablesEditorFunctionLibrary"), TEXT("AddValidatedCommandToCurrentPreset"), RunsConsole},
	{TEXT("ConsoleVariablesEditorFunctionLibrary"), TEXT("LoadPresetIntoConsoleVariablesEditor"), RunsConsole},
	{TEXT("ConsoleVariablesEditorFunctionLibrary"), TEXT("SetConsoleVariableByName_Bool"), SetsConsoleVariable},
	{TEXT("ConsoleVariablesEditorFunctionLibrary"), TEXT("SetConsoleVariableByName_Float"), SetsConsoleVariable},
	{TEXT("ConsoleVariablesEditorFunctionLibrary"), TEXT("SetConsoleVariableByName_Int"), SetsConsoleVariable},
	{TEXT("ConsoleVariablesEditorFunctionLibrary"), TEXT("SetConsoleVariableByName_String"), SetsConsoleVariable},
	{TEXT("MovieSceneCVarSection"), TEXT("SetFromString"), SetsConsoleVariable},
	{TEXT("ToolsetRegistry"), TEXT("ExecuteTool"), TEXT("runs any tool registered for AI assistants, outside this editor's rules,")},
};

const FCodeRunningFunction* Find(const UFunction* Function)
{
	const UClass* Owner = Function ? Function->GetOwnerClass() : nullptr;
	if (!Owner)
	{
		return nullptr;
	}
	for (const FCodeRunningFunction& Each : Functions)
	{
		if (Function->GetFName() == Each.Name && Owner->GetFName() == Each.Owner)
		{
			return &Each;
		}
	}
	return nullptr;
}

// Python's Execute Python Script node (PythonScriptPluginUncookedOnly), or a node class made from it.
bool IsPythonScriptNode(const UEdGraphNode* Node)
{
	for (const UClass* Class = Node ? Node->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
	{
		if (Class->GetFName() == TEXT("K2Node_ExecutePythonScript"))
		{
			return true;
		}
	}
	return false;
}

// What the node runs and its name, for the refusal; false when it runs no code.
bool Describe(const UEdGraphNode* Node, FString& OutName, FString& OutDoes)
{
	if (IsPythonScriptNode(Node))
	{
		OutName = TEXT("Execute Python Script");
		OutDoes = RunsPython;
		return true;
	}
	const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
	const UFunction* Function = Call ? Call->GetTargetFunction() : nullptr;
	const FCodeRunningFunction* Found = Find(Function);
	if (!Found)
	{
		return false;
	}
	OutName = FString::Printf(TEXT("%s.%s"), Found->Owner, Found->Name);
	OutDoes = Found->Does;
	return true;
}

// Why the active caller may not Act (a phrase after "cannot"), with the code; false when it may run code.
bool RefuseAct(const FString& Act, FString& OutWhy, FString& OutCode)
{
	if (ActiveCallerMayRunCode())
	{
		return false;
	}
	if (McpCapabilityPrincipal::ActiveRequestIsRemote())
	{
		OutCode = TEXT("REMOTE_NOT_PERMITTED");
		OutWhy = FString::Printf(TEXT("An app signed in from outside this machine cannot %s. Nothing was changed."), *Act);
	}
	else if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		OutCode = McpAuthorizationCodes::PathNotPermitted;
		OutWhy = FString::Printf(TEXT("A caller held to paths cannot %s: that code reaches every package and file the editor can. "
			"Nothing was changed."), *Act);
	}
	else
	{
		OutCode = McpAuthorizationCodes::ScopeNotGranted;
		OutWhy = FString::Printf(TEXT("Without the destructive scope a caller cannot %s, as it cannot run that code directly. "
			"Nothing was changed."), *Act);
	}
	return true;
}
} // namespace

bool IsCodeRunningFunction(const UFunction* Function)
{
	return Find(Function) != nullptr;
}

bool IsCodeRunningNode(const UEdGraphNode* Node)
{
	FString Name, Does;
	return Describe(Node, Name, Does);
}

bool ActiveCallerMayRunCode()
{
	return !McpCapabilityPrincipal::ActiveRequestIsRemote() && !McpCapabilityPrincipal::ActiveRequestIsPathRestricted()
		&& McpCapabilityPrincipal::ActiveRequestHoldsScope(EMcpCapabilityScope::Destructive);
}

bool Refuse(const UEdGraphNode* Node, FString& OutWhy, FString& OutCode)
{
	FString Name, Does;
	return Describe(Node, Name, Does) && RefuseAct(FString::Printf(TEXT("place, point or wire a call to %s, which %s on this "
		"computer whenever the Blueprint runs (a construction script as soon as its actor is placed)"), *Name, *Does), OutWhy, OutCode);
}

bool RefuseSetting(const FString& Section, const FString& Key, FString& OutWhy, FString& OutCode)
{
	if (Section.Contains(TEXT("PythonScriptPlugin")))
	{
		return RefuseAct(FString::Printf(TEXT("change %s in Python's settings, which choose the Python the editor runs (startup "
			"scripts, script folders, remote execution)"), *Key), OutWhy, OutCode);
	}
	if (McpNativeCodeConsoleRefusal(Key, OutCode).IsEmpty())
	{
		return false;
	}
	OutWhy = FString::Printf(TEXT("%s cannot set %s, as it cannot from the console: Live Coding starts the program it names "
		"and compiles C++, and Module loads native code. Nothing was changed."), McpCapabilityPrincipal::ActiveRequestIsRemote()
		? TEXT("An app signed in from outside this machine") : TEXT("A caller held to paths"), *Key);
	return true;
}

bool RefuseInput(const UEdGraphPin* Pin, FString& OutWhy, FString& OutCode)
{
	return Pin && Pin->Direction == EGPD_Input && Refuse(Pin->GetOwningNode(), OutWhy, OutCode);
}

bool RefuseMade(const TArray<UEdGraphNode*>& Made, FString& OutWhy, FString& OutCode, const UEdGraphNode*& OutMade)
{
	for (const UEdGraphNode* Node : Made)
	{
		bool bRefused = Refuse(Node, OutWhy, OutCode);
		for (const UEdGraphPin* Pin : Node && !bRefused ? Node->Pins : TArray<UEdGraphPin*>())
		{
			for (const UEdGraphPin* To : Pin ? Pin->LinkedTo : TArray<UEdGraphPin*>())
			{
				bRefused = bRefused || RefuseInput(To, OutWhy, OutCode);
			}
		}
		if (bRefused)
		{
			OutMade = Node;
			return true;
		}
	}
	return false;
}
} // namespace McpCodeRunningCalls
