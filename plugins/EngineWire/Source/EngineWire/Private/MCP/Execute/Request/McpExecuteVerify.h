#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpSemanticError;

// A write's read-back, judged by the gateway (McpExecuteVerify.cpp). A record whose reply carries what it wrote as read
// back afterwards declares behavior.readBack.compare (reply field -> "$params.<input>"); after a successful call the
// receipt says verified: true when every compared field matches what was sent, or verified: false with mismatches
// naming each field, what was sent and what was read back. options.verify: false skips it.
namespace McpExecuteVerify
{
enum class EMatch : uint8
{
    Same,
    Differs,
    Unknown, // shapes that cannot be compared (a string sent, an object read back), or a bare identifier that differs
             // only by case (a name or enum value matches, a string property does not): no verdict either way
};

/** One more verdict into a running one: any difference differs, else anything unjudged leaves it unjudged. */
inline EMatch Fold(EMatch Total, EMatch One)
{
    return Total == EMatch::Differs || One == EMatch::Differs ? EMatch::Differs
         : Total == EMatch::Unknown || One == EMatch::Unknown ? EMatch::Unknown
                                                             : EMatch::Same;
}

/** A boolean; false (OutError set, INVALID_OPTIONS) when not. */
bool Validate(const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError);

/** Numbers within a small tolerance, booleans exactly, strings exactly once each is read as one engine spelling (no
 *  Class'...' wrapper, no enum scope, an object path without its repeated name), lists item by item, an object field by field over
 *  what was sent (extra fields read back do not count), and a list of numbers against an object of X/Y/Z(/W),
 *  R/G/B(/A) or Pitch/Yaw/Roll in that order. Struct, list and map text ("(R=0.2,G=0.03)") is read the same way
 *  (CompareStructText). */
EMatch Compare(const TSharedPtr<FJsonValue>& Sent, const TSharedPtr<FJsonValue>& ReadBack);

/** Two spellings of a struct, list or map value in the engine's text form (McpExecuteVerifyText.cpp): field by field
 *  over what was sent, a named field found by its name and a list item by its place, numbers as numbers and true or
 *  false whatever their case; every other value goes to CompareScalar. The read-back prints every field at six
 *  decimals, so an exact comparison called each struct write a mismatch. */
EMatch CompareStructText(const FString& Sent, const FString& ReadBack, TFunctionRef<EMatch(const FString&, const FString&)> CompareScalar);

/** A value read back as an object or a list, in that text form, for a caller that sent the text. */
FString StructText(const TSharedPtr<FJsonValue>& Value);

/** Stamps Receipt's receipt block with verified (and mismatches) from Data and Params as Behavior's readBack names
 *  them; nothing when the record declares no read-back, options.verify is false, or no field could be compared. */
void Stamp(const TSharedPtr<FJsonObject>& Behavior, const TSharedPtr<FJsonObject>& Options,
           const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Data, const TSharedPtr<FJsonObject>& Receipt);
} // namespace McpExecuteVerify
