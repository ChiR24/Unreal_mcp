// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/Regex/McpDatalogRegex.h"

// The parser behind Compile (McpDatalogRegex.h): a pattern to a tree whose nodes know the states they spell out to,
// so a pattern past MaxStates is refused before anything is emitted. Characters and classes are
// McpDatalogRegexParse.cpp; groups, counts and the program McpDatalogRegexCompile.cpp.
namespace McpDatalog::Regex
{
/** A node of the parsed pattern; Size is the instructions it compiles to. */
struct FNode
{
	enum class EKind : uint8 { Empty, Inst, Cat, Alt, Repeat };
	EKind Kind = EKind::Empty;
	FInst Inst; // EKind::Inst: the one instruction
	TArray<int32> Kids;
	int32 Min = 0;
	int32 Max = 0; // Repeat: INDEX_NONE for no most
	int64 Size = 0;
};

constexpr int32 MaxDepth = 64;   // groups inside groups
constexpr int32 MaxCount = 1000; // the largest {m,n}

/** Whether C is one of Set's characters (never the end of the text). */
bool IsOneOf(TCHAR C, const TCHAR* Set);

struct FParser
{
	const FString& Text;
	TArray<FNode>& Nodes;
	TArray<FClass>& Classes;
	int32 At = 0;
	int32 Depth = 0;
	FString Why; // the first refusal; once set, every parse answers INDEX_NONE

	TCHAR Peek() const { return At < Text.Len() ? Text[At] : TCHAR(0); }
	bool Fail(const FString& Reason);
	int32 Refuse(const FString& Reason);

	int32 Add(FNode Node);
	int32 Leaf(EInst Op, TCHAR Ch = 0, int32 X = 0);
	int32 Join(FNode::EKind Kind, TArray<int32> Kids);
	int32 KindClass(TCHAR Kind);
	bool Escaped(TCHAR& Out, bool bInClass);
	int32 ParseClass();

	int32 ParseGroup();
	int32 ParseAtom();
	bool ParseCount(int32& Min, int32& Max);
	bool ParseQuantifier(int32& Min, int32& Max);
	int32 ParseCat();
	int32 ParseAlt();
};
} // namespace McpDatalog::Regex
