#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;

// Decoding grammars for local model runners (grammar-constrained decoding, Geng et al., EMNLP 2023): describe with
// grammar "gbnf" hands over a GBNF grammar (llama.cpp's format, which XGrammar and llama-cpp-python read too) whose
// every sentence is an execute call of that one capability, and grammar "json-schema" the JSON Schema of the same
// call, for runners that constrain by schema (XGrammar, Outlines, vLLM guided decoding, llama.cpp's json_schema).
// A model whose output a runner holds to the grammar cannot name a parameter the contract lacks, leave out a required
// one, send a value of the wrong type or outside an enum, or break the JSON.
//
// What the grammar holds a call to, from the capability's input schema: each property's type (a type list is any of
// them), enum and const values, required properties and requiredOneOf (at least one of the group), additionalProperties
// false, an array's items and minItems/maxItems, a string's maxLength (and the gateway's 1023-character default for a
// string that declares none) or its pattern (McpGatewayGrammarPattern.h), integers, and a number's minimum and maximum
// (McpGatewayGrammarRanges.h; a bounded number is written without an exponent), and anyOf or oneOf as any of their
// branches. An object open by design (not additionalProperties false) takes members beyond its declared ones, after
// them, each of its additionalProperties schema when it gives one; it still takes its required members. Properties come
// in one order: the required ones in the schema's required order, then the optional ones in declaration order, then an
// open object's extra ones. What is left to
// the gateway's own validation, which still runs on every call: the exclusive bounds of a non-integer, multipleOf, a string's
// length beside a pattern and a pattern this does not cover (backreferences, lookaround), formats, the per-variant
// requirements of a folded family (routing.dispatchBy.requires), that a member name appears once in an open object,
// that only one oneOf branch matches, and $ref, allOf, not and if/then/else (a value of any shape there).
// The JSON Schema form is the input schema itself, so it carries every one of those keywords for a runner that reads them.
namespace McpGatewayGrammar
{
/** The GBNF grammar of an execute call of Record (root rule "root"). A capability that asks for consent requires the
 *  consent object, its capability fixed to Record's id; one whose consent only a parameter raises
 *  (policy.consentRaisedBy) takes it optionally, at the raised level. */
FString ExecuteGbnf(const FMcpCapabilityRecord& Record);

/** The JSON Schema (draft 2020-12) of the same execute call: {operation, capability, params[, consent]}. */
TSharedPtr<FJsonObject> ExecuteJsonSchema(const FMcpCapabilityRecord& Record);

/** The GBNF grammar of one value of Schema (root rule "root"), for the tests and for a parameter's own grammar. */
FString ValueGbnf(const TSharedPtr<FJsonObject>& Schema);
} // namespace McpGatewayGrammar
