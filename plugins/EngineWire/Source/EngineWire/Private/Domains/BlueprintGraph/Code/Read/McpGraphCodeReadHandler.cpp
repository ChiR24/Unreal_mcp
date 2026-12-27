// Copyright (c) 2025 EngineWire Contributors
// read_graph_as_code: the graphs, the event or the lines a call asks for (McpGraphCodeRead.cpp makes the code).

#include "Domains/BlueprintGraph/Code/McpGraphCode.h"

#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"

namespace McpGraphCode
{
namespace
{
constexpr int32 MaxLines = 200;

// In place of the code those of its lines that hold one of Words, in any case, each with its graph and the event or function it
// stands in. A line is as the code has it, so an edit can find it. Of 76 scripts that read code in two days 32 did it for this.
int32 KeepLines(const TArray<FString>& Words, FJsonObject& Result)
{
    TArray<FString> Code;
    Result.GetStringField(TEXT("code")).ParseIntoArray(Code, TEXT("\n"), true);
    TArray<TSharedPtr<FJsonValue>> Rows;
    FString Graph, Entry;
    int32 Found = 0;
    for (const FString& Line : Code)
    {
        if (Line.StartsWith(TEXT("; graph ")))
        {
            Graph = Line.Mid(8);
            continue;
        }
        if (Line.StartsWith(TEXT("(event ")) || Line.StartsWith(TEXT("(fn ")))
        {
            Entry = Line.Mid(Line.StartsWith(TEXT("(fn ")) ? 4 : 7);
            int32 End = INDEX_NONE;
            Entry = Entry.FindChar(TEXT(' '), End) ? Entry.Left(End) : Entry;
        }
        if (!Words.ContainsByPredicate([&Line](const FString& Word) { return !Word.IsEmpty() && Line.Contains(Word); }) || ++Found > MaxLines)
        {
            continue;
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("graph"), Graph);
        Row->SetStringField(TEXT("entry"), Entry);
        Row->SetStringField(TEXT("text"), Line);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result.RemoveField(TEXT("code"));
    Result.SetArrayField(TEXT("lines"), Rows);
    Result.SetNumberField(TEXT("lineCount"), Found);
    if (Found > MaxLines)
    {
        Result.SetBoolField(TEXT("truncated"), true);
    }
    return Found;
}
} // namespace

bool HandleReadGraphAsCode(const McpBlueprintGraphHandlers::FActionContext& Context)
{
    if (Context.SubAction != TEXT("read_graph_as_code"))
    {
        return false;
    }
    UBlueprint* Blueprint = Context.Blueprint;
    FString Named, Entry;
    Context.Payload->TryGetStringField(TEXT("graphName"), Named);
    Context.Payload->TryGetStringField(TEXT("entry"), Entry);
    TArray<UEdGraph*> Graphs = !Named.IsEmpty() && Context.TargetGraph ? TArray<UEdGraph*>{Context.TargetGraph} : ReadGraphs(Blueprint);
    Graphs.RemoveAll([](const UEdGraph* Graph) { return Graph == nullptr; });
    // The name of no graph can only be an event's: it was refused with the graph to name instead, and the whole graph read then.
    const bool bNoGraph = !Named.IsEmpty() && !Context.TargetGraph;
    Entry = bNoGraph && Entry.IsEmpty() ? Named : Entry;
    TArray<FString> Entries;
    if (!Entry.IsEmpty())
    {
        // An event also goes by its function's name, as get_blueprint lists events (ReceiveHit is Collision|EventHit).
        const FString OfFunction = EntryOfEventFunction(Graphs, Entry);
        Entries.Add(OfFunction.IsEmpty() ? Entry : OfFunction);
        Graphs = GraphsHolding(Graphs, Entries[0]);
    }
    const TArray<FString> Words = McpHandlerUtils::GetStringArrayField(Context.Payload, TEXT("words"));
    const bool bCodeOnly = Words.Num() > 0 || GetJsonBoolField(Context.Payload, TEXT("codeOnly"));
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    TArray<FString> Names;
    const int32 NotInCode = ReadAsCode(Blueprint, Graphs, Entries, bCodeOnly, *Result, Names);
    if (NotInCode == INDEX_NONE && bNoGraph)
    {
        // Those a name reads: the graph inside a math or a collapsed node is no graph of the Blueprint's own, and a Blueprint
        // with seven math nodes was said to have seven graphs named MathExpression.
        TArray<UEdGraph*> Readable = Graphs;
        Readable.Append(Blueprint->MacroGraphs);
        Readable.RemoveAll([](const UEdGraph* Graph) { return Graph == nullptr; });
        Context.SendError(FString::Printf(TEXT("%s has no graph, and no event, named '%s'. Its graphs: %s; its entries: %s."), *Blueprint->GetName(), *Named,
                                          *FString::JoinBy(Readable, TEXT(", "), [](const UEdGraph* Graph) { return Graph->GetName(); }), *FString::Join(Names, TEXT(", "))),
                          TEXT("GRAPH_NOT_FOUND"));
        return true;
    }
    if (NotInCode == INDEX_NONE)
    {
        Context.SendError(FString::Printf(TEXT("%s has no event or function '%s'. Its entries: %s."), *Blueprint->GetName(), *Entry,
                                          *FString::Join(Names, TEXT(", "))), TEXT("ENTRY_NOT_FOUND"));
        return true;
    }
    Context.NameBlueprint(Result, false);
    if (Words.Num() > 0)
    {
        const int32 Found = KeepLines(Words, *Result);
        Context.SendResponse(FString::Printf(TEXT("%d line(s) of %s's code hold one of these."), Found, *Blueprint->GetName()), Result);
        return true;
    }
    const FString Unreached = NotInCode > 0 ? FString::Printf(TEXT(", %d not reached from any event or function"), NotInCode) : FString();
    Context.SendResponse(FString::Printf(TEXT("%s as code: %d graph(s), %d node(s)%s."), *Blueprint->GetName(), Result->GetArrayField(TEXT("graphs")).Num(),
                                         static_cast<int32>(Result->GetNumberField(TEXT("nodeCount"))), *Unreached), Result);
    return true;
}
} // namespace McpGraphCode
