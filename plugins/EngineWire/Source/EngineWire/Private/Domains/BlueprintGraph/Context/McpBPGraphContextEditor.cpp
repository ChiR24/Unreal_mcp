#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_Event.h"
#include "Domains/BlueprintGraph/Code/McpGraphCode.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"

namespace McpBlueprintGraphHandlers
{

// The nodes of Graph whose GUID is Id or starts with it. Callers often quote a shortened GUID, so 8 or more of its hex
// digits are taken, and so is the id read_graph_as_code prints (n and 6 or more of them). Any other text finds none.
static void AddNodesByGuid(const UEdGraph* Graph, const FString& Id, TArray<UEdGraphNode*>& Out)
{
    const FString Start = McpGraphCode::IsNodeTag(Id) ? Id.Mid(1) : Id;
    bool bHex = Start.Len() >= 8 || Start.Len() < Id.Len();
    for (const TCHAR C : Start)
    {
        bHex = bHex && FChar::IsHexDigit(C);
    }
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (bHex && Node && Node->NodeGuid.ToString().StartsWith(Start, ESearchCase::IgnoreCase))
        {
            Out.AddUnique(Node);
        }
    }
}

UEdGraphNode* FActionContext::FindNode(const FString& Id) const
{
    if (Id.IsEmpty())
    {
        return nullptr;
    }

    for (UEdGraphNode* Node : TargetGraph->Nodes)
    {
        if (Node &&
            (Node->NodeGuid.ToString().Equals(Id, ESearchCase::IgnoreCase) ||
             Node->GetName().Equals(Id, ESearchCase::IgnoreCase)))
        {
            return Node;
        }
    }

    // A start two nodes share finds neither: the full 32-digit id is always available (inspect_graph).
    TArray<UEdGraphNode*> Found;
    AddNodesByGuid(TargetGraph, Id, Found);
    return Found.Num() == 1 ? Found[0] : nullptr;
}

TArray<UEdGraphNode*> FActionContext::FindNodesAnywhere(const FString& Id, bool bByName) const
{
    TArray<UEdGraph*> Graphs;
    if (Blueprint)
    {
        Blueprint->GetAllGraphs(Graphs);
    }
    TArray<UEdGraphNode*> Found;
    for (const UEdGraph* Graph : Graphs)
    {
        if (Graph)
        {
            AddNodesByGuid(Graph, Id, Found);
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (bByName && Node && Node->GetName().Equals(Id, ESearchCase::IgnoreCase))
                {
                    Found.AddUnique(Node);
                }
            }
        }
    }
    return Found;
}

UEdGraphPin* FActionContext::FindPin(
    UEdGraphNode* Node,
    const FString& PinName) const
{
    if (!Node || PinName.IsEmpty())
    {
        return nullptr;
    }

    FString CleanPinName;
    if (!PinName.Split(TEXT("."), nullptr, &CleanPinName))
    {
        CleanPinName = PinName;
    }

    auto MatchPin = [Node](const FString& Candidate) -> UEdGraphPin*
    {
        if (UEdGraphPin* Pin = Node->FindPin(*Candidate))
        {
            return Pin;
        }
        for (UEdGraphPin* Pin : Node->Pins)
        {
            if (Pin &&
                (Pin->PinName.ToString().Equals(
                     Candidate,
                     ESearchCase::IgnoreCase) ||
                 Pin->GetDisplayName().ToString().Equals(
                     Candidate,
                     ESearchCase::IgnoreCase)))
            {
                return Pin;
            }
        }
        // A cast's output is "AsPrimitive Component": a name that drops its spaces or underscores still matches.
        const FString Squashed = McpPlainKey(Candidate);
        for (UEdGraphPin* Pin : Node->Pins)
            if (Pin && (McpPlainKey(Pin->PinName.ToString()).Equals(Squashed, ESearchCase::IgnoreCase) ||
                        McpPlainKey(Pin->GetDisplayName().ToString()).Equals(Squashed, ESearchCase::IgnoreCase))) return Pin;
        return nullptr;
    };

    if (UEdGraphPin* Pin = MatchPin(CleanPinName))
    {
        return Pin;
    }

    FString UnderscorePinName = CleanPinName;
    UnderscorePinName.ReplaceCharInline(TEXT(' '), TEXT('_'));
    if (!UnderscorePinName.Equals(
            CleanPinName,
            ESearchCase::CaseSensitive))
    {
        return MatchPin(UnderscorePinName);
    }
    // A latent or macro node names its own exec input (MoveComponentTo:
    // Move/Stop/Return, ForEachLoop: Exec), so a wire into "execute" missed
    // although the intent is plain. Take the node's first exec input.
    if (CleanPinName.Equals(TEXT("execute"), ESearchCase::IgnoreCase))
    {
        for (UEdGraphPin* Pin : Node->Pins)
        {
            if (Pin && Pin->Direction == EGPD_Input &&
                Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
            {
                return Pin;
            }
        }
    }
    return nullptr;
}

static UEdGraph* FindTargetGraph(
    UBlueprint* Blueprint,
    const FString& GraphName)
{
    UEdGraph* TargetGraph = nullptr;
    if (GraphName.IsEmpty() ||
        GraphName.Equals(TEXT("EventGraph"), ESearchCase::IgnoreCase))
    {
        if (Blueprint->UbergraphPages.Num() > 0)
        {
            TargetGraph = Blueprint->UbergraphPages[0];
        }
    }
    else
    {
        // A function graph first, then an event graph of that name.
        TargetGraph = McpBlueprintUtils::FindGraphNamed(Blueprint->FunctionGraphs, GraphName);
        if (!TargetGraph)
        {
            TargetGraph = McpBlueprintUtils::FindGraphNamed(Blueprint->UbergraphPages, GraphName);
        }
    }

    if (!TargetGraph)
    {
        TArray<UEdGraph*> AllGraphs;
        Blueprint->GetAllGraphs(AllGraphs);
        for (UEdGraph* Graph : AllGraphs)
        {
            if (Graph && Graph->GetName() == GraphName)
            {
                TargetGraph = Graph;
                break;
            }
        }
    }
    return TargetGraph;
}

// A bare "not found" named nothing that would work. List the graphs, and catch
// the usual miss: the name is an event, which lives INSIDE an event graph.
static FString DescribeMissingGraph(UBlueprint* Blueprint, const FString& GraphName)
{
    TArray<UEdGraph*> AllGraphs;
    Blueprint->GetAllGraphs(AllGraphs);
    TArray<FString> Names;
    for (UEdGraph* Graph : AllGraphs)
    {
        Names.AddUnique(Graph->GetName());
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            const UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
            if (Event && Event->GetFunctionName().ToString().Equals(GraphName, ESearchCase::IgnoreCase))
            {
                return FString::Printf(TEXT("'%s' is an event inside graph '%s', not a graph: pass graphName '%s' (inspect_graph filter '%s' finds the event)."),
                    *GraphName, *Graph->GetName(), *Graph->GetName(), *Event->GetNodeTitle(ENodeTitleType::ListView).ToString());
            }
        }
    }
    return FString::Printf(TEXT("Could not find graph '%s' in blueprint. Its graphs: %s."), *GraphName, *FString::Join(Names, TEXT(", ")));
}

