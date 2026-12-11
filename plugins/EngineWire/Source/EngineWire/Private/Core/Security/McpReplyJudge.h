#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpCapabilityPrincipal;

// How McpReplyScope reads one reply for a path-restricted caller: each /-rooted content path in it is judged by the
// package it names, and the reply is rebuilt without what lies outside the caller's paths (see McpReplyScope.h for the
// rule). Game thread, under the caller's FActiveRequestScope, so the shared permits judge for it.
namespace McpReplyJudge
{
enum EReach : uint8
{
	ReachNone = 0,
	ReachInside = 1,
	ReachOutside = 2,
};

// The package a rooted path names, a folder as itself; "" for a path whose canonical form cannot be trusted (traversal).
FString PackageOf(const FString& Rooted);

// A value or object as it may leave, what its paths reach, and how many paths were replaced and entries left out.
struct FOut
{
	TSharedPtr<FJsonValue> Value;
	TSharedPtr<FJsonObject> Object;
	uint8 Reach = ReachNone;
	int32 Replaced = 0;
	int32 Omitted = 0;
};

class FJudge
{
public:
	// Named: the packages the request itself named, which its reply may say back.
	FJudge(const FMcpCapabilityPrincipal& InPrincipal, const TSet<FString>& InNamed);

	// Where the content a rooted path names lies for the caller (cached per path).
	uint8 Judge(const FString& Path);

	// Text with each path outside the caller's paths replaced; Reach gains what every path in it reaches.
	FString Text(const FString& In, uint8& Reach, int32& Replaced);

	// A list entry that names content outside the caller's paths goes whole; a string keeps its other paths.
	FOut Value(const TSharedPtr<FJsonValue>& In, int32 Depth);

	// A field keyed by content outside the caller's paths goes whole; any other field is read as a value. The object is
	// rebuilt where anything goes, never changed in place.
	FOut Object(const TSharedPtr<FJsonObject>& In, int32 Depth);

private:
	bool IsAbovePrefix(const FString& Package) const;

	const FMcpCapabilityPrincipal& Principal;
	const TSet<FString>& Named;
	TMap<FString, uint8> Verdicts;
};
} // namespace McpReplyJudge
