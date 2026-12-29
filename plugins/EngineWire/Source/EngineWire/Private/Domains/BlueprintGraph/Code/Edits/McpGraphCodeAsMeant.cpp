// McpGraphCodeAsMeant.cpp — code as its writer meant it. First, what was escaped once more than JSON asks for: all in one line, a line break written as
// a backslash and an n, often its quotes with a backslash too. It is what a model writes most easily wrong, and the reply told
// it only that a statement is a list. Outside quotes a backslash means nothing else in this grammar, so what was meant is plain.
// Then the branches of an (if), side by side as the contract shows them: (if a x (elif b y) (else z)), and in a script a field
// read straight off a call: (control_actor.list :limit 5).actors.

#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

namespace McpGraphCode
{
// \" and \\, and \n, \r and \t as every language reads them: shader code and Blueprint code sent inside a script kept a
// backslash and an n for each line break. A backslash before anything else stays, and so does each one of a text that starts as
// a Windows path does (C:\new\thing.fbx). The reader doubles each backslash of a value, so what it prints reads back as it was.
FString Unescape(const FString& Raw)
{
    const FString Written = TEXT("\"\\nrt"), Meant = TEXT("\"\\\n\r\t");
    const bool bPath = Raw.Len() > 3 && FChar::IsAlpha(Raw[0]) && Raw[1] == TEXT(':') && Raw[2] == TEXT('\\') && Raw[3] != TEXT('\\');
    FString Out;
    Out.Reserve(Raw.Len());
    for (int32 At = 0; At < Raw.Len(); ++At)
    {
        int32 Which = INDEX_NONE;
        const bool bEscape = Raw[At] == TEXT('\\') && At + 1 < Raw.Len() && Written.FindChar(Raw[At + 1], Which) && (!bPath || Which < 2);
        Out.AppendChar(bEscape ? Meant[Which] : Raw[At]);
        At += bEscape ? 1 : 0;
    }
    return Out;
}

// "Line 1: unclosed parenthesis" sent a script back twice in a row, one ) short each time: the reader knew no more than its beginning.
FString WhereUnclosed(const FString& Text)
{
    int32 Open = 0, Line = 1, Begun = 1;
    bool bString = false, bComment = false;
    for (int32 At = 0; At < Text.Len(); ++At)
    {
        const TCHAR Ch = Text[At];
        const bool bCode = !bString && !bComment;
        if (bCode && Ch == TEXT('(') && Open > 0 && Text[At - 1] == TEXT('\n'))
        {
            return FString::Printf(TEXT(": the form begun on line %d lacks %d ) before line %d, where another begins"), Begun, Open, Line);
        }
        Begun = Open == 0 ? Line : Begun;
        Open += bCode && Ch == TEXT('(') ? 1 : bCode && Ch == TEXT(')') ? -1 : 0;
        Line += Ch == TEXT('\n') ? 1 : 0;
        bComment = Ch != TEXT('\n') && (bComment || (bCode && Ch == TEXT(';')));
        bString = bComment ? bString : bString != (Ch == TEXT('"'));
        At += bString && Ch == TEXT('\\') ? 1 : 0;
    }
    return FString::Printf(TEXT(": the form begun on line %d lacks %d ) at its end"), Begun, Open);
}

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

namespace AsMeantParts
{
bool HasHead(const FSExpr& Form, const TCHAR* Word)
{
    return Form.Type == FSExpr::EType::List && Form.Items.Num() > 0 && Form.Items[0].Type == FSExpr::EType::Symbol && Form.Items[0].Text == Word;
}

// (elif c ...) as (else (if c ...)), for a script, which runs no third kind of branch; and the words other languages have for its own.
void ElseIf(TArray<FSExpr>& Forms)
{
    for (FSExpr& Form : Forms)
    {
        if (HasHead(Form, TEXT("elif")))
        {
            FSExpr Else = Form.Items[0], If = MoveTemp(Form);
            Else.Text = TEXT("else");
            If.Items[0].Text = TEXT("if");
            Form = FSExpr();
            Form.Type = FSExpr::EType::List;
            Form.Line = If.Line;
            Form.Items = {MoveTemp(Else), MoveTemp(If)};
        }
        else if (Form.Type == FSExpr::EType::Symbol && Form.Text == TEXT("nil"))
        {
            Form.Text = TEXT("null"); // as every other Lisp writes it
        }
        else if (Form.Type == FSExpr::EType::Float && FChar::IsAlpha(Form.Text[0]))
        {
            Form.Type = FSExpr::EType::Symbol; // inf, short for info: a script's numbers are JSON's, which has no infinity
        }
        else if (Form.Items.Num() > 2 && (HasHead(Form, TEXT("concat")) || HasHead(Form, TEXT("append"))))
        {
            Form.Items[0].Text = TEXT("+"); // which joins lists and texts
        }
        else if (Form.Items.Num() == 2 && HasHead(Form, TEXT("length"))) // (lambda (length) ...) names its item so
        {
            Form.Items[0].Text = TEXT("len");
        }
        ElseIf(Form.Items);
    }
}

// (value).field.path as (.field.path value), one form where the reader sees two: a script that read a list off the call that
// makes it was told that (len ...) does not take two arguments, or that a name with no letters is not bound.
void ReadOff(TArray<FSExpr>& Forms)
{
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        ReadOff(Forms[At].Items);
        const FSExpr& Path = Forms[At];
        if (At > 0 && Path.Type == FSExpr::EType::Symbol && Path.Text.Len() > 1 && Path.Text[0] == TEXT('.') && Forms[At - 1].Type == FSExpr::EType::List)
        {
            FSExpr Read;
            Read.Line = Path.Line;
            Read.Items.Add(MoveTemp(Forms[At]));
            Read.Items.Add(MoveTemp(Forms[At - 1]));
            Forms[At - 1] = MoveTemp(Read);
            Forms.RemoveAt(At--);
        }
    }
}
} // namespace AsMeantParts

void NestBranches(TArray<FSExpr>& Forms)
{
    using AsMeantParts::HasHead;
    for (FSExpr& Form : Forms)
    {
        NestBranches(Form.Items);
        // From the last one back: each branch goes last into the (elif) before it.
        while (Form.Items.Num() > 3 && (HasHead(Form, TEXT("if")) || HasHead(Form, TEXT("elif"))) && HasHead(Form.Items.Last(1), TEXT("elif")) &&
               (HasHead(Form.Items.Last(), TEXT("elif")) || HasHead(Form.Items.Last(), TEXT("else"))))
        {
            FSExpr Branch = Form.Items.Pop();
            Form.Items.Last().Items.Add(MoveTemp(Branch));
        }
    }
}

bool ParseScript(const FString& Text, TArray<FSExpr>& OutForms, FString& OutError)
{
    if (!ParseSExpr(Text, OutForms, OutError))
    {
        return false;
    }
    AsMeantParts::ElseIf(OutForms);
    AsMeantParts::ReadOff(OutForms);
    return true;
}
} // namespace McpGraphCode
