#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "K2Node.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGraphCode
{
namespace ReadLimits
{
// The lists name every node and link; past these a reply says so instead of growing without end.
constexpr int32 MaxListedNodes = 500;
constexpr int32 MaxListedLinks = 1000;
} // namespace ReadLimits

TArray<UEdGraph*> ReadGraphs(const UBlueprint* Blueprint)
{
    TArray<UEdGraph*> Graphs;
    Graphs.Append(Blueprint->UbergraphPages);
    Graphs.Append(Blueprint->FunctionGraphs);
    Graphs.RemoveAll([](const UEdGraph* Graph) { return Graph == nullptr; });
    return Graphs;
}

namespace
{
// Reads[i] is Graphs[i]; each id is shortened over every node of the Blueprint's whole read (ReadGraphs) as well, so a read
// of one graph or entry, a write's read-back and a refused write's rows name a node as a read of the whole Blueprint does.
// Shortened over the graphs read alone, an id could come out shorter than the one a whole read gave.
void ShortenIdsAsRead(const UBlueprint* Blueprint, const TArray<UEdGraph*>& Graphs, TArray<FGraph>& Reads)
{
    const int32 Read = Reads.Num();
    FGraph& Others = Reads.AddDefaulted_GetRef();
    for (const UEdGraph* Graph : Blueprint ? ReadGraphs(Blueprint) : TArray<UEdGraph*>())
    {
        for (const UEdGraphNode* Node : !Graphs.Contains(Graph) ? Graph->Nodes : TArray<UEdGraphNode*>())
        {
            // The nodes Snapshot reads: every K2 node.
            if (Cast<UK2Node>(Node))
            {
                Others.Nodes.AddDefaulted_GetRef().Guid = Node->NodeGuid.ToString();
            }
        }
    }
    ShortenIds(Reads);
    Reads.SetNum(Read);
}
} // namespace

TMap<FString, FString> IdsAsRead(UEdGraph* Graph)
{
    TArray<FGraph> Reads = {Snapshot(Graph)};
    ShortenIdsAsRead(FBlueprintEditorUtils::FindBlueprintForGraph(Graph), {Graph}, Reads);
    TMap<FString, FString> Ids;
    for (const FNode& Node : Reads[0].Nodes)
    {
        Ids.Add(Node.Guid, Node.Id);
    }
    return Ids;
}

int32 ReadAsCode(UBlueprint* Blueprint, const TArray<UEdGraph*>& Graphs, const TArray<FString>& Entries, bool bCodeOnly,
                 FJsonObject& Result, TArray<FString>& OutNames)
{
    TArray<FString> Code;
    TArray<FString> Warnings;
    TArray<TSharedPtr<FJsonValue>> GraphRows;
    TArray<TSharedPtr<FJsonValue>> NodeRows;
    TArray<TSharedPtr<FJsonValue>> LinkRows;
    int32 NodeCount = 0;
    int32 LinkCount = 0;
    int32 NotInCode = 0;
    TArray<FGraph> Reads;
    for (UEdGraph* Graph : Graphs)
    {
        Reads.Add(Snapshot(Graph));
    }
    ShortenIdsAsRead(Blueprint, Graphs, Reads);
    ExpandTypeIds(Blueprint, Graphs, Reads);
    TArray<TSet<int32>> PlacedIn;
    for (int32 GraphAt = 0; GraphAt < Graphs.Num(); ++GraphAt)
    {
        Code.Add(TEXT("; graph ") + Graphs[GraphAt]->GetName());
        Code.Add(Decompile(Reads[GraphAt], PlacedIn.AddDefaulted_GetRef(), Warnings));
    }
    FString Text = FString::Join(Code, TEXT("\n"));
    TSet<FString> Heads;
    if (Entries.Num() > 0)
    {
        Text = KeepEntry(Text, Entries, Heads, OutNames);
        if (Text.IsEmpty())
        {
            return INDEX_NONE;
        }
    }
    for (int32 GraphAt = 0; GraphAt < Graphs.Num(); ++GraphAt)
    {
        UEdGraph* Graph = Graphs[GraphAt];
        const FGraph& Read = Reads[GraphAt];
        const TSet<int32>& Placed = PlacedIn[GraphAt];
        // With entries, the nodes listed are what runs from them and the values that reads.
        TSet<int32> Shown;
        for (int32 At = 0; At < Read.Nodes.Num(); ++At)
        {
            if (Entries.Num() == 0)
            {
                Shown.Add(At);
            }
            else if (Heads.Contains(Read.Nodes[At].Id))
            {
                Shown.Append(Reach(Read, At));
            }
        }
        if (Entries.Num() > 0 && Shown.Num() == 0)
        {
            continue;
        }
        TArray<TSharedPtr<FJsonValue>> Missing;
        for (int32 At = 0; At < Read.Nodes.Num(); ++At)
        {
            const FNode& Node = Read.Nodes[At];
            // A reroute is never printed: the text runs through it.
            if (!Placed.Contains(At) && Node.Kind != EKind::Knot && Entries.Num() == 0)
            {
                Missing.Add(MakeShared<FJsonValueString>(Node.Id));
            }
            if (!Shown.Contains(At))
            {
                continue;
            }
            ++NodeCount;
            if (!bCodeOnly && NodeRows.Num() < ReadLimits::MaxListedNodes)
            {
                TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("id"), Node.Id);
                Row->SetStringField(TEXT("nodeId"), Node.Guid);
                Row->SetStringField(TEXT("type"), Node.TypeId);
                if (!Node.Function.IsEmpty())
                {
                    Row->SetStringField(TEXT("function"), Node.Function);
                }
                NodeRows.Add(MakeShared<FJsonValueObject>(Row));
            }
            for (const FPin& Pin : Node.Outs)
            {
                for (const FPinRef& To : Pin.Links)
                {
                    ++LinkCount;
                    if (!bCodeOnly && LinkRows.Num() < ReadLimits::MaxListedLinks)
                    {
                        const FNode& Target = Read.Nodes[To.Node];
                        LinkRows.Add(MakeShared<FJsonValueString>(
                            FString::Printf(TEXT("%s.%s -> %s.%s"), *Node.Id, *Pin.Name, *Target.Id, *Target.Ins[To.Pin].Name)));
                    }
                }
            }
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Graph->GetName());
        Row->SetStringField(TEXT("kind"), Blueprint->UbergraphPages.Contains(Graph) ? TEXT("event_graph")
                                          : Blueprint->FunctionGraphs.Contains(Graph) ? TEXT("function")
                                          : Blueprint->MacroGraphs.Contains(Graph) ? TEXT("macro") : TEXT("graph"));
        Row->SetNumberField(TEXT("nodes"), Read.Nodes.Num());
        if (Missing.Num() > 0)
        {
            Row->SetArrayField(TEXT("notInCode"), Missing);
        }
        GraphRows.Add(MakeShared<FJsonValueObject>(Row));
        NotInCode += Missing.Num();
    }

    Result.SetStringField(TEXT("code"), Text);
    Result.SetArrayField(TEXT("graphs"), GraphRows);
    Result.SetNumberField(TEXT("nodeCount"), NodeCount);
    Result.SetNumberField(TEXT("linkCount"), LinkCount);
    // With codeOnly the lists, up to 1500 rows beside the text, are left out; the counts stay.
    if (!bCodeOnly)
    {
        Result.SetArrayField(TEXT("nodes"), NodeRows);
        Result.SetArrayField(TEXT("links"), LinkRows);
        if (NodeRows.Num() < NodeCount || LinkRows.Num() < LinkCount)
        {
            Result.SetBoolField(TEXT("truncated"), true);
        }
    }
    if (Warnings.Num() > 0)
    {
        Result.SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(Warnings));
    }
    return NotInCode;
}

