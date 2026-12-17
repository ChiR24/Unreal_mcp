// Copyright (c) 2025 EngineWire Contributors
//
// Blueprint calls that make the editor run code of the caller's choosing on this computer: Python (Execute Python
// Command, its advanced form, Execute Python Script and its node, Force Enable Python At Runtime), a console command or
// variable (Execute Console Command, whose text can be "py ..." or any command console_command refuses, and the Console
// Variables Editor's calls that run or set them, and Set From String of a Level Sequence's console variable section, which
// names what the sequence sets while it plays), a program or file (Launch URL, Launch External Url) and the AI
// assistant toolsets (Execute Tool). A Blueprint holding one runs that code whenever the Blueprint runs, a construction
// script as soon as its actor is placed. So placing such a call, pointing a node at one, or giving one its inputs (a value or a wire) takes
// what running that code directly takes, as execute_python does: a caller on this machine, not held to paths, with the
// Destructive scope.
#pragma once

#include "CoreMinimal.h"

class UEdGraphNode;
class UEdGraphPin;
class UFunction;

namespace McpCodeRunningCalls
{
// Whether Function is one of them.
bool IsCodeRunningFunction(const UFunction* Function);

// Whether Node calls one of them, or is Python's own Execute Python Script node.
bool IsCodeRunningNode(const UEdGraphNode* Node);

// Whether the active caller may place such a call: true with no request active (the editor's own work).
bool ActiveCallerMayRunCode();

// Why the active caller may not place, point or feed Node, with the error code (REMOTE_NOT_PERMITTED,
// PATH_NOT_PERMITTED or SCOPE_NOT_GRANTED); false when Node runs no code or the caller may.
bool Refuse(const UEdGraphNode* Node, FString& OutWhy, FString& OutCode);

// The same for a wire or a value given to Pin: refused only for an input of such a node.
bool RefuseInput(const UEdGraphPin* Pin, FString& OutWhy, FString& OutCode);

// Why the active caller may not write Key in a settings Section (a class path, or an ini section without brackets): Python's
// own settings choose the Python the editor runs (startup scripts, script folders, remote execution), so they take what
// running Python takes; and an app signed in from outside may not set a Live Coding or Module console variable here, as it
// may not from the console.
bool RefuseSetting(const FString& Section, const FString& Key, FString& OutWhy, FString& OutCode);

// The same for the nodes one edit made: the first that is such a call, or is wired into one's inputs, refused for the
// active caller; OutMade is that node of Made.
bool RefuseMade(const TArray<UEdGraphNode*>& Made, FString& OutWhy, FString& OutCode, const UEdGraphNode*& OutMade);
} // namespace McpCodeRunningCalls
