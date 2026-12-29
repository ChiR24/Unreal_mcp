#pragma once

#include "CoreMinimal.h"

// The S-expression reader of Epic's Blueprint DSL (tokenize and parse in blueprint_dsl.py, UE 5.8): ; comments to the end
// of the line, "strings" with \" and \\ escapes, true/false, integers, floats, and symbols, where a symbol keeps a
// balanced (...) it runs into (Equal(==), sin(degrees)) and :"Pin Name" is the keyword :Pin Name.
namespace McpGraphCode
{
struct FSExpr
{
    enum class EType : uint8
    {
        List,
        Symbol,
        String,
        Int,
        Float,
        Bool
    };
    EType Type = EType::List;
    // A symbol's or string's text, or a number as written.
    FString Text;
    bool bTrue = false;
    // An operator read from a typed title (Byte+Byte): it keeps that type, and a quoted operand is a value of it, not text.
    bool bTyped = false;
    TArray<FSExpr> Items;
    // The line it starts on (1-based), and the node id of a "; n1a2b3c" comment ending that line, given to the first list
    // opened on the line (read_graph_as_code tags each statement so).
    int32 Line = 0;
    FString Tag;
};

/** Int or Float for an atom Python's int() and then float() accept, as Epic's tokenizer tries them (a sign, inf, infinity
 *  or nan, digits with one dot, an exponent that needs digits); Symbol for anything else. The formatter asks the same
 *  question, so a default it leaves unquoted reads back as a number. */
FSExpr::EType NumberType(const FString& Atom);

/** A node id as read_graph_as_code prints it: n and 6 or more hex digits. */
bool IsNodeTag(const FString& Word);

/** Text without the one escape too many of a text written all in one line, its line breaks as \n (Edits/McpGraphCodeAsMeant.cpp);
 *  any other as it is. */
FString AsMeant(const FString& Text);

/** How many ) an unclosed form lacks and where: before the next line that opens a form at its very beginning, or at its end
 *  (Edits/McpGraphCodeAsMeant.cpp). */
FString WhereUnclosed(const FString& Text);

/** The value of a string literal's text between its quotes (Edits/McpGraphCodeAsMeant.cpp). */
FString Unescape(const FString& Raw);

/** (if a x (elif b y) (else z)), the branches side by side, as (if a x (elif b y (else z))), the form the rest reads. */
void NestBranches(TArray<FSExpr>& Forms);

/** The top-level forms of Text, read AsMeant, their branches nested; false with OutError (and the line) on an unterminated string or
 *  unbalanced parens. */
bool ParseSExpr(const FString& Text, TArray<FSExpr>& OutForms, FString& OutError);

/** ParseSExpr for a script (Domains/Scripts), which knows (else ...) alone: an (elif c ...) as (else (if c ...)); and which reads
 *  a field off any value: (value).field.path as (.field.path value), nil as null, and inf and nan as names. */
bool ParseScript(const FString& Text, TArray<FSExpr>& OutForms, FString& OutError);
} // namespace McpGraphCode
