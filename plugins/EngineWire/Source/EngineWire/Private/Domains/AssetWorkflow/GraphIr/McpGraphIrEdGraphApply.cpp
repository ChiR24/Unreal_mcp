// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrEdGraph.h"

#include "Core/Security/McpCodeRunningCalls.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphUtilities.h"
#include "ScopedTransaction.h"

bool FMcpEdGraphIrAdapter::Configure(UObject& Asset, UEdGraphNode& Node, const FString& Detail, FString& OutError) const
{
	if (!Detail.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s nodes are made from copy text here, not from a member name"), *Node.GetClass()->GetName());
		return false;
	}
	return true;
}

void FMcpEdGraphIrAdapter::Remove(UObject& Asset, UEdGraph& Graph, UEdGraphNode& Node) const
{
	Node.Modify();
	Node.BreakAllNodeLinks();
	Graph.RemoveNode(&Node);
}

UEdGraphNode* FMcpEdGraphIrAdapter::Add(UObject& Asset, UEdGraph& Graph, const FMcpIrOp& Op, FString& OutError) const
{
	if (!Op.Value.IsEmpty())
	{
		// The editor's paste: import, then a fresh guid. A pasted pin can name a node of the same name in this graph,
		// so its links are cut; the ops that follow make the ones it should have.
		TSet<UEdGraphNode*> Pasted;
		FEdGraphUtilities::ImportNodesFromText(&Graph, Op.Value, Pasted);
		if (Pasted.Num() != 1)
		{
			OutError = FString::Printf(TEXT("the copy text made %d nodes, not one"), Pasted.Num());
			for (UEdGraphNode* Extra : Pasted)
			{
				Graph.RemoveNode(Extra);
			}
			return nullptr;
		}
		UEdGraphNode* Node = *Pasted.CreateConstIterator();
		Node->CreateNewGuid();
		Node->BreakAllNodeLinks();
		Node->NodePosX = FMath::RoundToInt(Op.Position.X);
		Node->NodePosY = FMath::RoundToInt(Op.Position.Y);
		return Node;
	}
	FString ClassName, Detail;
	if (!Op.Kind.Split(TEXT(":"), &ClassName, &Detail))
	{
		ClassName = Op.Kind;
	}
	UClass* Class = McpGraphIr::FindClass(ClassName, UEdGraphNode::StaticClass());
	if (!Class || !Class->IsChildOf(UEdGraphNode::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("'%s' is not a node class"), *ClassName);
		return nullptr;
	}
	// FGraphNodeCreator's steps, with the class known only at run time.
	UEdGraphNode* Node = NewObject<UEdGraphNode>(&Graph, Class, NAME_None, RF_Transactional);
	if (!Configure(Asset, *Node, Detail, OutError))
	{
		Node->MarkAsGarbage();
		return nullptr;
	}
	Graph.AddNode(Node, true, false);
	Node->CreateNewGuid();
	Node->NodePosX = FMath::RoundToInt(Op.Position.X);
	Node->NodePosY = FMath::RoundToInt(Op.Position.Y);
	Node->PostPlacedNewNode();
	if (Node->Pins.Num() == 0)
	{
		Node->AllocateDefaultPins();
	}
	return Node;
}

