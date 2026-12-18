#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/BehaviorTree/McpBTPrivate.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "BehaviorTree/BTCompositeNode.h"
#include "BehaviorTreeGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_BehaviorTree.h"

namespace McpBehaviorTreeHandlers {

#if MCP_HAS_BEHAVIOR_TREE_GRAPH
namespace {
// BehaviorTreeEditor's SpawnMissingDecoratorNodes() reads Decorators[Op.Number] for every
// Test op whenever DecoratorOps is non-empty, with no bounds check. Asset-route edits append
// to a decorator array without maintaining its ops array (and UpdateAsset can rebuild an ops
// array whose decorators did not survive), so the two drift apart. The editor then asserts
// "index 0 into an array of size 0" and takes the whole editor down mid-request. Drop any ops
// array that cannot be indexed safely; the empty-ops path renders the decorators in order.
void DropUnindexableDecoratorOps(TArray<FBTDecoratorLogic>& Ops, int32 DecoratorCount)
{
  for (const FBTDecoratorLogic& Op : Ops)
  {
    if (Op.Operation == EBTDecoratorLogic::Test && (int32)Op.Number >= DecoratorCount)
    {
      Ops.Reset();
      return;
    }
  }
}

void SanitizeDecoratorOps(UBTCompositeNode* Composite)
{
  if (!Composite) { return; }
  for (FBTCompositeChild& Child : Composite->Children)
  {
    DropUnindexableDecoratorOps(Child.DecoratorOps, Child.Decorators.Num());
    SanitizeDecoratorOps(Child.ChildComposite);
  }
}
} // namespace
#endif

bool EnsureBehaviorTreeGraph(UBehaviorTree*& BehaviorTree, UEdGraph*& OutGraph)
{
  if (!BehaviorTree)
  {
    return false;
  }
  // A tree with no root composite is what the editor holds until its Root node is linked, and the graph route builds
  // one that way. Root decorators with no root composite to hang on are not: the engine's graph build dereferences the
  // missing composite's node for them (SpawnMissingDecoratorNodes), and its rebuild discards them.
  if (!BehaviorTree->RootNode && BehaviorTree->RootDecorators.Num() > 0)
  {
    OutGraph = nullptr;
    return false;
  }
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
  DropUnindexableDecoratorOps(BehaviorTree->RootDecoratorOps, BehaviorTree->RootDecorators.Num());
  SanitizeDecoratorOps(Cast<UBTCompositeNode>(BehaviorTree->RootNode));
#endif

  OutGraph = BehaviorTree->BTGraph;
  if (OutGraph)
  {
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
    // A Behavior Tree can own a BTGraph that exists but has NO nodes (typically a
    // tree created programmatically and never opened in the editor).
    // BehaviorTreeEditor's graph helpers index Nodes[0] in that state and
    // hard-assert, which takes the whole editor down mid-request. Seed the default
    // nodes first, and refuse the edit rather than crash if the graph still has none.
    if (OutGraph->Nodes.Num() == 0)
    {
      if (const UEdGraphSchema* Schema = OutGraph->GetSchema())
      {
        Schema->CreateDefaultNodesForGraph(*OutGraph);
      }
    }
    if (OutGraph->Nodes.Num() == 0)
    {
      OutGraph = nullptr;
      return false;
    }
    // Asset-route edits (add_task_node/add_composite_node) bypass the graph: spawn their graph
    // nodes so graph-route ids resolve and UpdateAsset does not drop them.
    // NOT SpawnMissingNodes(): the engine only calls it from UBehaviorTreeGraph::OnCreated(),
    // and SpawnMissingGraphNodesWorker() creates a node for every asset node unconditionally,
    // so on an already-populated graph it duplicates the whole tree once per request.
    // SyncBehaviorTreeGraphFromAsset() does the same job, but only for nodes that are missing.
    SyncBehaviorTreeGraphFromAsset(BehaviorTree, OutGraph);
#endif
    return true;
  }
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
  UEdGraph* NewGraph = CreateBehaviorTreeGraph(BehaviorTree);
  UBehaviorTreeGraph* BTGraph = Cast<UBehaviorTreeGraph>(NewGraph);
  // Spawning a decorator's graph node (UAIGraphNode::AddSubNode) rebuilds the asset from the graph at once, before
  // SpawnMissingNodes has linked the graph's root: the rebuild finds no root and empties the tree. Hold rebuilds until
  // the graph is whole, then rebuild once from it.
  if (BTGraph) { BTGraph->LockUpdates(); BTGraph->SpawnMissingNodes(); }
  SyncBehaviorTreeGraphFromAsset(BehaviorTree, NewGraph);
  if (BTGraph) { BTGraph->UnlockUpdates(); }
  OutGraph = NewGraph;
  return true;
#else
  return false;
#endif
}

#if MCP_HAS_BEHAVIOR_TREE_GRAPH
UEdGraph* CreateBehaviorTreeGraph(UBehaviorTree* BehaviorTree)
{
  // Transactional, as the editor makes a graph: a graph without the flag records nothing for undo.
  UEdGraph* NewGraph = NewObject<UBehaviorTreeGraph>(BehaviorTree, TEXT("BehaviorTree"), RF_Transactional);
  NewGraph->Schema = UEdGraphSchema_BehaviorTree::StaticClass();
  BehaviorTree->BTGraph = NewGraph;
  NewGraph->GetSchema()->CreateDefaultNodesForGraph(*NewGraph);
  return NewGraph;
}
#endif

bool LoadBehaviorTreeForGraph(UEngineWireSubsystem* Subsystem,
                              const FRequestContext& Context,
                              FGraphContext& OutContext)
{
  const FString AssetPath = ReadBehaviorTreePath(Context.Payload);
  if (AssetPath.IsEmpty()) {
    Subsystem->SendAutomationError(
        Context.RequestingSocket, Context.RequestId,
        TEXT("Missing 'assetPath' (or 'behaviorTreePath'). Use 'create' subAction to create a new Behavior Tree first."),
        TEXT("INVALID_ARGUMENT"));
    return false;
  }

  UBehaviorTree* BehaviorTree = LoadObject<UBehaviorTree>(nullptr, *AssetPath);
  if (!BehaviorTree) {
    Subsystem->SendAutomationError(
        Context.RequestingSocket,
        Context.RequestId,
        FString::Printf(TEXT("Could not load Behavior Tree at '%s'. Use 'create' subAction to create a new Behavior Tree first."),
                        *AssetPath),
        TEXT("ASSET_NOT_FOUND"));
    return false;
  }

  UEdGraph* Graph = BehaviorTree->BTGraph;
  // Always run the ensure step: besides creating a missing graph it syncs asset-route nodes
  // (add_composite_node / add_task_node) into an existing graph.
  if (!EnsureBehaviorTreeGraph(BehaviorTree, Graph)) {
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
    // Every refusal said "requires UE 5.3+", on every version.
    const bool bLooseDecorators = !BehaviorTree->RootNode && BehaviorTree->RootDecorators.Num() > 0;
    Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
                                   bLooseDecorators
                                       ? TEXT("The Behavior Tree has root decorators but no root composite to hang them on; add one with add_composite_node first.")
                                       : TEXT("The Behavior Tree's editor graph has no nodes, and its schema made none."),
                                   bLooseDecorators ? TEXT("NO_ROOT") : TEXT("GRAPH_NOT_READY"));
#else
    Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
                                   TEXT("Behavior Tree graph editing requires UE 5.3+."), TEXT("NOT_SUPPORTED"));
#endif
    return false;
  }

  OutContext = FGraphContext{BehaviorTree, Graph};
  return true;
}