bool PrepareBlueprintAndGraph(FActionContext& Context, bool bRequireGraph)
{
    FString AssetPath = GetJsonStringField(Context.Payload, TEXT("blueprintPath"));

    const FString AssetPathAsGiven = AssetPath;
    AssetPath = SanitizeProjectRelativePath(AssetPath);
    if (AssetPath.IsEmpty())
    {
        Context.SendError(
            McpPathRefusalMessage(TEXT("blueprintPath"), AssetPathAsGiven),
            TEXT("INVALID_PATH"));
        return false;
    }

    FString NormalizedPath;
    FString LoadError;
    Context.Blueprint =
        LoadBlueprintAsset(AssetPath, NormalizedPath, LoadError);
    if (!Context.Blueprint)
    {
        Context.SendError(
            LoadError.IsEmpty()
                ? FString::Printf(
                      TEXT("Could not load blueprint at path: %s"),
                      *AssetPath)
                : LoadError,
            TEXT("ASSET_NOT_FOUND"));
        return false;
    }

    FString GraphName;
    Context.Payload->TryGetStringField(TEXT("graphName"), GraphName);
    Context.TargetGraph = FindTargetGraph(Context.Blueprint, GraphName);
    // With no graph named, the node says which: a function graph's node was looked for in the event graph alone.
    FString NodeId = McpGetFirstStringField(Context.Payload, {TEXT("nodeId"), TEXT("nodeGuid"), TEXT("fromNodeId"), TEXT("sourceNode")});
    const TArray<TSharedPtr<FJsonValue>>* NodeIds = nullptr;
    if (NodeId.IsEmpty() && Context.Payload->TryGetArrayField(TEXT("nodeIds"), NodeIds) && NodeIds && NodeIds->Num() > 0)
    {
        McpHandlerUtils::TryGetJsonValueString((*NodeIds)[0], NodeId);
    }
    if (GraphName.IsEmpty() && !(Context.TargetGraph && Context.FindNode(NodeId)))
    {
        const TArray<UEdGraphNode*> Held = Context.FindNodesAnywhere(NodeId);
        Context.TargetGraph = Held.Num() == 1 ? Held[0]->GetGraph() : Context.TargetGraph;
    }
    // An event's name, which read_graph_as_code takes for a graph's and reads the event alone: its graph, and in that the event.
    const bool bWrites = Context.SubAction == TEXT("write_graph_from_code");
    for (int32 At = 0; bWrites && !Context.TargetGraph && At < Context.Blueprint->UbergraphPages.Num(); ++At)
    {
        UEdGraph* const Page = Context.Blueprint->UbergraphPages[At];
        const FString Event = Page ? McpGraphCode::EntryOfEventFunction({Page}, GraphName) : FString();
        if (!Event.IsEmpty())
        {
            Context.TargetGraph = Page;
            Context.Payload->SetStringField(TEXT("entry"), GetJsonStringField(Context.Payload, TEXT("entry"), Event));
        }
    }
    if (!Context.TargetGraph && bRequireGraph)
    {
        Context.SendError(DescribeMissingGraph(Context.Blueprint, GraphName), TEXT("GRAPH_NOT_FOUND"));
        return false;
    }
    return true;
}

}