#pragma once

#include "CoreMinimal.h"

// A string's JSON Schema pattern as GBNF (McpGatewayGrammarPattern.cpp). A pattern is an ECMA-262 regular expression
// that matches anywhere in the string unless anchored with ^ and $, and the regular part of that language is
// context-free, so a grammar can hold the value to it. Covered: literals, escaped punctuation, \d \w \s \D \W \S (\s
// as ASCII whitespace), classes with ranges and negation, '.', groups ((...) and (?:...)), alternation, and the
// quantifiers * + ? {n} {n,} {n,m} up to 256 (a lazy suffix matches the same strings). The grammar is over the value's
// JSON text: a quote or backslash the pattern allows is spelled escaped, a control character by its JSON escape, and a
// \uXXXX escape is taken only where the pattern allows any character but some, so a model writes other characters
// plainly.
namespace McpGatewayGrammar
{
namespace Detail
{
/** The GBNF body of a JSON string whose value matches Pattern, quotes included; empty when Pattern uses what a
 *  context-free grammar cannot hold or this does not cover (backreferences, lookaround, \b, named groups, inner
 *  anchors), and the property then stays a plain string that the gateway checks. */
FString PatternString(const FString& Pattern);
} // namespace Detail
} // namespace McpGatewayGrammar
