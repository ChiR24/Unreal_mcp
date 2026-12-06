// Copyright (c) 2025 EngineWire Contributors

// The graph IR over RigVM, the graph Control Rig (and every RigVM asset) is built in: one graph per model (the rig's
// graph, its function library, each collapsed or function graph), named by its path below the asset. A node's id is
// its name in the model; a unit node's kind names its unit struct; any node's copy text is the controller's own export,
// which pastes every node kind. A link may land on a struct member (Transform.Translation), so a pin is named by its
// path below the node. Edits go through the model's controller, as the Control Rig editor makes them.

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrRigVM.h"

#if MCP_HAS_GRAPH_IR_RIGVM
#include "Engine/Blueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMLink.h"
#include "RigVMModel/RigVMPin.h"

namespace McpGraphIrRigVMDetail
{
FString PinName(const URigVMPin& Pin)
{
	return Pin.GetSegmentPath(true);
}

void AddPin(FMcpIrNode& Node, const URigVMPin& Pin)
{
	const ERigVMPinDirection Direction = Pin.GetDirection();
	if (Direction == ERigVMPinDirection::Hidden || Direction == ERigVMPinDirection::Invalid)
	{
		return;
	}
	const bool bIn = Direction != ERigVMPinDirection::Output;
	const bool bOut = Direction == ERigVMPinDirection::Output || Direction == ERigVMPinDirection::IO;
	if (bIn)
	{
		Node.Pins.Add({PinName(Pin), false, Pin.GetCPPType(), Pin.IsExecuteContext() ? FString() : Pin.GetDefaultValue()});
	}
	if (bOut)
	{
		Node.Pins.Add({PinName(Pin), true, Pin.GetCPPType(), FString()});
	}
}
} // namespace McpGraphIrRigVMDetail

IRigVMEditorAssetInterface* FMcpRigVMIrAdapter::Host(UObject& Asset)
{
	return Cast<IRigVMEditorAssetInterface>(&Asset);
}

bool FMcpRigVMIrAdapter::CanRead(const UObject& Asset) const
{
	return Asset.GetClass()->ImplementsInterface(URigVMEditorAssetInterface::StaticClass());
}

URigVMGraph* FMcpRigVMIrAdapter::FindModel(UObject& Asset, const FString& Name)
{
	for (URigVMGraph* Model : Host(Asset)->GetAllModels())
	{
		if (Model && Model->GetPathName(&Asset) == Name)
		{
			return Model;
		}
	}
	return nullptr;
}

bool FMcpRigVMIrAdapter::Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const
{
	Out.Asset = Asset.GetPathName();
	Out.Family = Family();
	for (URigVMGraph* Model : Host(Asset)->GetAllModels())
	{
		if (!Model)
		{
			continue;
		}
		FMcpIrGraph& Graph = Out.Graphs.AddDefaulted_GetRef();
		Graph.Name = Model->GetPathName(&Asset);
		for (const URigVMNode* Node : Model->GetNodes())
		{
			FMcpIrNode& Row = Graph.Nodes.AddDefaulted_GetRef();
			Row.Id = Node->GetName();
			const URigVMUnitNode* Unit = Cast<URigVMUnitNode>(Node);
			Row.Kind = Unit && Unit->GetScriptStruct() ? Node->GetClass()->GetName() + TEXT(":") + Unit->GetScriptStruct()->GetPathName() : Node->GetClass()->GetName();
			Row.Title = Node->GetNodeTitle();
			Row.Position = Node->GetPosition();
			for (const URigVMPin* Pin : Node->GetPins())
			{
				McpGraphIrRigVMDetail::AddPin(Row, *Pin);
			}
		}
		for (const URigVMLink* Link : Model->GetLinks())
		{
			const URigVMPin* From = Link ? Link->GetSourcePin() : nullptr;
			const URigVMPin* To = Link ? Link->GetTargetPin() : nullptr;
			if (From && To)
			{
				Graph.Edges.Add({From->GetNode()->GetName(), McpGraphIrRigVMDetail::PinName(*From), To->GetNode()->GetName(), McpGraphIrRigVMDetail::PinName(*To)});
			}
		}
	}
	return true;
}

