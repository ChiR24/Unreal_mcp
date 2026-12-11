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
//   - A list entry that names any other content is left out whole, so nothing else said of it goes either.
//   - Anywhere else such a path is replaced with Placeholder, a sub-object after it included.
// A reply that lost anything says so in its warnings, so a short list is not taken for the whole.
namespace McpReplyScope
{
extern const TCHAR* const Placeholder;

// Keeps the content RequestId's payload names, as its caller wrote it, so its reply may say it back (a refusal that
// names what was refused). Game thread; called for a path-restricted caller only. A request whose reply never comes is
// dropped once enough newer ones are kept.
void Remember(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload);

// RequestId's caller when it is held to path prefixes (its reply is confined), else none. Call it before the reply
// funnel forgets the caller.
TOptional<FMcpCapabilityPrincipal> HeldCaller(const FString& RequestId);

// Off the game thread, a held caller's reply is sent again from it (Send runs there, later): true when moved.
bool MovedToGameThread(const FString& RequestId, TFunction<void()> Send);

// Confines Message and Result to Principal's paths. Result is rebuilt where anything goes, never changed in place (a
// handler may keep the object and send it again). True when anything was replaced or left out. Game thread only;
// forgets what Remember kept for RequestId.
bool Confine(const FMcpCapabilityPrincipal& Principal, const FString& RequestId, FString& Message,
             TSharedPtr<FJsonObject>& Result);
} // namespace McpReplyScope
