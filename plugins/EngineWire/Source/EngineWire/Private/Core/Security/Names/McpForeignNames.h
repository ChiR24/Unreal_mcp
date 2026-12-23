#pragma once

#include "CoreMinimal.h"

struct FMcpCapabilityPrincipal;

// The names and labels of actors in another team's level streamed into a world a held caller is given: the names its
// replies and log lines do not say (McpReplyWords.cpp finds them there). The world's own actors are listed by handlers
// that walk its levels, and their paths are judged by McpReplyJudge.
namespace McpForeignNames
{
// One name. An ordinary word (Camera, Cube: letters with no capital inside) is also a field's key, a component's name or
// a word of a warning, so it is taken for the actor's name only as the whole of a field that says an actor.
struct FForeign
{
	FString Name;
	TSet<FString> Classes; // of the actors that go by it
	bool bOrdinary = false;

	// A reply says a name as the actor spells it: keyLight is a field, KeyLight a label.
	bool Is(const FString& Said) const { return Name.Equals(Said, ESearchCase::CaseSensitive); }
};

// By their first word (letters, digits, '_').
using FNames = TMap<FString, TArray<FForeign>>;

const FForeign* Find(const FNames& Names, const FString& Name);

// Where the word that begins at From ends, at To at the latest.
bool IsWordChar(TCHAR Char);
int32 WordEnd(const FString& In, int32 From, int32 To);

// The names of the actors in levels outside Caller's paths that are loaded into a world it is given, less those an actor
// inside its paths shares. Read on the game thread once a frame, and again once an actor or level has changed; elsewhere
// the last read stands.
TSharedRef<const FNames> WithheldFrom(const FMcpCapabilityPrincipal& Caller);
} // namespace McpForeignNames
