#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_StateResult.h"

#include "AnimStateEntryNode.h"

namespace McpAnimationAuthoring
{
namespace
{
UEdGraphPin *SolePin(UEdGraphNode *Node, EEdGraphPinDirection Direction)
{
    if (Node)
    {
        for (UEdGraphPin *Pin : Node->Pins)
        {
            if (Pin && Pin->Direction == Direction)
            {
                return Pin;
            }
        }
    }
    return nullptr;
}
} // namespace

namespace
{
// Every animation the state is to play, loaded: a path that holds none, or one of another skeleton, is refused before any node is made.
bool LoadStateAnimations(const UAnimBlueprint* AnimBP, const TSharedPtr<FJsonObject>& Fields, TArray<UAnimationAsset*>& OutAssets, FString& OutError, FString& OutCode)
{
    TArray<FString> Paths = McpHandlerUtils::GetStringArrayField(Fields, TEXT("animations"));
    Paths.Insert(GetJsonStringField(Fields, TEXT("animation")), 0);
    for (const FString& Path : Paths)
    {
        if (Path.IsEmpty())
        {
            continue;
        }
        UAnimationAsset* const Asset = LoadObject<UAnimationAsset>(nullptr, *NormalizeAnimPath(Path));
        UClass* const Class = Asset ? Asset->GetClass() : nullptr;
        if (!Asset || (GetDefault<UAnimGraphNode_SequencePlayer>()->SupportsAssetClass(Class) == EAnimAssetHandlerType::NotSupported &&
                       GetDefault<UAnimGraphNode_BlendSpacePlayer>()->SupportsAssetClass(Class) == EAnimAssetHandlerType::NotSupported))
        {
            OutError = FString::Printf(TEXT("%s is %s; a state plays an animation sequence or a blend space."), *Path,
                                       Asset ? *(TEXT("a ") + Class->GetName()) : TEXT("no animation that can be loaded"));
            OutCode = TEXT("ANIMATION_NOT_FOUND");
            return false;
        }
        const USkeleton* const Target = AnimBP ? AnimBP->TargetSkeleton.Get() : nullptr;
        if (Target && Asset->GetSkeleton() && !MCP_SKELETON_COMPATIBLE(Target, Asset->GetSkeleton()))
        {
            OutError = FString::Printf(TEXT("%s is made for skeleton %s, and this Animation Blueprint animates %s."), *Path,
                                       *Asset->GetSkeleton()->GetPathName(), *Target->GetPathName());
            OutCode = TEXT("SKELETON_MISMATCH");
            return false;
        }
        OutAssets.Add(Asset);
    }
    return true;
}

// An axis of a blend space player follows a variable: the one asked for, else the one that is named like the axis. With neither it
// stands still, and the reply says so. False when the one asked for cannot drive it.
bool FeedAxis(UEdGraphNode& Player, const UBlendSpace& BlendSpace, int32 Axis, const TSharedPtr<FJsonObject>& Fields, const TSharedPtr<FJsonObject>& Response, FString& OutError)
{
    const TCHAR* const Field = Axis == 0 ? TEXT("xVariable") : TEXT("yVariable");
    const FString Asked = GetJsonStringField(Fields, Field), Shown = BlendSpace.GetBlendParameter(Axis).DisplayName;
    const FString Variable = Asked.IsEmpty() ? Shown : Asked;
    UEdGraph& Graph = *Player.GetGraph();
    UEdGraphPin* const In = Axis == 1 && BlendSpace.IsA<UBlendSpace1D>() ? nullptr : Player.FindPin(Axis == 0 ? TEXT("X") : TEXT("Y"), EGPD_Input);
    if (Asked.IsEmpty() && (!In || In->LinkedTo.Num() > 0))
    {
        return true; // no such axis, or one that is driven already
    }
    UEdGraphPin* const Read = In ? AddVariableRead(Graph, Variable, Player.NodePosX - 260, Player.NodePosY + 60 * Axis) : nullptr;
    if (Read && Graph.GetSchema()->TryCreateConnection(Read, In))
    {
        Response->SetStringField(Field, Variable);
        return true;
    }
    if (Read)
    {
        Graph.RemoveNode(Read->GetOwningNode());
    }
    if (!Asked.IsEmpty())
    {
        OutError = !In ? FString::Printf(TEXT("%s has one axis, %s: there is nothing for yVariable to drive."), *BlendSpace.GetName(), *BlendSpace.GetBlendParameter(0).DisplayName)
                       : FString::Printf(TEXT("%s is no number variable of this Animation Blueprint, so it cannot drive the axis %s of %s."), *Asked, *Shown, *BlendSpace.GetName());
        return false;
    }
    McpHandlerUtils::AppendWarning(Response, FString::Printf(TEXT("Nothing drives the axis %s of %s, so it stands still: send %s with a number variable of the Animation Blueprint."),
                                                             *Shown, *BlendSpace.GetName(), Field));
    return true;
}
} // namespace

// add_state used to create an EMPTY state and answer success: the animations
// the caller passed were never read at all. A whole locomotion state machine
// could be authored, compiled and saved without one frame of animation in it --
// the character just stood in its reference pose, every call reported success,
// and nothing in any reply said why.
//
// Only the FIRST animation can drive the state, because a state graph has a
// single Result pose. The rest are still created, and every entry reports its
// own `connected` flag, so a caller can see exactly what plays instead of
// having to guess.
bool ApplyStateAnimations(UAnimStateNode& State, const TSharedPtr<FJsonObject>& Fields, const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode)
{
    TArray<UAnimationAsset*> Assets;
    if (!LoadStateAnimations(Cast<UAnimBlueprint>(FBlueprintEditorUtils::FindBlueprintForNode(&State)), Fields, Assets, OutError, OutCode))
    {
        return false;
    }
    OutCode = TEXT("INVALID_ARGUMENT");
    if (!Assets.ContainsByPredicate([](const UAnimationAsset* Each) { return Each->IsA<UBlendSpace>(); }) && (Fields->HasField(TEXT("xVariable")) || Fields->HasField(TEXT("yVariable"))))
    {
        OutError = TEXT("xVariable and yVariable drive the axes of a blend space, and the state is given none to play.");
        return false;
    }
    UEdGraph* const StateGraph = State.BoundGraph;
    UEdGraphPin* In = nullptr;
    for (UEdGraphNode* Node : StateGraph->Nodes)
    {
        In = Node && Node->IsA<UAnimGraphNode_StateResult>() ? Node->FindPin(TEXT("Result"), EGPD_Input) : In;
    }
    TArray<TSharedPtr<FJsonValue>> Applied;
    for (int32 Index = 0; Index < Assets.Num(); ++Index)
    {
        UBlendSpace* const BlendSpace = Cast<UBlendSpace>(Assets[Index]);
        // The player that plays it there already, when the call is one sent again.
        UAnimGraphNode_AssetPlayerBase* Player = Index == 0 && In && In->LinkedTo.Num() == 1 ? Cast<UAnimGraphNode_AssetPlayerBase>(In->LinkedTo[0]->GetOwningNode()) : nullptr;
        Player = Player && Player->GetAnimationAsset() == Assets[Index] ? Player
            : BlendSpace ? CreateBlendSpacePlayer(*StateGraph, BlendSpace, -400, Index * 160)
                         : CreateSequencePlayer(*StateGraph, CastChecked<UAnimSequenceBase>(Assets[Index]), -400, Index * 160);
        if (BlendSpace && !(FeedAxis(*Player, *BlendSpace, 0, Fields, Response, OutError) && FeedAxis(*Player, *BlendSpace, 1, Fields, Response, OutError)))
        {
            return false;
        }
        // Let the schema break the old pose link, not us. A Result pin takes one
        // link, so TryCreateConnection answers BREAK_OTHERS_B and clears it
        // itself -- and answers DISALLOW without touching anything. Breaking the
        // link first instead meant a refused connection left the state with no
        // pose at all, which is worse than the pose it already had.
        UEdGraphPin* const Out = Player->FindPin(TEXT("Pose"), EGPD_Output);
        const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("animationPath"), Assets[Index]->GetPathName());
        Entry->SetStringField(TEXT("nodeId"), Player->NodeGuid.ToString());
        Entry->SetBoolField(TEXT("connected"), Index == 0 && Out && In && (In->LinkedTo.Contains(Out) || StateGraph->GetSchema()->TryCreateConnection(Out, In)));
        Applied.Add(MakeShared<FJsonValueObject>(Entry));
    }
    if (Applied.Num() > 0)
    {
        Response->SetArrayField(TEXT("animationsApplied"), Applied);
    }
    return true;
}

void EnsureStateMachineEntry(UAnimationStateMachineGraph *SMGraph,
                             UAnimStateNode *StateNode, TSharedPtr<FJsonObject> Response)
{
    if (!SMGraph || !StateNode)
    {
        return;
    }
    for (UEdGraphNode *Node : SMGraph->Nodes)
    {
        UAnimStateEntryNode *Entry = Cast<UAnimStateEntryNode>(Node);
        UEdGraphPin *EntryPin = Entry ? Entry->FindPin(TEXT("Entry"), EGPD_Output) : nullptr;
        if (!EntryPin && Entry)
        {
            EntryPin = SolePin(Entry, EGPD_Output);
        }
        if (!EntryPin || EntryPin->LinkedTo.Num() > 0)
        {
            continue;
        }
        UEdGraphPin *StatePin = SolePin(StateNode, EGPD_Input);
        if (StatePin)
        {
            EntryPin->MakeLinkTo(StatePin);
            if (Response.IsValid())
            {
                Response->SetStringField(TEXT("entryState"), StateNode->GetStateName());
            }
        }
        return;
    }
}

} // namespace McpAnimationAuthoring
