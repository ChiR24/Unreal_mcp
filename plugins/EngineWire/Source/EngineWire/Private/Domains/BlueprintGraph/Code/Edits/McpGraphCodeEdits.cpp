// McpGraphCodeEdits.cpp — write_graph_from_code with edits: a few lines of the code a Blueprint has, found and replaced, in
// place of whole bodies sent again. Of 193 functions written anew in six hours 80 % of the lines had not changed, and a long
// function sent again to change one line is where a slip gets in. The other statements are kept by the ids in their comments.

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Core/Security/McpResolvedPaths.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Foundation/HandlerUtils/McpTextEdits.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Internationalization/Regex.h"

namespace McpGraphCode
{
namespace Write
{
namespace EditParts // named: a unity blob merges files, and anonymous helper names collide
{
// Its name is empty for the lines before the first event or function of a graph.
using FForm = McpTextEdits::FPiece;

TArray<FForm> FormsOf(const FString& Text)
{
    TArray<FString> Lines;
    Text.ParseIntoArrayLines(Lines, false);
    TArray<FForm> Forms;
    for (const FString& Line : Lines)
    {
        const FString Name = HeadName(Line);
        if (Forms.Num() == 0 || !Name.IsEmpty() || Line.StartsWith(TEXT("; graph ")))
        {
            Forms.AddDefaulted_GetRef().Name = Name;
        }
        Forms.Last().Text += Line + TEXT("\n");
    }
    Forms.RemoveAll([](const FForm& Form) { return Form.Name.IsEmpty(); });
    return Forms;
}

// Text as a pattern that matches it alone.
FString Quoted(const FString& Text)
{
    FString Out;
    for (const TCHAR C : Text)
    {
        Out += C < 128 && !FChar::IsAlnum(C) && !FChar::IsWhitespace(C) && C != TEXT('_') ? TEXT("\\") : TEXT("");
        Out += C;
    }
    return Out;
}

// The names the reader gives values are numbered anew at each read: _returnvalue_3 is _returnvalue_7 once four more stand
// before it, and an edit written from the older read found nothing. With the numbers left open it is taken where it stands in
// one place alone, and what replaces it with the names of now. A name in the replacement that the find does not hold could be
// any by now, and the edit stays refused.
void TakeNamesOfNow(int32 At, const TArray<FForm>& Forms, TPair<FString, FString>& Edit, TArray<FString>& OutTaken)
{
    const FRegexPattern Name(TEXT("(?<![A-Za-z0-9_])(_[a-z][a-z0-9]*)(?:_[0-9]+)?(?![A-Za-z0-9_])"));
    TArray<FString> Old, Now;
    FString Pattern;
    int32 From = 0;
    for (FRegexMatcher Each(Name, Edit.Key); Each.FindNext(); From = Each.GetMatchEnding())
    {
        const int32 Known = Old.Find(Each.GetCaptureGroup(0));
        Pattern += Quoted(Edit.Key.Mid(From, Each.GetMatchBeginning() - From));
        Pattern += Known != INDEX_NONE ? FString::Printf(TEXT("\\%d"), Known + 1) : FString::Printf(TEXT("(%s(?:_[0-9]+)?)"), *Each.GetCaptureGroup(1));
        Pattern += TEXT("(?![A-Za-z0-9_])");
        if (Known == INDEX_NONE)
        {
            Old.Add(Each.GetCaptureGroup(0));
        }
    }
    const FRegexPattern Open(Pattern + Quoted(Edit.Key.Mid(From)));
    FString Found;
    int32 Times = 0;
    for (const FForm& Form : Forms)
    {
        for (FRegexMatcher Each(Open, Form.Text); Old.Num() > 0 && Each.FindNext();)
        {
            TArray<FString> Here;
            for (int32 Group = 1; Group <= Old.Num(); ++Group)
            {
                Here.AddUnique(Each.GetCaptureGroup(Group));
            }
            if (Here.Num() == Old.Num()) // two names of the find are two values
            {
                ++Times;
                Found = Each.GetCaptureGroup(0);
                Now = Here;
            }
        }
    }
    FString With;
    From = 0;
    for (FRegexMatcher Each(Name, Edit.Value); Times == 1 && Each.FindNext(); From = Each.GetMatchEnding())
    {
        const int32 Known = Old.Find(Each.GetCaptureGroup(0));
        Times += Known == INDEX_NONE;
        With += Edit.Value.Mid(From, Each.GetMatchBeginning() - From) + (Known == INDEX_NONE ? FString() : Now[Known]);
    }
    if (Times != 1)
    {
        return;
    }
    Edit = TPair<FString, FString>(Found, With + Edit.Value.Mid(From));
    for (int32 Each = 0; Each < Old.Num(); ++Each)
    {
        if (Old[Each] != Now[Each])
        {
            OutTaken.Add(FString::Printf(TEXT("%s of edits[%d] is %s"), *Old[Each], At, *Now[Each]));
        }
    }
}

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

// The id behind a line is its first statement's. An edit that put another before the one it found, on that line, gave the id to
// the new one and took the old one's node out: the one that calls the same goes on a line of its own, its id behind it.
void KeepLine(const TArray<FForm>& Forms, TPair<FString, FString>& Edit)
{
    const FForm* const Form = Forms.FindByPredicate([&Edit](const FForm& Each) { return Each.Text.Contains(Edit.Key, ESearchCase::CaseSensitive); });
    int32 At = Form ? Form->Text.Find(Edit.Key, ESearchCase::CaseSensitive) : 0;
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
    if (Times == 1 && Same > 0)
    {
        Edit.Value.InsertAt(Same, TEXT("\n"));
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
} // namespace EditParts

bool EditForms(const FString& Text, const TArray<TPair<FString, FString>>& Edits, FString& OutCode, FString& OutError, FString& OutErrorCode, TArray<FString>& OutTaken)
{
    using namespace EditParts;
    TArray<FForm> Forms = FormsOf(Text);
    TArray<TPair<FString, FString>> Kept = Edits;
    for (TPair<FString, FString>& Each : Kept)
    {
        KeepId(Each);
        KeepLine(Forms, Each);
    }
    if (!McpTextEdits::Apply(Forms, Kept, TEXT("in no event or function of this Blueprint: give the text exactly as read_graph_as_code prints it, spaces and ; comments included"), OutError, OutErrorCode,
                             [&](int32 At, TPair<FString, FString>& Edit) { TakeNamesOfNow(At, Forms, Edit, OutTaken); }))
    {
        return false;
    }
    for (const FForm& Form : Forms)
    {
        OutCode += Form.bChanged ? Form.Text : FString();
    }
    return true;
}

bool CodeToWrite(const McpBlueprintGraphHandlers::FActionContext& Context, FString& OutCode, FString& OutError, FString& OutErrorCode, TArray<FString>& OutTaken)
{
    Context.Payload->TryGetStringField(TEXT("code"), OutCode);
    TArray<TPair<FString, FString>> Edits;
    if (!McpTextEdits::Read(Context.Payload, Edits, OutError, OutErrorCode))
    {
        return false;
    }
    if (Edits.Num() == 0)
    {
        return true; // what is wrong with the code, or that there is none, the parse says
    }
    // The graph named, else the event graph an (event) form goes to and every function.
    TArray<UEdGraph*> Graphs;
    if (Context.TargetGraph)
    {
        Graphs.Add(Context.TargetGraph);
    }
    if (!Context.Payload->HasField(TEXT("graphName")))
    {
        for (UEdGraph* Function : Context.Blueprint->FunctionGraphs)
        {
            if (Function) Graphs.AddUnique(Function);
        }
    }
    // The one event or function named, as read_graph_as_code's entry names it.
    const FString Entry = GetJsonStringField(Context.Payload, TEXT("entry")), OfFunction = Entry.IsEmpty() ? FString() : EntryOfEventFunction(Graphs, Entry);
    const TArray<FString> Entries = Entry.IsEmpty() ? TArray<FString>() : TArray<FString>{OfFunction.IsEmpty() ? Entry : OfFunction};
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    FString Text;
    if (ReadAsCode(Context.Blueprint, Graphs, Entries, true, *Read, Names) == INDEX_NONE)
    {
        OutError = FString::Printf(TEXT("%s has no event or function '%s'. Its entries: %s."), *Context.Blueprint->GetName(), *Entry, *FString::Join(Names, TEXT(", ")));
        OutErrorCode = TEXT("ENTRY_NOT_FOUND");
        return false;
    }
    Read->TryGetStringField(TEXT("code"), Text);
    if (!EditForms(Text, Edits, OutCode, OutError, OutErrorCode, OutTaken))
    {
        if (OutErrorCode == TEXT("EDIT_NOT_FOUND") && Context.Blueprint->UbergraphPages.Num() > 1 && !Context.Payload->HasField(TEXT("graphName")))
        {
            OutError += TEXT(" Of the event graphs only the first was looked in: graphName names another.");
        }
        return false;
    }
    return true;
}

// A caller held to paths had each text of its request checked as it was sent. Two harmless pieces can join into a path
// outside them, and reading takes escapes off a text: so what is written is checked as the parser read it.
bool InsideCallersPaths(const TArray<FSExpr>& Forms, FString& OutError, FString& OutErrorCode)
{
    TArray<TSharedPtr<FJsonValue>> Texts;
    TArray<const FSExpr*> Open;
    for (const FSExpr& Form : Forms) Open.Add(&Form);
    while (Open.Num() > 0)
    {
        const FSExpr* At = Open.Pop();
        if (!At->Text.IsEmpty()) Texts.Add(MakeShared<FJsonValueString>(At->Text));
        for (const FSExpr& Item : At->Items) Open.Add(&Item);
    }
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    Read->SetArrayField(TEXT("code"), Texts);
    const FString Outside = McpResolvedPaths::Refusal(Read);
    if (!Outside.IsEmpty())
    {
        OutError = Outside;
        OutErrorCode = McpResolvedPaths::RefusalCode();
    }
    return Outside.IsEmpty();
}
} // namespace Write
} // namespace McpGraphCode
