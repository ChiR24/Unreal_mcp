// Copyright (c) 2025 EngineWire Contributors
//
// The graph IR (EngineWire's Public/McpGraphIr.h) over a PCG graph: one graph, named Graph. A node's id is its object
// name in the graph; its kind is its settings class; its settings are props in export text (a PCG pin takes no default:
// what a node does is its settings). The graph's own Input and Output nodes are read and wired like any other but are
// neither added nor removed. Edits go through UPCGGraph, as the PCG editor makes them.

#include "McpPCGGraphIr.h"

#include "Foundation/BridgeHelpers/Properties/McpPropRefGuard.h"

#if MCP_HAS_PCG
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "ScopedTransaction.h"

namespace McpPCGGraphIrDetail
{
bool IsSetting(const FProperty& Property)
{
	const UClass* Owner = Property.GetOwnerClass();
	return Property.HasAnyPropertyFlags(CPF_Edit) && !Property.HasAnyPropertyFlags(CPF_Transient | CPF_EditConst) && Owner &&
		Owner != UPCGSettings::StaticClass() && Owner != UPCGSettingsInterface::StaticClass();
}

UPCGNode* FindNode(const UPCGGraph& Graph, const FString& Id)
{
	for (UPCGNode* Node : Graph.GetNodes())
	{
		if (Node && Node->GetName() == Id)
		{
			return Node;
		}
	}
	UPCGNode* Input = Graph.GetInputNode();
	UPCGNode* Output = Graph.GetOutputNode();
	return Input && Input->GetName() == Id ? Input : Output && Output->GetName() == Id ? Output : nullptr;
}

void ExportNode(const UPCGNode& Node, FMcpIrGraph& Graph)
{
	FMcpIrNode& Row = Graph.Nodes.AddDefaulted_GetRef();
	const UPCGSettings* Settings = Node.GetSettings();
	Row.Id = Node.GetName();
	Row.Kind = Settings ? Settings->GetClass()->GetName() : FString();
#if WITH_EDITOR
	Row.Title = Settings ? Settings->GetDefaultNodeTitle().ToString() : Row.Id;
#endif
	int32 X = 0, Y = 0;
	Node.GetNodePosition(X, Y);
	Row.Position = FVector2D(X, Y);
	for (const UPCGPin* Pin : Node.GetInputPins())
	{
		Row.Pins.Add({Pin->Properties.Label.ToString(), false, TEXT("data"), FString()});
	}
	for (const UPCGPin* Pin : Node.GetOutputPins())
	{
		Row.Pins.Add({Pin->Properties.Label.ToString(), true, TEXT("data"), FString()});
		for (const UPCGEdge* Edge : Pin->Edges)
		{
			const UPCGPin* Other = Edge ? Edge->GetOtherPin(Pin) : nullptr;
			if (Other && Other->Node)
			{
				Graph.Edges.Add({Row.Id, Pin->Properties.Label.ToString(), Other->Node->GetName(), Other->Properties.Label.ToString()});
			}
		}
	}
	for (TFieldIterator<FProperty> It(Settings ? Settings->GetClass() : nullptr); Settings && It; ++It)
	{
		if (IsSetting(**It))
		{
			FString Text;
			It->ExportTextItem_Direct(Text, It->ContainerPtrToValuePtr<void>(Settings), nullptr, const_cast<UPCGSettings*>(Settings), PPF_None);
			Row.Props.Add(It->GetName(), Text);
		}
	}
}
} // namespace McpPCGGraphIrDetail

bool FMcpPCGGraphIrAdapter::CanRead(const UObject& Asset) const
{
	return Asset.IsA<UPCGGraph>();
}

bool FMcpPCGGraphIrAdapter::Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const
{
	const UPCGGraph* Source = CastChecked<UPCGGraph>(&Asset);
	Out.Asset = Asset.GetPathName();
	Out.Family = Family();
	FMcpIrGraph& Graph = Out.Graphs.AddDefaulted_GetRef();
	Graph.Name = TEXT("Graph");
	for (const UPCGNode* Node : {Source->GetInputNode(), Source->GetOutputNode()})
	{
		if (Node)
		{
			McpPCGGraphIrDetail::ExportNode(*Node, Graph);
		}
	}
	for (const UPCGNode* Node : Source->GetNodes())
	{
		if (Node)
		{
			McpPCGGraphIrDetail::ExportNode(*Node, Graph);
		}
	}
	return true;
}