bool FMcpEdGraphIrAdapter::ApplyOne(UObject& Asset, UEdGraph& Graph, const FMcpIrOp& Op, FMcpIrApplyResult& Result) const
{
	const UEdGraphSchema* Schema = Graph.GetSchema();
	if (Op.Op == EMcpIrOp::AddNode)
	{
		UEdGraphNode* Node = Add(Asset, Graph, Op, Result.Error);
		// A call that runs code (pasted or named) is held to what that code takes: McpCodeRunningCalls.
		if (Node && McpCodeRunningCalls::Refuse(Node, Result.Error, Result.ErrorCode))
		{
			Remove(Asset, Graph, *Node);
			return false;
		}
		if (Node)
		{
			Result.Added.Add(Op.Node, Node->NodeGuid.ToString(EGuidFormats::Digits));
		}
		return Node != nullptr;
	}
	UEdGraphNode* Node = FindNode(Graph, Result.Resolve(Op.Node));
	if (!Node)
	{
		Result.Error = FString::Printf(TEXT("no node %s in %s"), *Op.Node, *Graph.GetName());
		return false;
	}
	// Its value or wire chooses what such a call runs.
	UEdGraphNode* Fed = Op.Op == EMcpIrOp::SetDefault ? Node : Op.Op == EMcpIrOp::Connect ? FindNode(Graph, Result.Resolve(Op.ToNode)) : nullptr;
	if (Fed && McpCodeRunningCalls::Refuse(Fed, Result.Error, Result.ErrorCode))
	{
		return false;
	}
	Node->Modify();
	switch (Op.Op)
	{
	case EMcpIrOp::RemoveNode:
		Remove(Asset, Graph, *Node);
		return true;
	case EMcpIrOp::MoveNode:
		Node->NodePosX = FMath::RoundToInt(Op.Position.X);
		Node->NodePosY = FMath::RoundToInt(Op.Position.Y);
		return true;
	case EMcpIrOp::SetProp:
		if (Op.Pin != TEXT("comment"))
		{
			Result.Error = FString::Printf(TEXT("an EdGraph node's only prop is comment, not %s"), *Op.Pin);
			return false;
		}
		Node->NodeComment = Op.Value;
		Node->bCommentBubbleVisible = !Op.Value.IsEmpty();
		return true;
	case EMcpIrOp::SetDefault:
	{
		UEdGraphPin* Pin = FindPin(*Node, Op.Pin, false);
		if (!Pin)
		{
			Result.Error = FString::Printf(TEXT("%s has no input %s"), *Op.Node, *Op.Pin);
			return false;
		}
		const FString Before = PinDefault(*Pin);
		const FName Category = Pin->PinType.PinCategory;
		if (Category == TEXT("object") || Category == TEXT("class") || Category == TEXT("interface"))
		{
			UObject* Value = Op.Value.IsEmpty() ? nullptr : StaticLoadObject(UObject::StaticClass(), nullptr, *Op.Value);
			if (!Op.Value.IsEmpty() && !Value)
			{
				Result.Error = FString::Printf(TEXT("%s does not load"), *Op.Value);
				return false;
			}
			Schema->TrySetDefaultObject(*Pin, Value);
		}
		else if (Category == TEXT("text"))
		{
			Schema->TrySetDefaultText(*Pin, FText::FromString(Op.Value));
		}
		else
		{
			Schema->TrySetDefaultValue(*Pin, Op.Value);
		}
		// The schema may write the value in its own form (1 as 1.000000); a value it refused leaves the pin as it was.
		if (Before != Op.Value && PinDefault(*Pin) == Before)
		{
			Result.Error = FString::Printf(TEXT("%s.%s refused '%s' (it holds '%s')"), *Op.Node, *Op.Pin, *Op.Value, *PinDefault(*Pin));
			return false;
		}
		return true;
	}
	case EMcpIrOp::Connect:
	case EMcpIrOp::Disconnect:
	{
		UEdGraphNode* To = FindNode(Graph, Result.Resolve(Op.ToNode));
		UEdGraphPin* From = FindPin(*Node, Op.Pin, true);
		UEdGraphPin* Into = To ? FindPin(*To, Op.ToPin, false) : nullptr;
		if (!From || !Into)
		{
			Result.Error = FString::Printf(TEXT("no pin %s.%s or %s.%s"), *Op.Node, *Op.Pin, *Op.ToNode, *Op.ToPin);
			return false;
		}
		if (Op.Op == EMcpIrOp::Disconnect)
		{
			Schema->BreakSinglePinLink(From, Into);
			return true;
		}
		if (!Schema->TryCreateConnection(From, Into))
		{
			Result.Error = Schema->CanCreateConnection(From, Into).Message.ToString();
			return false;
		}
		return true;
	}
	default:
		return false;
	}
}

bool FMcpEdGraphIrAdapter::Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const
{
	{
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "ApplyGraphIr", "Apply graph IR"));
		Asset.Modify();
		for (int32 Index = 0; Index < Ops.Num(); ++Index)
		{
			UEdGraph* Graph = FindGraph(Asset, Ops[Index].Graph);
			if (!Graph)
			{
				Out.Error = FString::Printf(TEXT("no graph %s"), *Ops[Index].Graph);
			}
			else
			{
				Graph->Modify();
			}
			if (!Graph || !ApplyOne(Asset, *Graph, Ops[Index], Out))
			{
				Out.FailedOp = Index;
				break;
			}
			++Out.Applied;
		}
	}
	Finish(Asset);
	Asset.MarkPackageDirty();
	return Out.FailedOp < 0;
}
