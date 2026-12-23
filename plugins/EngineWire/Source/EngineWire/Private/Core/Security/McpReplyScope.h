#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"

// What a path-restricted caller is told stays inside its paths. The gate and the shared resolvers keep such a request
// from naming or reaching content outside them, but its reply can still carry some: a listing or an audit of the whole
// project, the world the call ran in, a reference the caller's own content holds. So every reply to such a caller, on
// either route, is read here as it leaves (UEngineWireSubsystem::SendAutomationResponse), by what each value is: a
// /-rooted content path, whole or written inside a longer value (export text, a type spec, prose, a JSON key), judged
// by the package it names (a play-in-editor copy by its map, an actor's own file by its level's map).
//   - Content inside the caller's paths, the engine's own (/Script, /Engine, an engine plugin's), a folder above one of
//     its prefixes (/Game), what is not under a mounted root, and what the request itself named are left as they are.
//   - A list entry that names any other content is left out whole, so nothing else said of it goes either, and so is
//     one left empty by what it lost. An entry that says which content it is (its path, objectPath, package, ...) is
//     decided by that alone: the caller's own stays, with what it says of other content replaced.
//   - Anywhere else such a path is replaced with Placeholder, a sub-object after it included.
//   - A count beside a list that lost entries is set to what is left, or withheld when it counted past the list.
// An actor's name or label is judged the same way when it is one of an actor in a level outside the caller's paths that is
// loaded into a world the caller is given (another team's level streamed into the caller's map), unless an actor inside
// them shares it or the request said it itself; an ordinary word (Camera, Cube) is taken for one only in a field that says
// an actor (Names/McpForeignNames.h, McpReplyWords.cpp).
// A reply that lost anything says so in its warnings, with no number, so a short list is not taken for the whole and
// the warning does not count what went. A number names no content, so a count or total a handler makes of the project
// is held where it is made (McpHandlerUtils::GetHeldAssets).
namespace McpReplyScope
{
extern const TCHAR* const Placeholder;

// Keeps the content RequestId's payload names and the words it says, as its caller wrote them, so its reply may say them
// back (a refusal that names what was refused). Game thread; called for a path-restricted caller only. A request whose
// reply never comes is dropped once enough newer ones are kept.
void Remember(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload);

// RequestId's caller when it is held to path prefixes (its reply is confined), else none. Call it before the reply
// funnel forgets the caller.
TOptional<FMcpCapabilityPrincipal> HeldCaller(const FString& RequestId);

// Off the game thread, a held caller's reply is sent again from it (Send runs there, later): true when moved.
bool MovedToGameThread(const FString& RequestId, TFunction<void()> Send);

// Confines Message and Result to Principal's paths. Result is rebuilt where anything goes, never changed in place (a
// handler may keep the object and send it again). True when anything was replaced or left out. Game thread only; what
// Remember kept for RequestId is said back until Forget, so a route may confine what it adds after the funnel did.
bool Confine(const FMcpCapabilityPrincipal& Principal, const FString& RequestId, FString& Message,
             TSharedPtr<FJsonObject>& Result);

// Drops what Remember kept for RequestId: its reply has gone. Game thread only.
void Forget(const FString& RequestId);

// While a reply to RequestId is built and sent (the reply funnel, a captured step's reply): when its caller is held to
// path prefixes, that caller is the active principal, so every getter, filter and judgment on the way (the world the
// reply names, a near name, a user's change, an expectation, the route's own receipt) answers as it did in the call,
// and what the request named is said back until this ends. Game thread only, as a held caller's reply is.
class FHeldReply
{
public:
	explicit FHeldReply(const FString& InRequestId);
	~FHeldReply();
	FHeldReply(const FHeldReply&) = delete;
	FHeldReply& operator=(const FHeldReply&) = delete;

	// The caller, when it is held to path prefixes; else null (the reply is not confined).
	const FMcpCapabilityPrincipal* Caller() const;

private:
	FString RequestId;
	TOptional<FMcpCapabilityPrincipal> Held;
	TOptional<McpCapabilityPrincipal::FActiveRequestScope> AsCaller;
};
} // namespace McpReplyScope
