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

} // namespace EditParts

bool EditForms(const FString& Text, const TArray<TPair<FString, FString>>& Edits, FString& OutCode, FString& OutError, FString& OutErrorCode)
{
    using namespace EditParts;
    TArray<FForm> Forms = FormsOf(Text);
    if (!McpTextEdits::Apply(Forms, Edits, TEXT("in no event or function of this Blueprint: give the text exactly as read_graph_as_code prints it, spaces and ; comments included"), OutError, OutErrorCode))
    {
        return false;
    }
    for (const FForm& Form : Forms)
    {
        OutCode += Form.bChanged ? Form.Text : FString();
    }
    return true;
}

bool CodeToWrite(const McpBlueprintGraphHandlers::FActionContext& Context, FString& OutCode, FString& OutError, FString& OutErrorCode)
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
