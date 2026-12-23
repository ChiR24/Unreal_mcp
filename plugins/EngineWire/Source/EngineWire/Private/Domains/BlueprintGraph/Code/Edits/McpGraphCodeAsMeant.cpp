// McpGraphCodeAsMeant.cpp — code whose writer escaped it once more than JSON asks for: all in one line, a line break written as
// a backslash and an n, often its quotes with a backslash too. It is what a model writes most easily wrong, and the reply told
// it only that a statement is a list. Outside quotes a backslash means nothing else in this grammar, so what was meant is plain.

#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

namespace McpGraphCode
{
FString AsMeant(const FString& Text)
{
    bool bBareQuote = false, bEscapedQuote = false, bBreak = false;
    for (int32 At = 0; At < Text.Len(); ++At)
    {
        if (Text[At] == TEXT('\n'))
        {
            return Text; // it has real line breaks: a backslash in it is meant
        }
        if (Text[At] == TEXT('\\') && At + 1 < Text.Len())
        {
            ++At;
            bEscapedQuote |= Text[At] == TEXT('"');
            bBreak |= Text[At] == TEXT('n');
        }
        else
        {
            bBareQuote |= Text[At] == TEXT('"');
        }
    }
    const bool bWhole = bEscapedQuote && !bBareQuote; // its quotes and backslashes as well, so one level comes off all of it
    if (!bWhole && !bBreak)
    {
        return Text;
    }
    FString Meant;
    Meant.Reserve(Text.Len());
    bool bString = false, bComment = false;
    for (int32 At = 0; At < Text.Len(); ++At)
    {
        const TCHAR Ch = Text[At];
        const TCHAR Next = At + 1 < Text.Len() ? Text[At + 1] : TEXT('\0');
        if (Ch == TEXT('\\') && Next != TEXT('\0') && (bWhole || !bString))
        {
            Meant += Next == TEXT('n') ? TEXT('\n') : Next == TEXT('t') ? TEXT('\t') : Next == TEXT('r') ? TEXT('\r') : Next;
            bComment &= Next != TEXT('n');
            ++At;
            continue;
        }
        if (Ch == TEXT('\\') && bString) // an escape inside quotes stays one
        {
            Meant += Ch;
            Meant += Next;
            ++At;
            continue;
        }
        bString ^= Ch == TEXT('"') && !bComment;
        bComment |= Ch == TEXT(';') && !bString;
        Meant += Ch;
    }
    return Meant;
}
} // namespace McpGraphCode
