// McpGraphCodeEdits.cpp — write_graph_from_code with edits: a few lines of the code a Blueprint has, found and replaced, in
// place of whole bodies sent again. Of 193 functions written anew in six hours 80 % of the lines had not changed, and a long
// function sent again to change one line is where a slip gets in. The other statements are kept by the ids in their comments.

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Core/Security/McpResolvedPaths.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"

namespace McpGraphCode
{
namespace Write
{
namespace EditParts // named: a unity blob merges files, and anonymous helper names collide
{
struct FForm
{
    FString Name; // empty for the lines before the first event or function of a graph
    FString Text;
    bool bChanged = false;
};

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

int32 TimesIn(const FString& Text, const FString& Find)
{
    int32 Times = 0;
    for (int32 At = Text.Find(Find, ESearchCase::CaseSensitive); At != INDEX_NONE;
         At = Text.Find(Find, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Find.Len()))
    {
        ++Times;
    }
    return Times;
}

// Where Find's first line stands, with what really follows it there: what a find that is nearly right has to be.
FString Near(const TArray<FForm>& Forms, const FString& Find)
{
    TArray<FString> Wanted;
    Find.TrimStartAndEnd().ParseIntoArrayLines(Wanted, false);
    for (const FForm& Form : Forms)
    {
        TArray<FString> Lines;
        Form.Text.ParseIntoArrayLines(Lines, false);
        const int32 At = Wanted.Num() == 0 ? INDEX_NONE : Lines.IndexOfByPredicate([&Wanted](const FString& Line) { return Line.Contains(Wanted[0].TrimEnd(), ESearchCase::CaseSensitive); });
        if (At != INDEX_NONE)
        {
            const TArray<FString> There(&Lines[At], FMath::Min3(Wanted.Num(), Lines.Num() - At, 12));
            return FString::Printf(TEXT(" Its first line stands in %s, where the code reads:\n%s"), *Form.Name, *FString::Join(There, TEXT("\n")));
        }
    }
    return FString();
}
} // namespace EditParts

bool EditForms(const FString& Text, const TArray<TPair<FString, FString>>& Edits, FString& OutCode, FString& OutError, FString& OutErrorCode)
{
    using namespace EditParts;
    TArray<FForm> Forms = FormsOf(Text);
    for (int32 At = 0; At < Edits.Num(); ++At)
    {
        const FString Find = Edits[At].Key.Replace(TEXT("\r\n"), TEXT("\n"));
        int32 Times = 0;
        FForm* Holder = nullptr;
        TArray<FString> Where;
        for (FForm& Form : Forms)
        {
            if (const int32 Here = Find.IsEmpty() ? 0 : TimesIn(Form.Text, Find))
            {
                Times += Here;
                Holder = &Form;
                Where.Add(Form.Name);
            }
        }
        if (Times != 1)
        {
            OutErrorCode = Times == 0 ? TEXT("EDIT_NOT_FOUND") : TEXT("EDIT_AMBIGUOUS");
            OutError = Times == 0
                ? FString::Printf(TEXT("edits[%d].find stands in no event or function of this Blueprint: give the text exactly as read_graph_as_code prints it, spaces and ; comments included. Nothing was written.%s"), At, *Near(Forms, Find))
                : FString::Printf(TEXT("edits[%d].find stands %d times (in %s): take in more of the lines around it. Nothing was written."), At, Times, *FString::Join(Where, TEXT(", ")));
            return false;
        }
        Holder->Text.ReplaceInline(*Find, *Edits[At].Value.Replace(TEXT("\r\n"), TEXT("\n")), ESearchCase::CaseSensitive);
        Holder->bChanged = true;
    }
    for (const FForm& Form : Forms)
    {
        OutCode += Form.bChanged ? Form.Text : FString();
    }
    return true;
}

bool CodeToWrite(const McpBlueprintGraphHandlers::FActionContext& Context, FString& OutCode, FString& OutError, FString& OutErrorCode)
{
    const bool bCode = Context.Payload->TryGetStringField(TEXT("code"), OutCode) && !OutCode.IsEmpty();
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Context.Payload->TryGetArrayField(TEXT("edits"), Rows) || !Rows || Rows->Num() == 0)
    {
        return true; // what is wrong with the code, or that there is none, the parse says
    }
    if (bCode)
    {
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        OutError = TEXT("code writes whole events and functions, edits changes places in those there are: send one of them. Nothing was written.");
        return false;
    }
    // Whole forms answer with what the caller sent; edits answer with code that was there, and write does not imply read.
    if (!McpCapabilityPrincipal::ActiveRequestHoldsScope(EMcpCapabilityScope::Read))
    {
        OutErrorCode = TEXT("SCOPE_NOT_GRANTED");
        OutError = TEXT("edits reads the code this Blueprint has, which needs the read scope too; this caller does not hold it. Nothing was written: send the whole event or function as code.");
        return false;
    }
    TArray<TPair<FString, FString>> Edits;
    for (const TSharedPtr<FJsonValue>& Row : *Rows)
    {
        const TSharedPtr<FJsonObject>* Edit = nullptr;
        TPair<FString, FString>& Each = Edits.AddDefaulted_GetRef();
        if (Row.IsValid() && Row->TryGetObject(Edit) && Edit)
        {
            (*Edit)->TryGetStringField(TEXT("find"), Each.Key);
            (*Edit)->TryGetStringField(TEXT("replaceWith"), Each.Value);
        }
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
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    FString Text;
    ReadAsCode(Context.Blueprint, Graphs, {}, true, *Read, Names);
    Read->TryGetStringField(TEXT("code"), Text);
    if (!EditForms(Text, Edits, OutCode, OutError, OutErrorCode))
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
