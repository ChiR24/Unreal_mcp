// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Soufflé's match: a regular expression held to the whole of a text, compiled to a Thompson NFA and run over the text
// once with every state alive at a character at once (Pike's VM). Its work is at most the program's states for each
// character, whatever the pattern, so no pattern backtracks without end the way a backtracking matcher does on (a+)+b.
// It takes ECMAScript's syntax less backreferences, lookaround, named groups and flags: literals and escapes (\t \n \r
// \f \v \0 \xhh \uhhhh, \ before any other non-letter), . (not a line break), [...] and [^...] with ranges and \d \w \s
// \D \W \S, groups ( ) and (?: ), | , * + ? {m} {m,} {m,n} (lazy ? taken: the same whole match), ^ $ \b \B.
namespace McpDatalog::Regex
{
/** The most states a compiled pattern may hold (its counts spelled out). */
constexpr int32 MaxStates = 10000;

enum class EInst : uint8 { Char, Any, Class, Split, Jmp, Bol, Eol, Word, NotWord, Match };

struct FInst
{
	EInst Op = EInst::Match;
	TCHAR Ch = 0;
	int32 X = 0; // Class: the class; Split, Jmp: where to
	int32 Y = 0; // Split: the other way
};

/** A character class: ranges and the \d \w \s kinds (and their complements) it holds, negated as a whole by [^...]. */
struct FClass
{
	bool bNegated = false;
	TArray<TPair<TCHAR, TCHAR>> Ranges;
	TArray<TCHAR> Kinds; // d D w W s S
};

/** A compiled pattern: the program its states are, ending in Match. */
struct FRegex
{
	TArray<FInst> Program;
	TArray<FClass> Classes;
};

/** Pattern compiled; null with OutWhy (plain words) when it does not compile or spells out past MaxStates. */
TSharedPtr<const FRegex> Compile(const FString& Pattern, FString& OutWhy);

/** Whether Regex matches the whole of Text. Each state it visits takes one from Work, and a class one more for every 16
 *  ranges it looks through; when Work runs out it answers false with Work below 0. */
bool Matches(const FRegex& Regex, const FString& Text, int64& Work);

/** Whether Text holds Part anywhere, case for case, in time linear in both (Knuth, Morris and Pratt): one from Work for
 *  every 16 characters of the two; false with Work below 0 when it runs out first. */
bool Contains(const FString& Text, const FString& Part, int64& Work);
} // namespace McpDatalog::Regex
