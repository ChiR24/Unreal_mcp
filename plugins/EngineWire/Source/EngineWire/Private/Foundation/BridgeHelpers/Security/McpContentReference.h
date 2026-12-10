#pragma once

#include "CoreMinimal.h"

// What one client string can name as content, read the way handlers read it. The pre-queue gate (a socket thread, no
// engine mount state) and the game-thread stage that resolves request values (Core/Security/McpResolvedPaths) both
// read values through these, so a value means the same thing to each of them, whatever key it came under.
namespace McpContentReference
{
// The path inside export text (StaticMesh'/Game/X/A.A', /Script/Engine.StaticMesh'/Game/X/A.A', Class"/Game/X/A"),
// trimmed; any other value trimmed and otherwise unchanged.
FString UnwrapExportText(const FString& Value);

// Each /-rooted content path written in a value, the whole value included: a path, export text, a type spec
// (Object:/Game/X/BP_A, Map<Name,Object:/Game/X/S_Row>), a list (/Game/A,/Game/B), a command or code
// ("open /Game/X/Map"), prose. A token ends at whitespace, a quote, a bracket, '=' or a list separator; a type spec's
// "Kind:" prefix (two or more letters) is cut, and so is a sub-object after ':'. A URL or network share ("//...") and
// /Script (a native type, not content) are left out.
TArray<FString> EmbeddedRootedPaths(const FString& Value);

// Where each of those paths is written in Value, repeats included, in order: the span a reader cuts out to leave the
// content unsaid. It runs from the path's first separator to the token's end, a sub-object after ':' included
// (/Game/X/L.L:PersistentLevel.A), a type spec's "Kind:" and a trailing '.' or '/' not. Path is the path as
// EmbeddedRootedPaths gives it.
struct FRootedSpan
{
	int32 Start = 0;
	int32 Len = 0;
	FString Path;
};
TArray<FRootedSpan> RootedPathSpans(const FString& Value);

// The pieces of a list value ("TeamA/A, TeamA/B"; ';', '|' and line breaks separate too), trimmed and non-empty;
// the whole value, trimmed, when it holds no separator.
TArray<FString> ListPieces(const FString& Value);

// True when a rooted value is one path as a whole: it holds no list separator (',', ';', '|', a line break) and none
// of the characters no package or object path may hold (whitespace, a quote, '<', '>', '*', '?').
bool IsOnePath(const FString& Value);

// True when a canonical path lies under a content root every editor has (/Game, /Engine, /Temp, /Niagara), so a
// thread that cannot read mount state may still take it as content.
bool IsUnderFixedRoot(const FString& CanonicalPath);

// True when Value could be one content path as a handler reads it: not empty, no whitespace, and only characters a
// package path, an object path (.Name) or a sub-object path (:Name) carries.
bool IsPathShaped(const FString& Value);
} // namespace McpContentReference