void UpdateBehaviorTreeAsset(const FGraphContext& Context)
{
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
  if (UBehaviorTreeGraph* TypedGraph =
          Cast<UBehaviorTreeGraph>(Context.Graph)) {
    TypedGraph->UpdateAsset();
  }
#endif
  Context.Graph->NotifyGraphChanged();
  Context.BehaviorTree->MarkPackageDirty();
}

UEdGraphNode* FindGraphNodeByIdOrName(UEdGraph* Graph,
                                      const FString& IdOrName)
{
  if (!Graph || IdOrName.IsEmpty()) {
    return nullptr;
  }
  const FString Needle = IdOrName.TrimStartAndEnd();
  FGuid SearchGuid;
  const bool bNeedleIsGuid = FGuid::Parse(Needle, SearchGuid);

  TFunction<UEdGraphNode*(UEdGraphNode*)> Match;
  Match = [&](UEdGraphNode* Node) -> UEdGraphNode* {
    // IsValid, not a null check: a graph persisted in the asset can carry a
    // subnode whose instance the last UpdateAsset already discarded, and
    // dereferencing that garbage object crashed the editor outright.
    if (!IsValid(Node)) return nullptr;
    if (bNeedleIsGuid && Node->NodeGuid == SearchGuid) return Node;
    if (Node->GetName().Equals(Needle, ESearchCase::IgnoreCase)) return Node;
    if (Node->GetPathName().Equals(Needle, ESearchCase::IgnoreCase)) {
      return Node;
    }
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
    if (UAIGraphNode* AINode = Cast<UAIGraphNode>(Node)) {
      // Asset-route ids (BTTask_Wait_0) name the node instance, not the graph node.
      if (IsValid(AINode->NodeInstance) && AINode->NodeInstance->GetName().Equals(Needle, ESearchCase::IgnoreCase)) return Node;
      for (UAIGraphNode* SubNode : AINode->SubNodes) {
        if (UEdGraphNode* Found = Match(SubNode)) return Found;
      }
    }
#endif
    return nullptr;
  };

  for (UEdGraphNode* Node : Graph->Nodes) {
    if (UEdGraphNode* Found = Match(Node)) return Found;
  }
  return nullptr;
}

