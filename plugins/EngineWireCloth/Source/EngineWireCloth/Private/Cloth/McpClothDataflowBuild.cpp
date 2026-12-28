// Copyright (c) 2025 EngineWire Contributors
//
// make_cloth_dataflow's graph: the nodes an artist chains in the Dataflow editor for a pinned cloth (import, a painted
// MaxDistance weight map, the default config, max distance, long range tethers, the cloth terminal), each made by the
// Dataflow node factory with its editor node so the graph opens and edits in the Dataflow editor like a hand-made one.

#include "Cloth/McpCloth.h"

#if MCP_HAS_CLOTH_DATAFLOW
#include "Chaos/PBDSphericalConstraint.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "Dataflow/DataflowTerminalNode.h"
#include "Engine/StaticMesh.h"

namespace McpCloth
{
namespace
{
// A node of the registered Type, with the editor node that shows it, placed at column Column of the graph.
TSharedPtr<FDataflowNode> AddNode(UDataflow& Graph, const TCHAR* Type, const TCHAR* Name, int32 Column)
{
	UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance();
	const TSharedPtr<UE::Dataflow::FGraph> Flow = Graph.GetDataflow();
	if (!Factory || !Flow)
	{
		return nullptr;
	}
	const FName Unique = IsUniqueObjectName(FName(Name), &Graph) ? FName(Name) : MakeUniqueObjectName(&Graph, UDataflowEdNode::StaticClass(), FName(Name));
	TSharedPtr<FDataflowNode> Node = Factory->NewNodeFromRegisteredType(*Flow, {FGuid::NewGuid(), FName(Type), Unique, &Graph});
	if (!Node)
	{
		return nullptr;
	}
	UDataflowEdNode* EdNode = NewObject<UDataflowEdNode>(&Graph, UDataflowEdNode::StaticClass(), Unique, RF_Transactional);
	EdNode->SetDataflowGraph(Flow);
	EdNode->SetDataflowNodeGuid(Node->GetGuid());
	Graph.AddNode(EdNode, false, false);
	EdNode->CreateNewGuid();
	EdNode->PostPlacedNewNode();
	EdNode->AllocateDefaultPins();
	EdNode->NodePosX = 320 * Column;
	EdNode->NodePosY = 0;
	return Node;
}

// One of the node's properties set from its text form, as the details panel would.
bool SetValue(FDataflowNode& Node, const TCHAR* Name, const FString& Text)
{
	const UScriptStruct* Struct = Node.TypedScriptStruct();
	const FProperty* Property = Struct ? Struct->FindPropertyByName(FName(Name)) : nullptr;
	return Property && Property->ImportText_Direct(*Text, Property->ContainerPtrToValuePtr<void>(&Node), nullptr, PPF_None) != nullptr;
}

TArray<float>* FloatArray(FDataflowNode& Node, const TCHAR* Name)
{
	const UScriptStruct* Struct = Node.TypedScriptStruct();
	const FArrayProperty* Property = CastField<FArrayProperty>(Struct ? Struct->FindPropertyByName(FName(Name)) : nullptr);
	return Property && Property->Inner->IsA<FFloatProperty>() ? Property->ContainerPtrToValuePtr<TArray<float>>(&Node) : nullptr;
}
} // namespace

bool EvaluateDataflow(UDataflow& Graph, FName Terminal, UObject& Owner, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
{
	const TSharedPtr<UE::Dataflow::FGraph> Flow = Graph.GetDataflow();
	const TSharedPtr<FDataflowNode> Node = Flow ? Flow->FindFilteredNode(FDataflowTerminalNode::StaticType(), Terminal) : nullptr;
	const FDataflowTerminalNode* Term = Node ? Node->AsType<const FDataflowTerminalNode>() : nullptr;
	if (!Term || !Term->IsActive())
	{
		return false;
	}
	UE::Dataflow::FEngineContext Context(&Owner);
	Context.GetOnContextLogMulticast().AddLambda([&OutErrors, &OutWarnings](const UE::Dataflow::FContext::FLogMessage& Message)
	{
		const TSharedPtr<const FDataflowNode> From = Message.Node.Pin();
		const FString Line = FString::Printf(TEXT("%s: %s"), From ? *From->GetName().ToString() : TEXT("graph"), *Message.Text.ToString());
		if (Message.Severity == EMessageSeverity::Error)
		{
			OutErrors.Add(Line);
		}
		else if (Message.Severity == EMessageSeverity::Warning || Message.Severity == EMessageSeverity::PerformanceWarning)
		{
			OutWarnings.Add(Line);
		}
	});
	Term->Evaluate(Context);
	Term->SetAssetValue(&Owner, Context);
	return true;
}

FString BuildDataflow(UDataflow& Graph, UChaosClothAsset& Asset, const UStaticMesh& Mesh, double PinPercent, bool bPinLeft, double MaxDistanceCm, int32& OutPinned)
{
	const FString MaxDistanceName = Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName.ToString();
	const TCHAR* Chain[][2] = {
		{TEXT("FChaosClothAssetStaticMeshImportNode_v2"), TEXT("StaticMeshImport")},
		{TEXT("FChaosClothAssetWeightMapNode"), TEXT("MaxDistanceMap")},
		{TEXT("FChaosClothAssetSimulationDefaultConfigNode"), TEXT("SimulationDefaultConfig")},
		{TEXT("FChaosClothAssetSimulationMaxDistanceConfigNode"), TEXT("SimulationMaxDistanceConfig")},
		{TEXT("FChaosClothAssetSimulationLongRangeAttachmentConfigNode_v2"), TEXT("SimulationLongRangeAttachmentConfig")},
		{TEXT("FChaosClothAssetTerminalNode_v2"), TEXT("ClothAssetTerminal")}};
	TArray<TSharedPtr<FDataflowNode>> Nodes;
	for (const auto& [Type, Name] : Chain)
	{
		Nodes.Add(AddNode(Graph, Type, Name, Nodes.Num()));
		if (!Nodes.Last())
		{
			return FString::Printf(TEXT("The Dataflow of this editor has no %s node: enable the ChaosClothAssetDataflowNodes plugin (system_control enable_plugin), then restart the editor."), Type);
		}
	}
	FDataflowNode& Map = *Nodes[1];
	const bool bSet = SetValue(*Nodes[0], TEXT("StaticMesh"), Mesh.GetPathName()) && SetValue(Map, TEXT("Name"), MaxDistanceName)
		&& SetValue(Map, TEXT("OutputName"), FString::Printf(TEXT("(StringValue=\"%s\")"), *MaxDistanceName)) && SetValue(Map, TEXT("MapOverrideType"), TEXT("ReplaceAll"))
		&& SetValue(*Nodes[3], TEXT("MaxDistance"), FString::Printf(TEXT("(Low=0,High=%f,WeightMap=\"%s\")"), MaxDistanceCm, *MaxDistanceName));
	TArray<float>* Weights = FloatArray(Map, TEXT("VertexWeights"));
	if (!bSet || !Weights)
	{
		return TEXT("This engine's cloth Dataflow nodes do not take the expected settings.");
	}
	// Each node's collection output into the next node's (the terminal's first LOD).
	UE::Dataflow::FGraph& Flow = *Graph.GetDataflow();
	for (int32 Index = 1; Index < Nodes.Num(); ++Index)
	{
		FDataflowOutput* Out = Nodes[Index - 1]->FindOutput(FName(TEXT("Collection")));
		const TArray<FDataflowInput*> Inputs = Nodes[Index]->GetInputs();
		FDataflowInput* In = Index + 1 == Nodes.Num() ? (Inputs.IsEmpty() ? nullptr : Inputs[0]) : Nodes[Index]->FindInput(FName(TEXT("Collection")));
		if (!Out || !In || !Flow.Connect(*Out, *In))
		{
			return FString::Printf(TEXT("%s did not connect to %s."), *Nodes[Index - 1]->GetName().ToString(), *Nodes[Index]->GetName().ToString());
		}
	}
	for (UEdGraphNode* EdNode : Graph.Nodes)
	{
		if (UDataflowEdNode* Each = Cast<UDataflowEdNode>(EdNode))
		{
			Each->UpdatePinsConnectionsFromDataflowNode();
		}
	}

	// Evaluated once to learn the sim vertices, then with the MaxDistance map painted on them.
	const FName Terminal = Nodes.Last()->GetName();
	Asset.SetDataflow(&Graph);
	Asset.GetDataflowInstance().SetDataflowTerminal(Terminal);
	TArray<FString> Errors, Warnings;
	if (!EvaluateDataflow(Graph, Terminal, Asset, Errors, Warnings) || AsConst(Asset).GetClothCollections().IsEmpty())
	{
		return FString::Printf(TEXT("The graph did not evaluate: %s"), *FString::Join(Errors, TEXT("; ")));
	}
	const UE::Chaos::ClothAsset::FCollectionClothConstFacade Cloth(AsConst(Asset).GetClothCollections()[0]);
	OutPinned = PinWeights(Cloth.GetSimPosition3D(), PinPercent, bPinLeft, *Weights);
	Errors.Reset();
	if (!EvaluateDataflow(Graph, Terminal, Asset, Errors, Warnings) || !Errors.IsEmpty())
	{
		return FString::Printf(TEXT("The graph did not evaluate: %s"), *FString::Join(Errors, TEXT("; ")));
	}
	Graph.MarkPackageDirty();
	return FString();
}
} // namespace McpCloth
#endif