bool FMcpPCGGraphIrAdapter::ApplyOne(UPCGGraph& Graph, const FMcpIrOp& Op, FMcpIrApplyResult& Result) const
{
	if (Op.Op == EMcpIrOp::AddNode)
	{
		UClass* Class = UClass::TryFindTypeSlow<UClass>(Op.Kind, EFindFirstObjectOptions::ExactClass);
		if (!Class || !Class->IsChildOf(UPCGSettings::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
		{
			Result.Error = FString::Printf(TEXT("'%s' is not a PCG settings class"), *Op.Kind);
			return false;
		}
		UPCGSettings* Settings = nullptr;
		UPCGNode* Made = Graph.AddNodeOfType(Class, Settings);
		if (Made)
		{
			Made->SetNodePosition(FMath::RoundToInt(Op.Position.X), FMath::RoundToInt(Op.Position.Y));
			Result.Added.Add(Op.Node, Made->GetName());
		}
		Result.Error = Made ? FString() : FString::Printf(TEXT("%s was not added"), *Op.Kind);
		return Made != nullptr;
	}
	UPCGNode* Node = McpPCGGraphIrDetail::FindNode(Graph, Result.Resolve(Op.Node));
	UPCGNode* To = McpPCGGraphIrDetail::FindNode(Graph, Result.Resolve(Op.ToNode));
	if (!Node)
	{
		Result.Error = FString::Printf(TEXT("no node %s"), *Op.Node);
		return false;
	}
	switch (Op.Op)
	{
	case EMcpIrOp::RemoveNode:
		if (Node == Graph.GetInputNode() || Node == Graph.GetOutputNode())
		{
			Result.Error = TEXT("a PCG graph keeps its Input and Output nodes");
			return false;
		}
		Graph.RemoveNode(Node);
		return true;
	case EMcpIrOp::MoveNode:
		// Recorded, so the all-or-none rollback of a later failed op puts the node back too.
		Node->Modify();
		Node->SetNodePosition(FMath::RoundToInt(Op.Position.X), FMath::RoundToInt(Op.Position.Y));
		return true;
	case EMcpIrOp::Connect:
		Result.Error = FString::Printf(TEXT("%s.%s does not connect to %s.%s"), *Op.Node, *Op.Pin, *Op.ToNode, *Op.ToPin);
		return To && Graph.AddEdge(Node, FName(*Op.Pin), To, FName(*Op.ToPin)) != nullptr;
	case EMcpIrOp::Disconnect:
		Result.Error = FString::Printf(TEXT("%s.%s is not connected to %s.%s"), *Op.Node, *Op.Pin, *Op.ToNode, *Op.ToPin);
		return To && Graph.RemoveEdge(Node, FName(*Op.Pin), To, FName(*Op.ToPin));
	case EMcpIrOp::SetProp:
	{
		UPCGSettings* Settings = Node->GetSettings();
		FProperty* Property = Settings ? Settings->GetClass()->FindPropertyByName(FName(*Op.Pin)) : nullptr;
		if (!Property || !McpPCGGraphIrDetail::IsSetting(*Property))
		{
			Result.Error = FString::Printf(TEXT("%s has no setting %s"), *Op.Node, *Op.Pin);
			return false;
		}
		const McpPropRefGuard::FGuard Refs(Settings, Property); // an object named in the text is held to the caller's paths
		Settings->Modify();
		Settings->PreEditChange(Property);
		if (!Property->ImportText_Direct(*Op.Value, Property->ContainerPtrToValuePtr<void>(Settings), Settings, PPF_None))
		{
			// The edit PreEditChange opened is closed even though nothing was written.
			Settings->PostEditChange();
			Result.Error = FString::Printf(TEXT("%s does not read as %s"), *Op.Value, *Op.Pin);
			return false;
		}
		const bool bHeld = Refs.Held(Result.Error);
		FPropertyChangedEvent Changed(Property);
		static_cast<UObject*>(Settings)->PostEditChangeProperty(Changed);
		return bHeld;
	}
	default:
		Result.Error = TEXT("a PCG pin takes no default: set the node's settings (set_prop)");
		return false;
	}
}

bool FMcpPCGGraphIrAdapter::Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const
{
	UPCGGraph* Graph = CastChecked<UPCGGraph>(&Asset);
	{
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWirePCG", "ApplyGraphIr", "Apply graph IR"));
		Graph->Modify();
		for (int32 Index = 0; Index < Ops.Num(); ++Index)
		{
			if (!ApplyOne(*Graph, Ops[Index], Out))
			{
				Out.FailedOp = Index;
				break;
			}
			Out.Error.Reset();
			++Out.Applied;
		}
	}
#if WITH_EDITOR
	Graph->ForceNotificationForEditor();
#endif
	Graph->MarkPackageDirty();
	return Out.FailedOp < 0;
}
#endif