namespace Write
{
// The entries the code wrote read back into Result as read_graph_as_code reads them by entry (code, nodes, links and their
// counts): the whole graphs read back made a one-form edit of a 64-node event graph answer with all 64 nodes. codeOnly
// leaves nodes and links out, as it does for read_graph_as_code: a 200-node function wrote back 25 KB of them.
void ReadBack(UBlueprint* Blueprint, const TArray<FGraphPlan>& Plans, bool bCodeOnly, FJsonObject& Result)
{
    TArray<UEdGraph*> Graphs;
    TArray<FString> Written;
    for (const FGraphPlan& Plan : Plans)
    {
        Graphs.Add(Plan.Graph);
        for (const UEdGraphNode* Entry : Plan.Entries)
        {
            if (const UK2Node* Node = Cast<UK2Node>(Entry))
            {
                Written.Add(EntryName(TypeIdOf(Node)));
            }
        }
    }
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, Graphs, Written, bCodeOnly, *Read, Names);
    for (const TCHAR* Field : {TEXT("code"), TEXT("nodes"), TEXT("links"), TEXT("nodeCount"), TEXT("linkCount"), TEXT("truncated")})
    {
        if (const TSharedPtr<FJsonValue> Value = Read->TryGetField(Field))
        {
            Result.SetField(Field, Value);
        }
    }
}
} // namespace Write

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
    bool bCodeOnly = false;
    Context.Payload->TryGetBoolField(TEXT("codeOnly"), bCodeOnly);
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
    const FString Unreached = NotInCode > 0 ? FString::Printf(TEXT(", %d not reached from any event or function"), NotInCode) : FString();
    Context.SendResponse(FString::Printf(TEXT("%s as code: %d graph(s), %d node(s)%s."), *Blueprint->GetName(), Result->GetArrayField(TEXT("graphs")).Num(),
                                         static_cast<int32>(Result->GetNumberField(TEXT("nodeCount"))), *Unreached), Result);
    return true;
}
} // namespace McpGraphCode
