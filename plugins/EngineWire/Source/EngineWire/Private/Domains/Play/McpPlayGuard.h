// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The Play session as a caller held to path prefixes may reach it. Play copies the level open in the editor, so the game
// a session runs lies outside such a caller's paths exactly when that level does, and McpHandlerUtils::GetPlayWorld
// withholds it: what only reads the game finds none. What acts on the session itself does so through the engine whoever
// it belongs to: it ends the session, switches it to Simulate, re-times the engine's step, writes the game viewport,
// sends input through Slate, loads a level over it, or starts a session of the editor's level. Each such action is
// listed once in McpPlayGuard.cpp, by the tool and sub-action its handler routes on, and refused before its handler
// runs, in both dispatch entries (ProcessAutomationRequest and RunHandlerInProcess, beside McpResolvedPaths).
// path_gate_play_session_contracts.test.ts holds the engine calls that act on a session to the files these actions reach.
namespace McpPlayGuard
{
// Empty when the active request's caller may run Tool's Payload action now; otherwise the reply's message for a
// PATH_NOT_PERMITTED refusal (McpHandlerUtils::WithheldEditorMessage, naming nothing): a caller held to paths, a listed
// action, and a Play session running whose world is withheld from it, or, for an action that starts a session, none
// running and the editor's level withheld. Any other caller, and any action not listed, is never refused here.
// Game thread only.
FString Refusal(const FString& Tool, const TSharedPtr<FJsonObject>& Payload);
} // namespace McpPlayGuard
