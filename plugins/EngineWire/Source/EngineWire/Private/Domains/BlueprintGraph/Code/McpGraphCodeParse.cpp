#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

namespace McpGraphCode
{
FSExpr::EType NumberType(const FString& Atom)
{
    int32 At = Atom.Len() > 0 && (Atom[0] == TEXT('+') || Atom[0] == TEXT('-')) ? 1 : 0;
    const FString Word = Atom.Mid(At).ToLower();
    if (Word == TEXT("inf") || Word == TEXT("infinity") || Word == TEXT("nan"))
    {
        return FSExpr::EType::Float;
    }
    int32 Digits = 0;
    bool bDot = false;
    for (; At < Atom.Len() && (FChar::IsDigit(Atom[At]) || (Atom[At] == TEXT('.') && !bDot)); ++At)
    {
        Digits += FChar::IsDigit(Atom[At]) ? 1 : 0;
        bDot |= Atom[At] == TEXT('.');
    }
    bool bExponent = false;
    if (Digits > 0 && At < Atom.Len() && (Atom[At] == TEXT('e') || Atom[At] == TEXT('E')))
    {
        At += At + 1 < Atom.Len() && (Atom[At + 1] == TEXT('+') || Atom[At + 1] == TEXT('-')) ? 2 : 1;
        const int32 Start = At;
        while (At < Atom.Len() && FChar::IsDigit(Atom[At]))
        {
            ++At;
        }
        bExponent = true;
        Digits = At > Start ? Digits : 0;
    }
    if (Digits == 0 || At != Atom.Len())
    {
        return FSExpr::EType::Symbol;
    }
    return bDot || bExponent ? FSExpr::EType::Float : FSExpr::EType::Int;
}

bool IsNodeTag(const FString& Word)
{
    bool bHex = Word.Len() >= 7 && Word[0] == TEXT('n');
    for (int32 At = 1; bHex && At < Word.Len(); ++At)
    {
        bHex = FChar::IsHexDigit(Word[At]);
    }
    return bHex;
}

namespace ParseParts
{
// Reading, checking and running all recurse once per list level: a bound, so no text can overflow the game thread's stack.
constexpr int32 MaxDepth = 128;

struct FToken
{
    // ( or ), in Atom.Text.
    bool bParen = false;
    FSExpr Atom;
};

// The closing quote of the string opened at Open, or past the end when it never closes; a backslash skips one character.
int32 StringEnd(const FString& Text, int32 Open)
{
    int32 At = Open + 1;
    while (At < Text.Len() && Text[At] != TEXT('"'))
    {
        At += Text[At] == TEXT('\\') ? 2 : 1;
    }
    return At;
}

bool IsBreak(TCHAR Ch)
{
    return Ch == TEXT(' ') || Ch == TEXT('\t') || Ch == TEXT('\n') || Ch == TEXT('\r') || Ch == TEXT(';') || Ch == TEXT('"') || Ch == TEXT(')');
}

// Whether a |formula goes on over the blank at At: |A + B*2 is one formula, written as people write one. A minus right
// before a number or a name begins the next argument, |A*2 -5.
bool FormulaGoesOn(const FString& Text, const int32 At)
{
    const auto IsBlank = [&Text](const int32 Index) { return Text[Index] == TEXT(' ') || Text[Index] == TEXT('\t'); };
    const auto Joins = [&Text](const int32 Index) { return FCString::Strchr(TEXT("+-*/%<>=!&|^"), Text[Index]) != nullptr; };
    int32 Next = At;
    while (Next < Text.Len() && IsBlank(Next))
    {
        ++Next;
    }
    return Next > At && Next < Text.Len() && !IsBreak(Text[Next])
        && (Joins(At - 1) || IsBlank(At - 1) || (Joins(Next) && (Text[Next] != TEXT('-') || (Next + 1 < Text.Len() && IsBlank(Next + 1)))));
}

bool Tokenize(const FString& Text, TArray<FToken>& Out, TMap<int32, FString>& Tags, FString& OutError)
{
    int32 At = 0;
    int32 Line = 1;
    // Moves At to To, counting the line breaks passed (a string may hold some).
    const auto Advance = [&Text, &At, &Line](int32 To)
    {
        for (; At < To; ++At)
        {
            Line += Text[At] == TEXT('\n') ? 1 : 0;
        }
    };
    while (At < Text.Len())
    {
        const TCHAR Ch = Text[At];
        if (Ch == TEXT(';'))
        {
            int32 End = At;
            while (End < Text.Len() && Text[End] != TEXT('\n'))
            {
                ++End;
            }
            const FString Comment = Text.Mid(At + 1, End - At - 1).TrimStartAndEnd();
            FString Word = Comment;
            Comment.Split(TEXT(" "), &Word, nullptr);
            if (IsNodeTag(Word) && !Tags.Contains(Line))
            {
                Tags.Add(Line, Word);
            }
            Advance(End);
        }
        else if (Ch == TEXT('(') || Ch == TEXT(')'))
        {
            FToken& Token = Out.AddDefaulted_GetRef();
            Token.bParen = true;
            Token.Atom.Text = FString::Chr(Ch);
            Token.Atom.Line = Line;
            Advance(At + 1);
        }
        else if (Ch == TEXT(' ') || Ch == TEXT('\t') || Ch == TEXT('\n') || Ch == TEXT('\r'))
        {
            Advance(At + 1);
        }
        else
        {
            const bool bString = Ch == TEXT('"');
            int32 End = At;
            while (!bString && End < Text.Len() && (!IsBreak(Text[End]) || (Ch == TEXT('|') && FormulaGoesOn(Text, End))))
            {
                if (Text[End] == TEXT('('))
                {
                    // A balanced (...) belongs to the symbol: Equal(==), sin(degrees).
                    for (int32 Depth = 0; End < Text.Len();)
                    {
                        Depth += Text[End] == TEXT('(') ? 1 : Text[End] == TEXT(')') ? -1 : 0;
                        ++End;
                        if (Depth == 0)
                        {
                            break;
                        }
                    }
                    // It ends there, but a formula (|(A-B)*2) goes on after its bracket.
                    if (Ch != TEXT('|'))
                    {
                        break;
                    }
                    continue;
                }
                ++End;
            }
            // A formula's blanks go, as the reader prints none.
            const FString Atom = Ch == TEXT('|') ? Text.Mid(At, End - At).Replace(TEXT(" "), TEXT("")).Replace(TEXT("\t"), TEXT("")) : Text.Mid(At, End - At);
            // A string, or a keyword quoted after its colon (:"Pin Name").
            const int32 Open = bString ? At : Atom == TEXT(":") && End < Text.Len() && Text[End] == TEXT('"') ? End : INDEX_NONE;
            FToken& Token = Out.AddDefaulted_GetRef();
            Token.Atom.Line = Line;
            if (Open != INDEX_NONE)
            {
                const int32 Close = StringEnd(Text, Open);
                if (Close >= Text.Len())
                {
                    // The quote is on the token's own line: the token starts with it, or with the colon just before it.
                    OutError = FString::Printf(TEXT("Line %d: unterminated string%s"), Line, bString ? TEXT(" literal") : TEXT(" in quoted keyword"));
                    return false;
                }
                Token.Atom.Type = bString ? FSExpr::EType::String : FSExpr::EType::Symbol;
                Token.Atom.Text = (bString ? FString() : FString(TEXT(":"))) + Unescape(Text.Mid(Open + 1, Close - Open - 1));
                Advance(Close + 1);
                continue;
            }
            const bool bBool = Atom.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Atom.Equals(TEXT("false"), ESearchCase::IgnoreCase);
            const bool bOff = Ch == TEXT('.') && At > 0 && Text[At - 1] == TEXT(')'); // (nth rows 1).2 reads off the value, as row.2 does
            Token.Atom.Type = bBool ? FSExpr::EType::Bool : bOff ? FSExpr::EType::Symbol : NumberType(Atom);
            Token.Atom.bTrue = Atom.Equals(TEXT("true"), ESearchCase::IgnoreCase);
            Token.Atom.Text = Atom;
            Advance(End);
        }
    }
    return true;
}

bool IsClose(const FToken& Token)
{
    return Token.bParen && Token.Atom.Text == TEXT(")");
}

bool ReadForm(const TArray<FToken>& Tokens, int32& Pos, TMap<int32, FString>& Tags, FSExpr& Out, FString& OutError, int32 Depth = 0)
{
    if (!Tokens.IsValidIndex(Pos) || IsClose(Tokens[Pos]))
    {
        OutError = Tokens.IsValidIndex(Pos) ? FString::Printf(TEXT("Line %d: unexpected )"), Tokens[Pos].Atom.Line) : FString(TEXT("Unexpected end of input"));
        return false;
    }
    if (Tokens[Pos].bParen && Depth >= MaxDepth)
    {
        OutError = FString::Printf(TEXT("Line %d: lists nested deeper than %d"), Tokens[Pos].Atom.Line, MaxDepth);
        return false;
    }
    if (!Tokens[Pos].bParen)
    {
        // A name becomes an FName (a variable, a node id, a pin), which holds 1023 characters: a longer one stopped the
        // editor ("FName's 1023 max length exceeded"). Quoted text stays a string and may be longer.
        if (Tokens[Pos].Atom.Type == FSExpr::EType::Symbol && Tokens[Pos].Atom.Text.Len() >= NAME_SIZE)
        {
            OutError = FString::Printf(TEXT("Line %d: a name of %d characters; a name, id or keyword holds at most %d."),
                                       Tokens[Pos].Atom.Line, Tokens[Pos].Atom.Text.Len(), NAME_SIZE - 1);
            return false;
        }
        Out = Tokens[Pos++].Atom;
        return true;
    }
    Out.Type = FSExpr::EType::List;
    Out.Line = Tokens[Pos++].Atom.Line;
    // The line's tag goes to the first list opened on it: the statement, not a call inside it. A case or an else is no node,
    // so on a line of its own with its one statement, (:1 (Call ...)) ; n1a2b3c, the statement has it.
    const FSExpr* Head = Tokens.IsValidIndex(Pos) && Tokens[Pos].Atom.Type == FSExpr::EType::Symbol ? &Tokens[Pos].Atom : nullptr;
    const bool bNoNode = Head && (Head->Text.StartsWith(TEXT(":")) || Head->Text == TEXT("else"));
    if (const FString* Tag = bNoNode ? nullptr : Tags.Find(Out.Line))
    {
        Out.Tag = *Tag;
        Tags.Remove(Out.Line);
    }
    while (Tokens.IsValidIndex(Pos))
    {
        if (IsClose(Tokens[Pos]))
        {
            ++Pos;
            return true;
        }
        if (!ReadForm(Tokens, Pos, Tags, Out.Items.AddDefaulted_GetRef(), OutError, Depth + 1))
        {
            return false;
        }
    }
    OutError = FString::Printf(TEXT("Line %d: unclosed parenthesis"), Out.Line);
    return false;
}
} // namespace ParseParts

bool ParseSExpr(const FString& Text, TArray<FSExpr>& OutForms, FString& OutError)
{
    TArray<ParseParts::FToken> Tokens;
    TMap<int32, FString> Tags;
    if (!ParseParts::Tokenize(AsMeant(Text), Tokens, Tags, OutError))
    {
        return false;
    }
    for (int32 Pos = 0; Pos < Tokens.Num();)
    {
        // "unexpected )" sent a script of one line back whole, with no word of where: nothing is open, so one was closed too much.
        if (OutForms.Num() > 0 && ParseParts::IsClose(Tokens[Pos]))
        {
            const FSExpr& Done = OutForms.Last();
            OutError = FString::Printf(TEXT("Line %d: one ) too many: (%s ...), begun on line %d, was closed before it"), Tokens[Pos].Atom.Line,
                                       Done.Items.Num() > 0 ? *Done.Items[0].Text : TEXT(""), Done.Line);
            return false;
        }
        if (!ParseParts::ReadForm(Tokens, Pos, Tags, OutForms.AddDefaulted_GetRef(), OutError))
        {
            OutError += OutError.EndsWith(TEXT("unclosed parenthesis")) ? WhereUnclosed(AsMeant(Text)) : FString();
            return false;
        }
    }
    NestBranches(OutForms);
    return true;
}
} // namespace McpGraphCode