bool HandleConnectNodes(UEngineWireSubsystem* Subsystem,
                        const FRequestContext& Context,
                        const FGraphContext& GraphContext)
{
#if !MCP_HAS_BEHAVIOR_TREE_GRAPH
  Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
                                 TEXT("Behavior Tree graph editing requires UE 5.3+"),
                                 TEXT("NOT_SUPPORTED"));
  return true;
#else
  FString ParentNodeId, ChildNodeId;
  Context.Payload->TryGetStringField(TEXT("parentNodeId"), ParentNodeId);
  Context.Payload->TryGetStringField(TEXT("childNodeId"), ChildNodeId);

  UEdGraphNode* Parent =
      FindGraphNodeByIdOrName(GraphContext.Graph, ParentNodeId);
  UEdGraphNode* Child =
      FindGraphNodeByIdOrName(GraphContext.Graph, ChildNodeId);
  if (!Parent || !Child) {
    FString GraphNodes;
    for (UEdGraphNode* Node : GraphContext.Graph->Nodes) {
      if (!Node) continue;
      FString Entry = Node->GetName();
      if (UAIGraphNode* AINode = Cast<UAIGraphNode>(Node)) {
        Entry += FString::Printf(TEXT(" [%s]"), AINode->NodeInstance ? *AINode->NodeInstance->GetName() : TEXT("no instance"));
      }
      GraphNodes += (GraphNodes.IsEmpty() ? TEXT("") : TEXT(", ")) + Entry;
    }
    Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
                                   FString::Printf(TEXT("%s node not found in the Behavior Tree graph: %s (ids may be graph GUIDs, node instance names such as BTTask_Wait_0, or node titles). Graph nodes: %s"),
                                                   !Parent ? TEXT("Parent") : TEXT("Child"), !Parent ? *ParentNodeId : *ChildNodeId, *GraphNodes),
                                   TEXT("NODE_NOT_FOUND"));
    return true;
  }

  UEdGraphPin* OutputPin = nullptr;
  for (UEdGraphPin* Pin : Parent->Pins) {
    if (Pin->Direction == EGPD_Output) {
      OutputPin = Pin;
      break;
    }
  }

  UEdGraphPin* InputPin = nullptr;
  for (UEdGraphPin* Pin : Child->Pins) {
    if (Pin->Direction == EGPD_Input) {
      InputPin = Pin;
      break;
    }
  }

  if (!OutputPin || !InputPin) {
    Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
                                   TEXT("Could not find valid pins for connection."),
                                   TEXT("PIN_NOT_FOUND"));
    return true;
  }

  // One undo step, opened before the link (the pins live on both nodes); a link the schema refuses changes nothing.
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  {
    const FMcpAssetEdit Edit(TEXT("Connect Behavior Tree Nodes"), BehaviorTreeEditObjects(GraphContext, {Parent, Child}), Result);
    if (!GraphContext.Graph->GetSchema()->TryCreateConnection(OutputPin, InputPin)) {
      Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
                                     TEXT("Failed to connect nodes."),
                                     TEXT("CONNECT_FAILED"));
      return true;
    }
    UpdateBehaviorTreeAsset(GraphContext);
  }
  McpSafeAssetSave(GraphContext.BehaviorTree);
  McpHandlerUtils::AddVerification(Result, GraphContext.BehaviorTree);
  Subsystem->SendAutomationResponse(Context.RequestingSocket,
                                    Context.RequestId, true,
                                    TEXT("Nodes connected."), Result);
  return true;
#endif
}

}
