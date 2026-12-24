// McpSecretMask.h — secret masking for replies, receipts and logs
//
// Masks secret-looking token/secret/password/api_key/authorization/Bearer values
// (including `Authorization: Bearer <token>` and JSON-like `"token":"x"`) so a
// credential echoed by a handler never survives serialization. The response
// funnel (Core) and the native receipts (MCP/Execute) both mask through here.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

/** The deepest a reply's JSON tree is walked (masking, the image search). The size gate cannot substitute for a
 *  depth gate: thousands of nesting levels are only a few KB, so the stack overflows before any size check runs. */
inline constexpr int32 McpMaxReplyTreeDepth = 100;

/** Mask secret-looking assignments and Bearer tokens in free text. */
FString McpMaskSecrets(const FString& Value);

/** How many characters of a masked text, from Offset and at most MaxChars, make a page that McpMaskSecrets leaves as
 *  it is. Every reply string is masked once more on its way out: a page cut between a name and its masked value
 *  ("Authorization: Ba") or inside one ("token=[RED") would change and outgrow its count, so the page ends before the
 *  first text that pass would change, and the next page starts there. At least one character while any is left. */
int32 McpMaskedPageLength(const FString& Masked, int32 Offset, int32 MaxChars);

/** True when an object KEY names a credential. Defined in McpSecretKeys.cpp.
 *  Value-only masking cannot see a credential that arrives as a real JSON value,
 *  because no `keyword<sep>value` context survives — the key name is the only signal. */
bool McpIsSecretKey(const FString& Key);

/** True when Key is a generic value carrier — a key that names no subject of its
 *  own and takes its meaning from a NAME-BEARING sibling in the same object.
 *  Defined in McpSecretKeys.cpp. */
bool McpIsGenericValueKey(const FString& Key);

/** True when this object names a credential in a NAME-BEARING field while carrying
 *  the credential itself in a generic sibling — the reflection reply shape
 *  `{propertyName: "CapabilityToken", value: "<token>"}`. Key-name classification
 *  alone cannot see that: the key holding the secret is `value`, which names
 *  nothing, and the name that would betray it sits in a different field. Defined
 *  in McpSecretKeys.cpp. */
bool McpNamesCredentialBySibling(const TSharedPtr<FJsonObject>& Object);

/** Recursively mask secret string leaves in a JSON object tree in place, and
 *  mask a secret-NAMED key's entire value whatever its shape. Bounded by a depth
 *  cap so a deeply nested tree cannot overflow the stack. */
void McpMaskSecretsDeep(const TSharedPtr<FJsonObject>& Object);

/** True when Value is the mask, or a list or object that holds one: a value read masked and about to be written, where
 *  the mask would take the place of what it stands for. */
bool McpHoldsMasked(const TSharedPtr<FJsonValue>& Value, int32 Depth = 0);
