#pragma once

#include "CoreMinimal.h"
#include "Core/Security/Names/McpForeignNames.h"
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

// The map a package answers to: a play-in-editor copy (UEDPIE_<n>_<Map>) its source map's; an actor or object kept in
// a file of its own beside a level (/<Mount>/__ExternalActors__/<map>/<X>/<YY>/<id>) that level's map, and a folder of
// such files the folder of the map it mirrors. Any other package itself.
ENGINEWIRE_API FString AnswersTo(const FString& Package);

// A list field an object lost entries of: how long it was and how long it is now.
struct FCut
{
	FString Key;
	int32 Was = 0;
	int32 Now = 0;
};

// The counts of Object's cut lists (McpReplyCounts.cpp): a number keyed <list>Count or <one>Count (folders,
// folderCount; matches, matchCount), or count, total or totalCount beside one cut list, that counted the whole list
// counts what is left of it; any other such number (a total of pages the reply does not hold, a list cut at a limit, a
// count that may be of another list) is withheld. Object is the rebuilt copy, never the handler's.
void Recount(const TSharedPtr<FJsonObject>& Object, const TArray<FCut>& Cuts);

// The field a string stands in: its key, what the object that holds it says of itself (its class, and whether it says an
// actor: actorName or actorPath), and the key that object stands at. Empty for running text.
struct FField
{
	FString Key;
	FString Class;
	bool bOfActor = false;
	FString Of;
};

class FJudge
{
public:
	// Named: the packages the request itself named and the words it said, which its reply may say back.
	FJudge(const FMcpCapabilityPrincipal& InPrincipal, const TSet<FString>& InNamed);

	// Where the content a rooted path names lies for the caller (cached per path).
	uint8 Judge(const FString& Path);

	// Text with each path outside the caller's paths replaced, and each name of McpForeignNames as it is spelled that the request
	// did not say itself (an ordinary word only as the whole of a Field that says an actor); the whole text when it is one
	// such name. Reach gains what every path and name in it reaches.
	FString Text(const FString& In, uint8& Reach, int32& Replaced, const FField& Field = FField());

	// A list entry that names content outside the caller's paths goes whole, and so does one that named only such
	// content (a list or object left empty); a string keeps its other paths. An object entry with an identifying path
	// (IdentityOf) is decided by it alone: the caller's own entry stays, what it says of other content replaced.
	// Field is the one In is the value of, or a string of the list it is.
	FOut Value(const TSharedPtr<FJsonValue>& In, int32 Depth, const FField& Field = FField());

	// A field keyed by content outside the caller's paths goes whole; any other field is read as a value. A count beside
	// a list that lost entries (<list>Count, <one>Count, and count, total or totalCount beside one such list) is set to
	// what is left when it counted the whole list, else withheld: it counts past what the reply holds. The object is
	// rebuilt where anything goes, never changed in place. Of is the key it stands at.
	FOut Object(const TSharedPtr<FJsonObject>& In, int32 Depth, const FString& Of = FString());

private:
	enum class EIdentity : uint8
	{
		None,    // no identifying path: the entry goes on any outside path in it
		Own,     // the caller's content, the engine's own, or what the request named
		Outside, // content outside the caller's paths
	};

	// What a list entry is, by the first of its identifying keys (path, objectPath, package, packagePath, assetPath,
	// levelPath, actorPath) that holds a rooted path.
	EIdentity IdentityOf(const TSharedPtr<FJsonObject>& Entry);

	// Whether Path names content the caller may be told of as an entry of its own: inside its paths, the engine's own, or
	// named by the request (not merely a folder above its prefixes, or no content at all).
	bool Owns(const FString& Path);

	bool IsAbovePrefix(const FString& Package) const;

	// The names withheld from the caller (Names/McpForeignNames.h), read once per reply.
	const McpForeignNames::FNames& ForeignNames();
	bool IsForeign(const FString& Word, const FField& Field);
	// In[From, To) with each foreign name that is no ordinary word replaced, appended to Out.
	void Words(const FString& In, int32 From, int32 To, FString& Out, uint8& Reach, int32& Replaced);

	const FMcpCapabilityPrincipal& Principal;
	const TSet<FString>& Named;
	TMap<FString, uint8> Verdicts;
	TSharedPtr<const McpForeignNames::FNames> Foreign;
};
} // namespace McpReplyJudge
