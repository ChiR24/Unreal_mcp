// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrEdGraph.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"

UEdGraph* FMcpEdGraphIrAdapter::FindGraph(UObject& Asset, const FString& Name) const
{
	TArray<TPair<FString, UEdGraph*>> All;
	Graphs(Asset, All);
	const TPair<FString, UEdGraph*>* Found = All.FindByPredicate([&](const TPair<FString, UEdGraph*>& Each) { return Each.Key == Name; });
	return Found ? Found->Value : nullptr;
}

UEdGraphNode* FMcpEdGraphIrAdapter::FindNode(const UEdGraph& Graph, const FString& Id)
{
	FGuid Guid;
	const bool bGuid = FGuid::Parse(Id, Guid);
	for (UEdGraphNode* Node : Graph.Nodes)
	{
		if (Node && (bGuid ? Node->NodeGuid == Guid : Node->GetName() == Id))
		{
			return Node;
		}
	}
	return nullptr;
}

UEdGraphPin* FMcpEdGraphIrAdapter::FindPin(const UEdGraphNode& Node, const FString& Name, bool bOutput)
{
	for (UEdGraphPin* Pin : Node.Pins)
	{
		if (Pin && (Pin->Direction == EGPD_Output) == bOutput && Pin->PinName.ToString() == Name)
		{
			return Pin;
		}
	}
	return nullptr;
}

FString FMcpEdGraphIrAdapter::PinDefault(const UEdGraphPin& Pin)
{
	if (Pin.DefaultObject)
	{
		return Pin.DefaultObject->GetPathName();
	}
	return Pin.DefaultTextValue.IsEmpty() ? Pin.DefaultValue : Pin.DefaultTextValue.ToString();
}

FString FMcpEdGraphIrAdapter::PinType(const UEdGraphPin& Pin)
{
	FString Type = Pin.PinType.PinCategory.ToString();
	if (const UObject* Sub = Pin.PinType.PinSubCategoryObject.Get())
	{
		Type += TEXT(":") + Sub->GetName();
	}
	else if (!Pin.PinType.PinSubCategory.IsNone())
	{
		Type += TEXT(":") + Pin.PinType.PinSubCategory.ToString();
	}
	return Pin.PinType.IsArray() ? Type + TEXT("[]") : Pin.PinType.IsSet() ? Type + TEXT("{}") : Pin.PinType.IsMap() ? Type + TEXT("{:}") : Type;
}

FString FMcpEdGraphIrAdapter::KindOf(const UEdGraphNode& Node) const
{
	return Node.GetClass()->GetName();
}

bool FMcpEdGraphIrAdapter::Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const
{
	Out.Asset = Asset.GetPathName();
	Out.Family = Family();
	TArray<TPair<FString, UEdGraph*>> All;
	Graphs(Asset, All);
	for (const TPair<FString, UEdGraph*>& Each : All)
	{
		FMcpIrGraph& Graph = Out.Graphs.AddDefaulted_GetRef();
		Graph.Name = Each.Key;
		for (const UEdGraphNode* Node : Each.Value->Nodes)
		{
			if (!Node)
			{
				continue;
			}
			FMcpIrNode& Row = Graph.Nodes.AddDefaulted_GetRef();
			Row.Id = Node->NodeGuid.ToString(EGuidFormats::Digits);
			Row.Kind = KindOf(*Node);
			Row.Title = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
			Row.Position = FVector2D(Node->NodePosX, Node->NodePosY);
			if (!Node->NodeComment.IsEmpty())
			{
				Row.Props.Add(TEXT("comment"), Node->NodeComment);
			}
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				if (!Pin || Pin->bHidden)
				{
					continue;
				}
				const bool bOutput = Pin->Direction == EGPD_Output;
				Row.Pins.Add({Pin->PinName.ToString(), bOutput, PinType(*Pin), bOutput ? FString() : PinDefault(*Pin)});
				for (const UEdGraphPin* Linked : bOutput ? Pin->LinkedTo : TArray<UEdGraphPin*>())
				{
					if (Linked && Linked->GetOwningNodeUnchecked())
					{
						Graph.Edges.Add({Row.Id, Pin->PinName.ToString(), Linked->GetOwningNode()->NodeGuid.ToString(EGuidFormats::Digits), Linked->PinName.ToString()});
					}
				}
			}
		}
	}
	return true;
}

FString FMcpEdGraphIrAdapter::CopyText(UObject& Asset, const FString& GraphName, const FString& NodeId) const
{
	const UEdGraph* Graph = FindGraph(Asset, GraphName);
	UEdGraphNode* Node = Graph ? FindNode(*Graph, NodeId) : nullptr;
	if (!Node || !Node->CanDuplicateNode())
	{
		return FString();
	}
	// As the editor's copy does: the node readies itself, then is written out.
	Node->PrepareForCopying();
	TSet<UObject*> Nodes{Node};
	FString Text;
	FEdGraphUtilities::ExportNodesToText(Nodes, Text);
	return Text;
}
