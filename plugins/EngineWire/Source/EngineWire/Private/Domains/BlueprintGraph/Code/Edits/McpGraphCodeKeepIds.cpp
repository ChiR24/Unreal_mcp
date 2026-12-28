// McpGraphCodeKeepIds.cpp — which statement an id belongs to after an edit (McpGraphCodeEdits.cpp): the comment behind a line stands
// for the node of its first statement, and an edit that finds a statement rarely takes the comment in.

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Foundation/HandlerUtils/McpTextEdits.h"

#include "Algo/Count.h"
#include "Internationalization/Regex.h"

namespace McpGraphCode
{
namespace Write
{
namespace KeepIdParts // named: a unity blob merges files, and anonymous helper names collide
{
// Text, which begins with a bracket, as one statement or the beginning of one: nothing but brackets of what it stands in follows.
bool IsOne(const FString& Text)
{
    int32 Depth = 0;
    bool bString = false, bOver = false;
    for (int32 At = 0; At < Text.Len(); ++At)
    {
        const TCHAR C = Text[At];
        if (bOver && C != TEXT(')'))
        {
            return false;
        }
        bString ^= C == TEXT('"') && (At == 0 || Text[At - 1] != TEXT('\\'));
        Depth += bString ? 0 : C == TEXT('(') ? 1 : C == TEXT(')') ? -1 : 0;
        bOver |= !bString && Depth <= 0;
    }
    return true;
}

// What a statement calls: (bind _x (Call ...)) names a value of it.
FString HeadOf(const FString& Text)
{
    const FString Call = Text.StartsWith(TEXT("(bind ")) ? Text.Mid(FMath::Max(0, Text.Find(TEXT("("), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1))) : Text;
    int32 End = 0;
    while (End < Call.Len() && !FChar::IsWhitespace(Call[End]) && Call[End] != TEXT(')')) ++End;
    return Call.Left(End);
}

// The id behind a line is its first statement's. An edit that put another before the one it found, on that line, or lines behind it,
// gave the id to a new one and took the old one's node out: the one that calls the same goes on a line of its own, its id behind it.
void KeepLine(const TArray<McpTextEdits::FPiece>& Forms, TPair<FString, FString>& Edit)
{
    const auto Holds = [&Edit](const McpTextEdits::FPiece& Each) { return Each.Text.Contains(Edit.Key, ESearchCase::CaseSensitive); };
    const McpTextEdits::FPiece* const Form = Forms.FindByPredicate(Holds);
    const int32 Found = Form ? Form->Text.Find(Edit.Key, ESearchCase::CaseSensitive) : 0;
    int32 At = Found;
    while (At > 0 && (Form->Text[At - 1] == TEXT(' ') || Form->Text[At - 1] == TEXT('\t'))) --At;
    if (!Form || !Edit.Key.StartsWith(TEXT("(")) || (At > 0 && Form->Text[At - 1] != TEXT('\n')))
    {
        return; // it found no statement, but a value in one
    }
    int32 Same = INDEX_NONE, Times = 0, Depth = 0;
    bool bString = false;
    for (At = 0; At < Edit.Value.Len(); ++At)
    {
        const TCHAR C = Edit.Value[At];
        if (!bString && Depth == 0 && C == TEXT('(') && HeadOf(Edit.Value.Mid(At)) == HeadOf(Edit.Key))
        {
            Same = At;
            ++Times;
            if (Edit.Value.Mid(At, Edit.Key.Len()) == Edit.Key)
            {
                Times = 1;
                break;
            }
        }
        bString ^= C == TEXT('"') && (At == 0 || Edit.Value[At - 1] != TEXT('\\'));
        Depth += bString ? 0 : C == TEXT('(') ? 1 : C == TEXT(')') ? -1 : 0;
    }
    if (Times != 1)
    {
        return;
    }
    if (Same > 0)
    {
        Edit.Value.InsertAt(Same++, TEXT("\n"));
    }
    // With lines written behind it the id stood at the end of the last of them, and was that one's.
    const bool bOnce = !Edit.Key.Contains(TEXT("\n")) && Algo::CountIf(Forms, Holds) == 1 && Form->Text.Find(Edit.Key, ESearchCase::CaseSensitive, ESearchDir::FromEnd) == Found;
    const int32 Ends = Edit.Value.Replace(TEXT("\r"), TEXT(" ")).Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Same);
    FRegexMatcher Id(FRegexPattern(TEXT("^(\\)*)([ \\t]*; n[0-9a-f]{4,})")), Form->Text.Mid(Found + Edit.Key.Len()));
    if (bOnce && Ends != INDEX_NONE && Id.FindNext())
    {
        FRegexMatcher Told(FRegexPattern(TEXT("; n[0-9a-f]{4,}")), Edit.Value.Mid(Same, Ends - Same)); // the edit repeats it
        Edit.Key += Id.GetCaptureGroup(0);
        Edit.Value = Edit.Value.Left(Ends).TrimEnd() + (Told.FindNext() ? FString() : Id.GetCaptureGroup(2)) + Edit.Value.Mid(Ends) + Id.GetCaptureGroup(1);
    }
}

// The same call with other values keeps its node, whether or not the edit repeats the id behind it: one that left it out was
// refused as removing the node, and sent again with nothing but the id added.
void KeepId(TPair<FString, FString>& Edit)
{
    FRegexMatcher Id(FRegexPattern(TEXT("\\s*; n[0-9a-f]{4,}\\s*$")), Edit.Key);
    const FString With = Edit.Value.TrimStartAndEnd(), Was = Id.FindNext() ? Edit.Key.Left(Id.GetMatchBeginning()).TrimStart() : FString();
    const FString Both = Was + With;
    if (Was.StartsWith(TEXT("(")) && With.StartsWith(TEXT("(")) && !Both.Contains(TEXT("\n")) && !Both.Contains(TEXT("; n")) && HeadOf(Was) == HeadOf(With) && IsOne(Was) && IsOne(With))
    {
        Edit.Value = With + Id.GetCaptureGroup(0);
    }
}
} // namespace KeepIdParts

void KeepIds(const TArray<McpTextEdits::FPiece>& Forms, TPair<FString, FString>& Edit)
{
    KeepIdParts::KeepId(Edit);
    KeepIdParts::KeepLine(Forms, Edit);
}
} // namespace Write
} // namespace McpGraphCode