FString FMcpRigVMIrAdapter::CopyText(UObject& Asset, const FString& GraphName, const FString& NodeId) const
{
	URigVMGraph* Model = FindModel(Asset, GraphName);
	URigVMController* Controller = Model ? Host(Asset)->GetOrCreateController(Model) : nullptr;
	return Controller && Model->FindNodeByName(FName(*NodeId)) ? Controller->ExportNodesToText({FName(*NodeId)}) : FString();
}

bool FMcpRigVMIrAdapter::ApplyOne(URigVMController& Controller, const FMcpIrOp& Op, FMcpIrApplyResult& Result) const
{
	const FString Node = Result.Resolve(Op.Node);
	const FString Pin = Node + TEXT(".") + Op.Pin;
	const FString ToPin = Result.Resolve(Op.ToNode) + TEXT(".") + Op.ToPin;
	switch (Op.Op)
	{
	case EMcpIrOp::AddNode:
	{
		FName Made;
		FString ClassName, Struct;
		if (!Op.Value.IsEmpty())
		{
			const TArray<FName> Names = Controller.ImportNodesFromText(Op.Value);
			Made = Names.Num() == 1 ? Names[0] : NAME_None;
			Controller.SetNodePositionByName(Made, Op.Position);
		}
		else if (Op.Kind.Split(TEXT(":"), &ClassName, &Struct) && ClassName == TEXT("RigVMUnitNode"))
		{
			const URigVMUnitNode* Unit = Controller.AddUnitNodeFromStructPath(Struct, TEXT("Execute"), Op.Position);
			Made = Unit ? Unit->GetFName() : NAME_None;
		}
		else
		{
			Result.Error = FString::Printf(TEXT("a %s node is added from its copy text (value); a unit node from RigVMUnitNode:<struct path>"), *Op.Kind);
			return false;
		}
		if (Made.IsNone())
		{
			Result.Error = FString::Printf(TEXT("%s was not added"), *Op.Node);
			return false;
		}
		Result.Added.Add(Op.Node, Made.ToString());
		return true;
	}
	case EMcpIrOp::RemoveNode:
		Result.Error = FString::Printf(TEXT("no node %s"), *Op.Node);
		return Controller.RemoveNodeByName(FName(*Node));
	case EMcpIrOp::MoveNode:
		Result.Error = FString::Printf(TEXT("no node %s"), *Op.Node);
		return Controller.SetNodePositionByName(FName(*Node), Op.Position);
	case EMcpIrOp::SetDefault:
		Result.Error = FString::Printf(TEXT("%s does not take '%s'"), *Pin, *Op.Value);
		return Controller.SetPinDefaultValue(Pin, Op.Value);
	case EMcpIrOp::Connect:
		Result.Error = FString::Printf(TEXT("%s does not link to %s"), *Pin, *ToPin);
		return Controller.AddLink(Pin, ToPin);
	case EMcpIrOp::Disconnect:
		Result.Error = FString::Printf(TEXT("%s is not linked to %s"), *Pin, *ToPin);
		return Controller.BreakLink(Pin, ToPin);
	default:
		Result.Error = TEXT("a RigVM node has no props: its settings are pin defaults");
		return false;
	}
}

bool FMcpRigVMIrAdapter::Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const
{
	TArray<URigVMController*> Open;
	for (int32 Index = 0; Index < Ops.Num(); ++Index)
	{
		URigVMGraph* Model = FindModel(Asset, Ops[Index].Graph);
		URigVMController* Controller = Model ? Host(Asset)->GetOrCreateController(Model) : nullptr;
		if (!Controller)
		{
			Out.Error = FString::Printf(TEXT("no graph %s"), *Ops[Index].Graph);
			Out.FailedOp = Index;
			break;
		}
		if (!Open.Contains(Controller))
		{
			Controller->OpenUndoBracket(TEXT("Apply graph IR"));
			Open.Add(Controller);
		}
		if (!ApplyOne(*Controller, Ops[Index], Out))
		{
			Out.FailedOp = Index;
			break;
		}
		Out.Error.Reset();
		++Out.Applied;
	}
	for (URigVMController* Controller : Open)
	{
		Controller->CloseUndoBracket();
	}
	Refresh(Asset);
	Asset.MarkPackageDirty();
	return Out.FailedOp < 0;
}

void FMcpRigVMIrAdapter::Refresh(UObject& Asset) const
{
	if (UBlueprint* Blueprint = Cast<UBlueprint>(&Asset))
	{
		FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
	}
	else
	{
		Host(Asset)->RecompileVM();
	}
}
#endif
