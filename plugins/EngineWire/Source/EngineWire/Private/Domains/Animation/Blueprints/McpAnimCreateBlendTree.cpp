#include "Domains/Animation/McpAnimActionContext.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Safety/McpSafeOperations.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequenceBase.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "AnimGraphNode_BlendListByInt.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"

// create_blend_tree: UE 5 has no "blend tree asset"; a blend tree is a graph of
// blend nodes inside an AnimBlueprint. This authors one: a Blend List (by int) node fed by one
// Sequence Player per animation, optionally wired into the AnimGraph output pose.
namespace McpAnimationHandlers {
namespace {
// FAnimNode_BlendListBase::BlendPose is protected; the pose count is the number of BlendPose_N input pins.
int32 CountBlendPosePins(const UEdGraphNode *Node) {
  int32 Count = 0;
  for (const UEdGraphPin *Pin : Node->Pins) {
    if (Pin && Pin->Direction == EGPD_Input && Pin->PinName.ToString().StartsWith(TEXT("BlendPose_"))) {
      ++Count;
    }
  }
  return Count;
}
} // namespace

bool HandleAnimationCreateBlendTreeAction(FActionContext &Context,
               const TSharedPtr<FJsonObject> &Payload) {
  TSharedPtr<FJsonObject> &Resp = Context.Resp;
  bool &bSuccess = Context.bSuccess;
  FString &Message = Context.Message;
  FString BlueprintPath;
  Payload->TryGetStringField(TEXT("blueprintPath"), BlueprintPath);
  if (BlueprintPath.IsEmpty()) {
    Context.Fail(TEXT("INVALID_ARGUMENT"), TEXT("blueprintPath is required for create_blend_tree (the AnimBlueprint that owns the graph)"));
    return false; // the animation dispatcher sends Context.Resp when a handler returns false
  }
  FString TreeName;
  Payload->TryGetStringField(TEXT("treeName"), TreeName);
  if (TreeName.IsEmpty()) {
    Payload->TryGetStringField(TEXT("name"), TreeName);
  }
  if (TreeName.IsEmpty()) {
    TreeName = TEXT("BlendTree");
  }
  bool bConnectToOutput = true;
  Payload->TryGetBoolField(TEXT("connectToOutput"), bConnectToOutput);
  TArray<FString> AnimationPaths = McpHandlerUtils::GetStringArrayField(Payload, TEXT("animations"));
  UAnimBlueprint *AnimBP = LoadObject<UAnimBlueprint>(nullptr, *BlueprintPath);
  if (!AnimBP) {
    Context.Fail(TEXT("ASSET_NOT_FOUND"), FString::Printf(TEXT("AnimBlueprint not found: %s"), *BlueprintPath));
    return false; // the animation dispatcher sends Context.Resp when a handler returns false
  }
  UEdGraph *AnimGraph = McpAnimationAuthoring::GetAnimGraphFromBlueprint(AnimBP);
  if (!AnimGraph) {
    Context.Fail(TEXT("GRAPH_NOT_FOUND"), TEXT("Could not find AnimGraph in blueprint"));
    return false; // the animation dispatcher sends Context.Resp when a handler returns false
  }
  const int32 PoseCount = FMath::Max(2, AnimationPaths.Num());
  if (AnimationPaths.IsEmpty() || PoseCount > 64) {
    Context.Fail(TEXT("INVALID_ARGUMENT"), TEXT("Supply 1 to 64 animations before connecting a blend tree.")); return false;
  }
  TArray<UAnimSequenceBase*> Checked;
  for (const FString& Path : AnimationPaths) {
    UAnimSequenceBase* Clip = LoadObject<UAnimSequenceBase>(nullptr, *Path);
    if (!Clip || Clip->GetSkeleton() != AnimBP->TargetSkeleton) {
      Context.Fail(TEXT("INVALID_ANIMATION"), TEXT("Missing or incompatible animation: ") + Path); return false;
    }
    Checked.Add(Clip);
  }
  TArray<FEdGraphPinReference> Prior;
  FEdGraphPinReference OriginalRoot;
  const bool bWasDirty = AnimBP->GetOutermost()->IsDirty();
  FGraphNodeCreator<UAnimGraphNode_BlendListByInt> BlendCreator(*AnimGraph);
  UAnimGraphNode_BlendListByInt *BlendNode = BlendCreator.CreateNode();
  BlendNode->NodePosX = -300;
  BlendNode->NodePosY = 0;
  BlendNode->NodeComment = TreeName;
  BlendNode->bCommentBubbleVisible = true;
  BlendCreator.Finalize();
  int32 SafetyCounter = 0;
  while (CountBlendPosePins(BlendNode) < PoseCount && SafetyCounter++ < 64) {
    BlendNode->AddPinToBlendList();
  }
  const UEdGraphSchema *Schema = AnimGraph->GetSchema();
  TArray<TSharedPtr<FJsonValue>> Players;
  TArray<FGuid> Made{BlendNode->NodeGuid};
  const auto Abort = [&](const FString& Why, const TCHAR* Code = TEXT("BLEND_CONNECTION_FAILED")) {
    for (const FGuid& Id : Made) {
      if (UEdGraphNode* Added = FBlueprintEditorUtils::GetNodeByGUID(AnimBP, Id)) FBlueprintEditorUtils::RemoveNode(AnimBP, Added, true);
    }
    UEdGraphPin* Root = OriginalRoot.Get();
    for (const FEdGraphPinReference& Ref : Prior) {
      UEdGraphPin* Pin = Ref.Get();
      if (Root && Pin && !Root->LinkedTo.Contains(Pin)) Root->MakeLinkTo(Pin);
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
    Root = OriginalRoot.Get();
    const bool bRestored = !Made.ContainsByPredicate([AnimBP](const FGuid& Id) { return FBlueprintEditorUtils::GetNodeByGUID(AnimBP, Id) != nullptr; }) &&
        (Prior.IsEmpty() || (Root && Root->LinkedTo.Num() == Prior.Num() &&
         !Prior.ContainsByPredicate([Root](const FEdGraphPinReference& Ref) { return !Ref.Get() || !Root->LinkedTo.Contains(Ref.Get()); })));
    if (bRestored && !bWasDirty) AnimBP->GetOutermost()->SetDirtyFlag(false);
    Resp->SetBoolField(TEXT("rolledBack"), bRestored);
    Context.Fail(bRestored ? Code : TEXT("ROLLBACK_INCOMPLETE"), bRestored ? Why : Why + TEXT(" Check the previous output connection before saving."));
    return false;
  };
  for (int32 Index = 0; Index < AnimationPaths.Num(); ++Index) {
    UAnimSequenceBase *Sequence = Checked[Index];
    UAnimGraphNode_SequencePlayer *Player = McpAnimationAuthoring::CreateSequencePlayer(*AnimGraph, Sequence, -700, Index * 160);
    if (!Player) return Abort(TEXT("Could not create a sequence player."));
    Made.Add(Player->NodeGuid);
    UEdGraphPin *Out = Player->FindPin(TEXT("Pose"), EGPD_Output);
    UEdGraphPin *In = BlendNode->FindPin(FString::Printf(TEXT("BlendPose_%d"), Index), EGPD_Input);
    const bool bLinked = Out && In && Schema && Schema->TryCreateConnection(Out, In);
    if (!bLinked) {
      return Abort(FString::Printf(TEXT("Could not connect %s to BlendPose_%d"), *Sequence->GetName(), Index));
    }
    TSharedPtr<FJsonObject> PlayerJson = MakeShared<FJsonObject>();
    PlayerJson->SetStringField(TEXT("nodeId"), Player->NodeGuid.ToString());
    PlayerJson->SetStringField(TEXT("animationPath"), Sequence->GetPathName());
    PlayerJson->SetNumberField(TEXT("poseIndex"), Index);
    PlayerJson->SetBoolField(TEXT("connected"), bLinked);
    Players.Add(MakeShared<FJsonValueObject>(PlayerJson));
  }
  // Which of them plays is the index of the node: a whole number of the Blueprint's.
  const FString IndexVariable = GetJsonStringField(Payload, TEXT("indexVariable"));
  if (!IndexVariable.IsEmpty()) {
    UEdGraphPin *Read = McpAnimationAuthoring::AddVariableRead(*AnimGraph, IndexVariable, -560, -120);
    if (Read) Made.Add(Read->GetOwningNode()->NodeGuid);
    UEdGraphPin *Chooses = BlendNode->FindPin(TEXT("ActiveChildIndex"), EGPD_Input);
    if (!Read || !Chooses || !Schema || !Schema->TryCreateConnection(Read, Chooses)) {
      return Abort(FString::Printf(TEXT("'%s' is no whole-number variable of this Animation Blueprint, so it cannot choose the animation."), *IndexVariable), TEXT("INVALID_ARGUMENT"));
    }
  } else if (Players.Num() > 1) {
    McpHandlerUtils::AppendWarning(Resp, TEXT("Nothing chooses between the animations, so the first always plays: send indexVariable with an integer variable of the Animation Blueprint (0 is the first)."));
  }
  bool bConnectedToOutput = false;
  if (bConnectToOutput) {
    for (UEdGraphNode *GraphNode : AnimGraph->Nodes) {
      if (UAnimGraphNode_Root *Root = Cast<UAnimGraphNode_Root>(GraphNode)) {
        UEdGraphPin *BlendOut = BlendNode->FindPin(TEXT("Pose"), EGPD_Output);
        UEdGraphPin *ResultIn = Root->FindPin(TEXT("Result"), EGPD_Input);
        if (BlendOut && ResultIn && Schema) {
          for (UEdGraphPin* Pin : ResultIn->LinkedTo) Prior.Emplace(Pin);
          OriginalRoot.SetPin(ResultIn);
          bConnectedToOutput = Schema->TryCreateConnection(BlendOut, ResultIn) && ResultIn->LinkedTo.Contains(BlendOut);
        }
        break;
      }
    }
  }
  if (bConnectToOutput && !bConnectedToOutput) return Abort(TEXT("Could not connect the animation output."));
  const int32 BlendPoses = CountBlendPosePins(BlendNode);
  FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
  const bool bSaved = McpSafeOperations::McpSafeAssetSave(AnimBP);
  Resp->SetBoolField(TEXT("saved"), bSaved);
  if (!bSaved) return Abort(TEXT("The blend graph could not be saved."), TEXT("SAVE_FAILED"));
  Resp->SetStringField(TEXT("blueprintPath"), AnimBP->GetPathName());
  Resp->SetStringField(TEXT("treeName"), TreeName);
  Resp->SetStringField(TEXT("blendNodeId"), Made[0].ToString());
  Resp->SetStringField(TEXT("blendNodeType"), TEXT("BlendListByInt"));
  Resp->SetNumberField(TEXT("poseCount"), BlendPoses);
  Resp->SetArrayField(TEXT("players"), Players);
  Resp->SetBoolField(TEXT("connectedToOutput"), bConnectedToOutput);
  bSuccess = true;
  Message = FString::Printf(TEXT("Blend tree '%s' authored: BlendListByInt with %d poses and %d sequence players%s"),
                            *TreeName, BlendPoses, Players.Num(),
                            bConnectedToOutput ? TEXT(", wired to the AnimGraph output") : TEXT(""));
  return false; // the animation dispatcher sends Context.Resp when a handler returns false
}
} // namespace McpAnimationHandlers
