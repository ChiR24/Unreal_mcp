// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The tokens of a Soufflé program (McpSouffleAst.h).
namespace McpDatalog::Souffle
{
enum class ETok : uint8
{
	Ident,
	Directive, // .decl and the like: Text without the dot
	String,
	Int,
	Real,
	Punct,
	End
};

struct FTok
{
	ETok Kind = ETok::End;
	FString Text;
	int64 Int = 0;
	double Real = 0.0;
	int32 Line = 1;
};

/** Src as tokens, ending with an End token; false with Error as "line N: what" at a character no token starts with,
 *  or a string or comment left open. */
bool Lex(const FString& Src, TArray<FTok>& Out, FString& Error);
/** The built-in functors a term may call by name (the rest are @native). */
const TSet<FString>& TermFunctors();
} // namespace McpDatalog::Souffle
