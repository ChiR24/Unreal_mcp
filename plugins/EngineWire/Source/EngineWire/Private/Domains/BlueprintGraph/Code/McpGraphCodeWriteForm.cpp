#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/BlueprintGraph/McpBPGraphBatchSteps.h"
#include "EdGraph/EdGraph.h"
#include "Foundation/GraphLayout/McpGraphNodeExtent.h"
#include "Foundation/GraphLayout/McpLayered.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionResult.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGraphCode
{
namespace Write
{
namespace WriteFormParts
{
// Left of and below everything in the graph: where a made entry starts.
FVector2D FreeSpot(const UEdGraph* Graph)
{
    float Left = TNumericLimits<float>::Max();
    float Bottom = -TNumericLimits<float>::Max();
    for (const UEdGraphNode* Node : Graph->Nodes)
    {
        float Width = 0.0f;
        float Height = 0.0f;
        if (Node)
        {
            McpGraphLayout::EstimateNodeExtent(*Node, Width, Height);
            Left = FMath::Min(Left, static_cast<float>(Node->NodePosX));
            Bottom = FMath::Max(Bottom, Node->NodePosY + Height);
        }
    }
    return Bottom > -TNumericLimits<float>::Max() ? FVector2D(Left, Bottom + 200.0f) : FVector2D::ZeroVector;
}

// A form that kept nodes: its new ones go beside the nodes they are wired to, as arrange_nodes settles them, and those
// with no settled neighbour are laid out at the entry; kept nodes stay where they were.
float SettleBeside(UBlueprint* Blueprint, const TArray<UEdGraphNode*>& Nodes, const TSet<UEdGraphNode*>& Kept)
{
    McpBlueprintGraphHandlers::GraphBatch::FBatchState State;
    for (int32 At = 1; At < Nodes.Num(); ++At)
    {
        if (!Kept.Contains(Nodes[At]))
        {
            Nodes[At]->NodePosX = -1000000 - At * 480;
            Nodes[At]->NodePosY = -1000000;
            State.AutoPlacedGuids.Add(Nodes[At]->NodeGuid.ToString());
        }
    }
    TArray<UEdGraphNode*> Rest = McpBlueprintGraphHandlers::GraphBatch::SettleAutoPlacedNodes(Blueprint, State);
    Rest.Insert(Nodes[0], 0);
    return McpLayered::LayoutNodes(Rest);
}

// Epic's _uses_symbol: the symbol anywhere in the forms.
bool UsesSymbol(const TArray<FSExpr>& Forms, const TCHAR* Name)
{
    return Forms.ContainsByPredicate([Name](const FSExpr& Item)
                                     { return (Item.Type == FSExpr::EType::Symbol && Item.Text.Equals(Name, ESearchCase::CaseSensitive)) || UsesSymbol(Item.Items, Name); });
}
} // namespace WriteFormParts

UEdGraphNode* FTranspiler::Entry(const FSExpr& Form, UEdGraphNode* Existing)
{
    Line = Form.Line;
    // An event the menu files outside Add Event (an Enhanced Input action's) is named by its own menu id.
    const FString Name = FormName(Form);
    const bool bOwnId = Name.Contains(TEXT("|")) && !FindMenuEntry(Menu, TEXT("AddEvent|") + Name, false) && FindMenuEntry(Menu, Name, false);
    const auto Before = Graph->Nodes;
    UEdGraphNode* Node = Existing ? Existing : Create(bOwnId ? Name : TEXT("AddEvent|") + Name);
    // An event the Blueprint has on another page comes back from its spawner instead of a new one.
    if (Node && Node->GetGraph() != Graph)
    {
        Fail(FString::Printf(TEXT("%s is in graph %s: write it there (graphName %s)."), *FormName(Form), *Node->GetGraph()->GetName(),
                             *Node->GetGraph()->GetName()));
        return nullptr;
    }
    // So does one of this page, under a name the plan did not know it by: its old body would be cut loose without a word.
    if (const UK2Node* There = !Existing && Before.Contains(Node) ? Cast<UK2Node>(Node) : nullptr)
    {
        Fail(FString::Printf(TEXT("%s is the graph's event %s: name it so, as read_graph_as_code prints it."), *Name, *EntryName(TypeIdOf(There))));
        return nullptr;
    }
    return Node;
}

// Epic's transpile: the entry's outputs bound by their pin names; an (fn) head's names must be among them (an (event)
// head's list is only skipped); one self node per form whose body uses self.
bool FTranspiler::Body(const FSExpr& Form, UEdGraphNode* InEntry)
{
    Line = Form.Line;
    const int32 Start = BodyStart(Form);
    FBindings Bindings;
    for (UEdGraphPin* Out : DataPins(InEntry, false))
    {
        Bindings.Add(Out->PinName.ToString(), Out);
    }
    TArray<FString> Missing;
    const bool bFunction = Form.Items[0].Text == TEXT("fn");
    for (int32 At = 0; bFunction && At < Form.Items[2].Items.Num(); ++At)
    {
        if (!Bindings.Contains(Form.Items[2].Items[At].Text))
        {
            Missing.Add(Form.Items[2].Items[At].Text);
        }
    }
    if (Missing.Num() > 0)
    {
        return Fail(FString::Printf(TEXT("Function parameter(s) not found in graph: %s (code names a function's inputs; add_function makes them)."),
                                    *FString::Join(Missing, TEXT(", "))));
    }
    const TArray<FSExpr> Statements(Form.Items.GetData() + Start, Form.Items.Num() - Start);
    if (!Bindings.Contains(TEXT("self")) && WriteFormParts::UsesSymbol(Statements, TEXT("self")))
    {
        const TArray<UEdGraphPin*> Self = DataPins(Create(TEXT("Variables|Getareferencetoself")), false);
        if (Self.Num() == 0)
        {
            return false;
        }
        Bindings.Add(TEXT("self"), Self[0]);
    }
    // A Select of literals whose result nothing wired still gets them (Make Literal nodes).
    return EntryBody(InEntry, Form, Start, Bindings) && SetWaitingLiterals(nullptr);
}

// A return node is matched by class: the menu calls it Add Return Node..., the node itself Return Node.
UEdGraphNode* FTranspiler::ReusableOf(const FString& TypeId) const
{
    if (StatementTag.IsEmpty())
    {
        return nullptr;
    }
    const FString Prefix = StatementTag.Mid(1).ToLower();
    for (UEdGraphNode* Node : Reusable)
    {
        // The id first: a variable's kind is a menu lookup (TypeIdOf).
        const UK2Node* K2 = Node->NodeGuid.ToString().ToLower().StartsWith(Prefix) ? Cast<UK2Node>(Node) : nullptr;
        if (K2 && (K2->IsA<UK2Node_FunctionResult>() ? TypeId == TEXT("|AddReturnNode...") : MenuTitleKey(TypeIdOf(K2)) == MenuTitleKey(TypeId)))
        {
            return Node;
        }
    }
    return nullptr;
}

UEdGraphNode* FTranspiler::Reuse(const FString& TypeId)
{
    UEdGraphNode* Found = ReusableOf(TypeId);
    if (!Found)
    {
        return nullptr;
    }
    StatementTag.Reset();
    Reusable.Remove(Found);
    Kept.Add(Found);
    Graph->GetSchema()->BreakNodeLinks(*Found);
    for (UEdGraphPin* Pin : DataPins(Found, true))
    {
        Graph->GetSchema()->ResetPinToAutogeneratedDefaultValue(Pin, false);
    }
    Made.Add(Found, Line);
    return Found;
}

// A goto names a statement of this code, else a node the graph keeps (an event the code does not rewrite); an old-body
// node about to go is no target. The graph is searched only by an id of the reader's shape: "(goto a)" left an empty
// prefix, which every GUID starts with, and went to the first node of the graph.
bool FTranspiler::ResolveGotos()
{
    for (const FGoto& Goto : Gotos)
    {
        Line = Goto.Line;
        UEdGraphNode* const* Claimed = Tagged.Find(Goto.Tag);
        UEdGraphNode* Target = Claimed ? *Claimed : nullptr;
        int32 Sharing = 0;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (!Claimed && IsNodeTag(Goto.Tag) && Node && !Reusable.Contains(Node) &&
                Node->NodeGuid.ToString().ToLower().StartsWith(Goto.Tag.Mid(1).ToLower()))
            {
                Target = ++Sharing == 1 ? Node : nullptr;
            }
        }
        if (Sharing > 1)
        {
            return Fail(FString::Printf(TEXT("(goto %s): %d nodes of the graph share that id; write more of its digits."), *Goto.Tag, Sharing));
        }
        UEdGraphPin* In = Target ? ExecPin(Target, true, Goto.Pin) : nullptr;
        if (!In)
        {
            return Fail(Target ? FString::Printf(TEXT("(goto %s %s): that node has no exec input %s."), *Goto.Tag, *Goto.Pin, *Goto.Pin)
                               : FString::Printf(TEXT("(goto %s): neither this code nor the graph has a node with that id."), *Goto.Tag));
        }
        for (UEdGraphPin* Out : Goto.From)
        {
            if (!Connect(Out, In))
            {
                return false;
            }
        }
    }
    return true;
}

// Every entry before any body: a custom event the code makes has no function to call until the skeleton is regenerated,
// and the menu offers the calls to it after that (CallFunction|Name, as read_graph_as_code prints one).
bool BuildForms(UBlueprint* Blueprint, const TArray<FSExpr>& Forms, TArray<FMenuEntry>& Candidates, const TSet<FString>& Titles,
                FGraphPlan& Plan, TMap<UEdGraphNode*, int32>& Made, TArray<TSharedPtr<FJsonValue>>& FormRows, FString& OutError)
{
    using namespace WriteFormParts;
    FTranspiler Transpiler(Blueprint, Plan.Graph, Candidates, Titles);
    Transpiler.Reusable.Append(Plan.Old);
    FVector2D Spot = FreeSpot(Plan.Graph);
    TArray<UEdGraphNode*> Entries;
    bool bNewEvent = false;
    for (int32 At = 0; At < Plan.Forms.Num(); ++At)
    {
        Entries.Add(Transpiler.Entry(Forms[Plan.Forms[At]], Plan.Entries[At]));
        if (!Entries.Last())
        {
            OutError = Transpiler.Error;
            return false;
        }
        bNewEvent = bNewEvent || (!Plan.Entries[At] && Entries.Last()->IsA<UK2Node_CustomEvent>());
    }
    if (bNewEvent)
    {
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    }
    TArray<TArray<UEdGraphNode*>> FormNodes;
    for (int32 At = 0; At < Plan.Forms.Num(); ++At)
    {
        const FSExpr& Form = Forms[Plan.Forms[At]];
        TSet<UEdGraphNode*> Earlier;
        Transpiler.Made.GetKeys(Earlier);
        if (BodyStart(Form) < Form.Items.Num() && !Transpiler.Body(Form, Entries[At]))
        {
            OutError = Transpiler.Error;
            return false;
        }
        TArray<UEdGraphNode*>& Nodes = FormNodes.AddDefaulted_GetRef();
        Nodes.Add(Entries[At]);
        for (const TPair<UEdGraphNode*, int32>& Each : Transpiler.Made)
        {
            if (!Earlier.Contains(Each.Key))
            {
                Nodes.Add(Each.Key);
            }
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("form"), Form.Items[0].Text + TEXT(" ") + FormName(Form));
        Row->SetStringField(TEXT("graph"), Plan.Graph->GetName());
        Row->SetNumberField(TEXT("nodes"), Nodes.Num() - 1);
        Row->SetBoolField(TEXT("entryMade"), Plan.bMade || Plan.Entries[At] == nullptr);
        if (Transpiler.TakenAs.Num() > 0) Row->SetArrayField(TEXT("takenAs"), McpHandlerUtils::ToJsonStringArray(Transpiler.TakenAs));
        Transpiler.TakenAs.Reset();
        FormRows.Add(MakeShared<FJsonValueObject>(Row));
    }
    if (!Transpiler.ResolveGotos())
    {
        OutError = Transpiler.Error;
        return false;
    }
    Plan.Old.RemoveAll([&Transpiler](UEdGraphNode* Node) { return Transpiler.Kept.Contains(Node); });
    Plan.Kept = Transpiler.Kept.Num();
    // ponytail: each form is laid out at its entry, so a body that grew can reach a neighbouring event's nodes;
    // arrange_nodes moves them apart. Lay out the whole graph if that turns out common.
    for (int32 At = 0; At < FormNodes.Num(); ++At)
    {
        if (!Plan.Entries[At])
        {
            FormNodes[At][0]->NodePosX = FMath::RoundToInt(Spot.X);
            FormNodes[At][0]->NodePosY = FMath::RoundToInt(Spot.Y);
        }
        const bool bKeptAny = FormNodes[At].ContainsByPredicate([&Transpiler](UEdGraphNode* Node) { return Transpiler.Kept.Contains(Node); });
        const float Bottom = bKeptAny ? SettleBeside(Blueprint, FormNodes[At], Transpiler.Kept) : McpLayered::LayoutNodes(FormNodes[At]);
        if (!Plan.Entries[At])
        {
            Spot.Y = Bottom + 200.0f;
        }
    }
    Plan.Entries = Entries;
    Made.Append(Transpiler.Made);
    return true;
}
} // namespace Write
} // namespace McpGraphCode
