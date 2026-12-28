#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"  // MUST be first
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

// UE 5.0 deprecation warning suppression - BlendSpaceBase.h is deprecated but transitively included by engine headers
#if MCP_BLEND_SPACE_BASE_HEADER_DEPRECATED
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
#include "Animation/AnimSequence.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/Skeleton.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/AimOffsetBlendSpace.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#if MCP_BLEND_SPACE_BASE_HEADER_DEPRECATED
#pragma warning(pop)
#endif
#include "Engine/SkeletalMesh.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Factories/AnimSequenceFactory.h"
#include "Factories/AnimMontageFactory.h"
#include "Factories/AnimBlueprintFactory.h"
#include "EditorAssetLibrary.h"
#include "Misc/PackageName.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"

// Blend Space factories
#include "Factories/BlendSpaceFactoryNew.h"
#include "Factories/BlendSpaceFactory1D.h"

// Control Rig support (optional module)
#if __has_include("ControlRig.h")
#include "ControlRig.h"
#endif

// Control Rig Blueprint - header location changed in UE 5.5+
// UE 5.5+: ControlRigDeveloper/Public/ControlRigBlueprintLegacy.h
// UE 5.0-5.4: ControlRigBlueprint.h (various locations)
#if __has_include("ControlRigBlueprintLegacy.h")
#include "ControlRigBlueprintLegacy.h"
#define MCP_HAS_CONTROLRIG_BLUEPRINT 1
#elif __has_include("ControlRigBlueprint.h")
#include "ControlRigBlueprint.h"
#define MCP_HAS_CONTROLRIG_BLUEPRINT 1
#else
#define MCP_HAS_CONTROLRIG_BLUEPRINT 0
#endif

// RigVM Blueprint Generated Class (needed for ControlRig creation fallback in UE 5.1-5.4)
#if __has_include("RigVMBlueprintGeneratedClass.h")
#include "RigVMBlueprintGeneratedClass.h"
#endif

// Before URigVMBlueprintGeneratedClass (5.2) the class was UControlRigBlueprintGeneratedClass.
#if !MCP_HAS_RIGVM_BLUEPRINT_GENERATED_CLASS
#include "ControlRigBlueprintGeneratedClass.h"
#endif

// Control Rig Factory (for creating Control Rig assets)
// Note: ControlRigBlueprintFactory header is Public only in UE 5.5+
// For UE 5.1-5.4 we use a fallback implementation
#if MCP_HAS_CONTROLRIG_FACTORY && MCP_HAS_PUBLIC_CONTROLRIG_FACTORY
  #include "ControlRigBlueprintFactory.h"
#endif

// IK Rig support (UE 5.0+)
// Header path: Engine/Plugins/Animation/IKRig/Source/IKRig/Public/Rig/IKRigDefinition.h
#if __has_include("Rig/IKRigDefinition.h")
#include "Rig/IKRigDefinition.h"
#define MCP_HAS_IKRIG 1
#elif __has_include("IKRigDefinition.h")
#include "IKRigDefinition.h"
#define MCP_HAS_IKRIG 1
#else
#define MCP_HAS_IKRIG 0
#endif

// IK Rig Factory (for creating IK Rig assets)
#if __has_include("RigEditor/IKRigDefinitionFactory.h")
#include "RigEditor/IKRigDefinitionFactory.h"
#define MCP_HAS_IKRIG_FACTORY 1
#elif __has_include("IKRigDefinitionFactory.h")
#include "IKRigDefinitionFactory.h"
#define MCP_HAS_IKRIG_FACTORY 1
#else
#define MCP_HAS_IKRIG_FACTORY 0
#endif

// IK Retarget Factory
#if __has_include("RetargetEditor/IKRetargetFactory.h")
#include "RetargetEditor/IKRetargetFactory.h"
#define MCP_HAS_IKRETARGET_FACTORY 1
#elif __has_include("IKRetargetFactory.h")
#include "IKRetargetFactory.h"
#define MCP_HAS_IKRETARGET_FACTORY 1
#else
#define MCP_HAS_IKRETARGET_FACTORY 0
#endif

#if __has_include("Retargeter/IKRetargeter.h")
#include "Retargeter/IKRetargeter.h"
#define MCP_HAS_IKRETARGETER 1
#elif __has_include("IKRetargeter.h")
#include "IKRetargeter.h"
#define MCP_HAS_IKRETARGETER 1
#else
#define MCP_HAS_IKRETARGETER 0
#endif

// IK Retargeter Controller (for setting IK Rigs on retargeter)
#if __has_include("RetargetEditor/IKRetargeterController.h")
#include "RetargetEditor/IKRetargeterController.h"
#define MCP_HAS_IKRETARGETER_CONTROLLER 1
#else
#define MCP_HAS_IKRETARGETER_CONTROLLER 0
#endif

#if MCP_HAS_IKRETARGETER && MCP_HAS_IKRETARGETER_CONTROLLER && !MCP_HAS_IKRETARGETER_SET_IK_RIG
#include "UObject/UnrealType.h"
// Before UE 5.2 no controller call assigns a retargeter's target rig (5.0's SetTargetIKRig only remaps the chains,
// 5.1 has no target setter) and UIKRetargeter keeps the rig and its preview mesh private. So both are written
// through their UPROPERTYs, what the details panel edits, and the chains remap, as 5.2's SetIKRig does.
// MCP_IKRETARGETER_SET_TARGET_IKRIG calls this on 5.0 and 5.1.
inline void McpSetRetargetTargetRig(UIKRetargeterController* Controller, UIKRigDefinition* Rig)
{
    UIKRetargeter* Asset = Controller->GetAsset();
    auto SetObject = [Asset](const TCHAR* Name, UObject* Value)
    {
        if (FObjectPropertyBase* Prop = FindFProperty<FObjectPropertyBase>(UIKRetargeter::StaticClass(), Name))
        {
            Prop->SetObjectPropertyValue_InContainer(Asset, Value);
        }
    };
    SetObject(TEXT("TargetIKRigAsset"), Rig);
    SetObject(TEXT("TargetPreviewMesh"), Rig ? Rig->GetPreviewMesh() : nullptr);
    Controller->CleanChainMapping();
    Controller->AutoMapChains();
}
#endif

// Animation Blueprint Graph
#include "AnimationGraph.h"
#include "AnimGraphNode_StateMachine.h"
#include "AnimGraphNode_TransitionResult.h"
#include "AnimStateNode.h"

// Additional AnimGraph node types for state machine implementation
#include "AnimStateTransitionNode.h"

#include "AnimStateEntryNode.h"

#include "AnimationStateMachineGraph.h"

#include "AnimationStateMachineSchema.h"

// Animation State Graph (for creating individual states with BoundGraph)
#include "AnimationStateGraph.h"

#include "AnimationStateGraphSchema.h"

// Blend node types
#include "AnimGraphNode_TwoWayBlend.h"

#include "AnimGraphNode_LayeredBoneBlend.h"

#include "AnimGraphNode_SaveCachedPose.h"

#include "AnimGraphNode_Slot.h"

// Helper macros
#define ANIM_ERROR_RESPONSE(Msg, Code) \
    Response->SetBoolField(TEXT("success"), false); \
    Response->SetStringField(TEXT("error"), Msg); \
    Response->SetStringField(TEXT("errorCode"), Code); \
    return Response;

#define ANIM_SUCCESS_RESPONSE(Msg) \
    Response->SetBoolField(TEXT("success"), true); \
    Response->SetStringField(TEXT("message"), Msg);

class UAnimGraphNode_AssetPlayerBase;
class UAnimGraphNode_SequencePlayer;

namespace McpAnimationAuthoring {

FString NormalizeAnimPath(const FString& Path);
USkeleton* LoadSkeletonFromPathAnim(const FString& SkeletonPath);
USkeletalMesh* LoadSkeletalMeshFromPathAnim(const FString& MeshPath);
UAnimSequence* LoadAnimSequenceFromPath(const FString& AnimPath);
bool SaveAnimAsset(UObject* Asset, bool bShouldSave);
// SaveAnimAsset, then saved in Response: whether the edit reached disk (false for save false, which leaves it unsaved).
inline void SaveAnimAssetAndReport(UObject* Asset, bool bSave, const TSharedPtr<FJsonObject>& Response)
{
    const bool bSaved = SaveAnimAsset(Asset, bSave) && bSave;
    Response->SetBoolField(TEXT("saved"), bSaved);
}
// Response as ANIM_ERROR_RESPONSE leaves it, for a helper that reports a refusal and lets its caller return.
inline void SetAnimError(const TSharedPtr<FJsonObject>& Response, const FString& Message, const TCHAR* Code)
{
    Response->SetBoolField(TEXT("success"), false);
    Response->SetStringField(TEXT("error"), Message);
    Response->SetStringField(TEXT("errorCode"), Code);
}
// The T at Path, or null once Response holds "<What>: <Path>" under Code; the caller returns Response.
template <typename T>
T* LoadAnimAssetOrFail(const FString& Path, const TCHAR* What, const TCHAR* Code, const TSharedPtr<FJsonObject>& Response)
{
    T* Asset = Cast<T>(StaticLoadObject(T::StaticClass(), nullptr, *Path));
    if (!Asset)
    {
        SetAnimError(Response, FString::Printf(TEXT("%s: %s"), What, *Path), Code);
    }
    return Asset;
}
inline UBlendSpace* LoadBlendSpaceOrFail(const FString& Path, const TSharedPtr<FJsonObject>& Response)
{
    return LoadAnimAssetOrFail<UBlendSpace>(Path, TEXT("Could not load blend space"), TEXT("BLENDSPACE_NOT_FOUND"), Response);
}
inline UAnimMontage* LoadMontageOrFail(const FString& Path, const TSharedPtr<FJsonObject>& Response)
{
    return LoadAnimAssetOrFail<UAnimMontage>(Path, TEXT("Could not load montage"), TEXT("MONTAGE_NOT_FOUND"), Response);
}
// As LoadAnimSequenceFromPath loads (the path canonicalized first), or null once Response holds SEQUENCE_NOT_FOUND.
UAnimSequence* LoadAnimSequenceOrFail(const FString& Path, const TSharedPtr<FJsonObject>& Response);
// The Animation Blueprint at Path, the one in memory first (an earlier call may have left it unsaved), or null once
// Response holds ANIM_BP_NOT_FOUND. With OutAnimGraph, its AnimGraph too, or null once Response holds GRAPH_NOT_FOUND.
UAnimBlueprint* LoadAnimBlueprintOrFail(const FString& Path, const TSharedPtr<FJsonObject>& Response, UEdGraph** OutAnimGraph = nullptr);
// Where the engine keeps a bone track as Euler curves (the sequencer data model), each key's angles as they wind on
// from the key before, so the frames between two keys turn the short way; a key on either side of +-180 degrees, or a
// near-gimbal rotation read back with its yaw and roll flipped, otherwise spins the bone a full turn between keys. Each
// key keeps its rotation. The keys rewound; 0 where the engine keeps quaternions, which interpolate the short way.
int32 McpWindBoneRotationKeys(UAnimSequence& Sequence, FName Bone);
// An asset's sampling rate in frames a second: 30 for one that is no sequence, or a sequence that reports none (it has
// no sampled frames yet).
inline double AnimSamplingRate(UAnimSequenceBase* Asset)
{
    UAnimSequence* Sequence = Cast<UAnimSequence>(Asset);
    const double Rate = Sequence ? Sequence->GetSamplingFrameRate().AsDecimal() : 0.0;
    return Rate > KINDA_SMALL_NUMBER ? Rate : 30.0;
}
// Axis Index (0 horizontal, 1 vertical) of a blend space; BlendParameters is protected, so through reflection.
inline bool McpSetBlendSpaceAxis(UBlendSpace* BlendSpace, int32 Index, const FString& Name, float Min, float Max)
{
    FProperty* Prop = BlendSpace ? UBlendSpace::StaticClass()->FindPropertyByName(TEXT("BlendParameters")) : nullptr;
    FBlendParameter* Axes = Prop ? Prop->ContainerPtrToValuePtr<FBlendParameter>(BlendSpace) : nullptr;
    if (!Axes)
    {
        return false;
    }
    BlendSpace->Modify();
    Axes[Index].DisplayName = Name;
    Axes[Index].Min = Min;
    Axes[Index].Max = Max;
    Axes[Index].GridNum = 4;
    return true;
}
// The first AxisCount axes of a blend space as it holds them: axisName, minValue, maxValue, gridDivisions.
inline TArray<TSharedPtr<FJsonValue>> McpBlendSpaceAxesJson(const UBlendSpace* BlendSpace, int32 AxisCount)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (int32 Index = 0; Index < AxisCount; ++Index)
    {
        const FBlendParameter& Axis = BlendSpace->GetBlendParameter(Index);
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("axisName"), Axis.DisplayName);
        Row->SetNumberField(TEXT("minValue"), Axis.Min);
        Row->SetNumberField(TEXT("maxValue"), Axis.Max);
        Row->SetNumberField(TEXT("gridDivisions"), Axis.GridNum);
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Out;
}
// The montage's section names, comma-separated, for a refusal that names what exists.
inline FString McpMontageSectionNames(const UAnimMontage* Montage)
{
    TArray<FString> Names;
    for (const FCompositeSection& Section : Montage->CompositeSections)
    {
        Names.Add(Section.SectionName.ToString());
    }
    return FString::Join(Names, TEXT(", "));
}
// analyze_animation (Analysis/McpAnimAnalysis.cpp): a sequence's root path, foot contacts, loop
// seam and rotation spikes, sampled from its own frames.
TSharedPtr<FJsonObject> HandleAnalyzeAnimation(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// get_animation_info's times: where boneNames (all of them by default) are at each, in the component's space, as Response.poses
// (Analysis/McpAnimPoseRead.cpp); true with nothing added when no time is asked.
bool AddPoses(const UAnimSequence& Sequence, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode);
// auto_blend_space (Analysis/McpAnimAutoBlendSpace.cpp): a locomotion blend space laid out from its clips' own motion.
TSharedPtr<FJsonObject> HandleAutoBlendSpace(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// force_rebuild_blend_space (McpAnimBlendSpaceRebuild.cpp): revalidate the samples, rebuild the grid, compile the referencers.
TSharedPtr<FJsonObject> HandleBlendSpaceRebuild(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// add_footsteps (Analysis/McpAnimFootsteps.cpp): a Play Sound notify wherever a foot is set down in a walk or run cycle.
TSharedPtr<FJsonObject> HandleAddFootsteps(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);

// Why a notify cannot stand at Time on Track (past the end it never fires); empty when it can.
FString NotifyPlaceRefusal(const UAnimSequenceBase& Anim, float Time, int32 Track);
// Makes the tracks up to Track, as the editor makes one: a notify on a track that is not there trips an ensure.
void EnsureNotifyTrack(UAnimSequenceBase& Anim, int32 Track);

UEdGraph* GetAnimGraphFromBlueprint(UAnimBlueprint* AnimBP);
UAnimGraphNode_StateMachine* FindStateMachineNode(UEdGraph* Graph, const FString& Name);
TArray<UAnimGraphNode_StateMachine*> FindStateMachineNodes(UEdGraph* Graph, const FString& Name);
UAnimStateNode* FindStateNode(UAnimationStateMachineGraph* SMGraph, const FString& Name);
UAnimStateTransitionNode* FindTransitionNode(UAnimationStateMachineGraph* SMGraph, const FString& FromState, const FString& ToState);
// Fields' animation and animations (sequences or blend spaces) as players in the state's graph, the first on its Result, written to
// Response as animationsApplied; xVariable and yVariable drive a blend space's axes, written back as wired. False with why, before any
// node is made for a path that holds none; a refusal after that leaves nodes the caller takes back.
bool ApplyStateAnimations(UAnimStateNode& State, const TSharedPtr<FJsonObject>& Fields, const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode);
// The state of that name with what Fields says it plays, made when the machine has none (Blueprints/McpAnimBPStateTransitions.cpp), and
// the transition between two states with the settings Fields gives it. Null, false: why, and the handed step is taken back.
UAnimStateNode* PutState(UAnimationStateMachineGraph& Graph, const FString& Name, const TSharedPtr<FJsonObject>& Fields, const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode);
bool PutTransition(UAnimationStateMachineGraph& Graph, UAnimBlueprint& AnimBP, const FString& From, const FString& To, const TSharedPtr<FJsonObject>& Fields,
                   const TSharedPtr<FJsonObject>& Response, FString& OutError, FString& OutCode, bool& bOutChanged);
// A state machine node at X, Y in AnimGraph with its inner graph (a subgraph of AnimGraph) named Name and that graph's
// entry node; null with OutError and OutCode when the node made no graph (Blueprints/McpAnimGraphNodeMake.cpp).
UAnimGraphNode_StateMachine* CreateStateMachineNode(UEdGraph& AnimGraph, const FString& Name, int32 X, int32 Y,
                                                    FString& OutError, FString& OutCode);
// A node at X, Y in Graph that plays Sequence, or BlendSpace; a state named Name in a machine's graph; a transition there, which has no
// rule yet; the output pin of a node that reads Variable of the graph's Blueprint, null with nothing made where it has none of that name.
UAnimGraphNode_SequencePlayer* CreateSequencePlayer(UEdGraph& Graph, UAnimSequenceBase* Sequence, int32 X, int32 Y);
UAnimGraphNode_AssetPlayerBase* CreateBlendSpacePlayer(UEdGraph& Graph, UBlendSpace* BlendSpace, int32 X, int32 Y);
UAnimStateNode* AddStateNode(UAnimationStateMachineGraph& Graph, const FString& Name, int32 X, int32 Y);
UAnimStateTransitionNode* AddTransitionNode(UAnimationStateMachineGraph& Graph, UAnimStateNode& From, UAnimStateNode& To);
UEdGraphPin* AddVariableRead(UEdGraph& Graph, const FString& Variable, int32 X, int32 Y);
// Puts Node's Pose on the AnimGraph's Output Pose, under the slots there are, when nothing else is there or Params' connectToOutput asks
// for it in place of what is; a slot goes between the Output Pose and what it shows. connectedToOutput in Response says whether Node is
// shown now, a warning what is there instead. True when this call wired it.
bool WireToOutputPose(UEdGraph& AnimGraph, UEdGraphNode& Node, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Response);
// set_anim_graph_node_value (Blueprints/McpAnimGraphNodeLookup.cpp). FindAnimGraphNode looks in the
// AnimGraph and every graph under it for a node by object name or GUID, else by a custom name or title; a name several nodes
// share comes back in OutAmbiguous with a null node. ResolveAnimNodeProperty gives the property a dotted path names AND the
// memory it lives in (OutContainer is the embedded Node struct for a setting such as Sequence or PlayRate, not the graph
// node). An asset player's asset property is written with SetAnimPlayerAsset: the node's own setter, read back.
TSharedPtr<FJsonValue> DescribeAnimGraphNode(const UEdGraphNode* Node);
TArray<TSharedPtr<FJsonValue>> ListAnimGraphNodes(UAnimBlueprint* AnimBP, int32 Max);
UEdGraphNode* FindAnimGraphNode(UAnimBlueprint* AnimBP, const FString& Requested, TArray<UEdGraphNode*>& OutAmbiguous);
FProperty* ResolveAnimNodeProperty(UEdGraphNode* Node, const FString& Path, void*& OutContainer, FString& OutMissing);
// The embedded FAnimNode_Base struct an AnimGraph node keeps its runtime settings in (`Node`, `BlendNode` ...), as the
// engine finds it; null for a node that is no UAnimGraphNode_Base.
FStructProperty* AnimNodeStructProperty(const UEdGraphNode* Node);
// Gives Node the object name AnimGraphNode_<Wanted> (trimmed, characters an object name cannot hold become '_') when
// nothing else in its graph holds it and it fits an FName, and returns the name the node ends up with. FindAnimGraphNode
// matches Wanted normalized the same way after exact object names and GUIDs and before comments and titles, so the node is
// found by Wanted whatever its comment or title becomes.
FString NameAnimGraphNode(UEdGraphNode& Node, const FString& Wanted);
bool IsAnimPlayerAssetProperty(UEdGraphNode* Node, const FProperty* Property);
bool SetAnimPlayerAsset(UEdGraphNode* Node, const TSharedPtr<FJsonValue>& Value, FString& OutAssetPath, FString& OutError, FString& OutErrorCode);
// Wires the state machine's Entry node to StateNode when nothing else claims it;
// an entry-less machine compiles but never runs a single frame.
void EnsureStateMachineEntry(UAnimationStateMachineGraph* SMGraph, UAnimStateNode* StateNode, TSharedPtr<FJsonObject> Response);
// Attach what DOES exist to a response, so a name that missed is answerable.
// Nothing else can read a state machine's child graph: inspect_graph reaches
// AnimGraph and EventGraph only, so without these the sole way to discover a
// state name was to guess until a call stopped erroring.
void AddStateMachineInventory(UEdGraph* AnimGraph, TSharedPtr<FJsonObject> Response);
void AddStateInventory(UEdGraph* AnimGraph, const FString& MachineName, TSharedPtr<FJsonObject> Response);
// Applies crossfade / priority / automaticRule / bidirectional / the condition
// rule to one transition. Shared so add_transition arms what it creates instead
// of accepting those fields and dropping them. bOutChanged reports whether any
// of them was actually present: a caller probing whether a transition exists
// must not cost a recompile and a package write.
bool ApplyTransitionSettings(UAnimStateTransitionNode* TransNode, UAnimBlueprint* AnimBP,
                             const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response,
                             FString& OutError, FString& OutErrorCode, bool& bOutChanged);

TSharedPtr<FJsonObject> HandleSequenceAssetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSequenceTrackActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSequenceEventActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSequenceSettingsActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMontageAssetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMontageNotifyBlendActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlendSpaceAssetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlendSpaceSampleActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleAimOffsetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintAssetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintStateMachineActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintStateTransitionActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintTransitionRuleActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintBlendNodeActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintSlotLayerActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleBlueprintNodeValueActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleControlRigActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
#if MCP_HAS_CONTROLRIG_FACTORY
// A saved Control Rig Blueprint PackagePath/AssetName showing TargetSkeleton's preview mesh, or the Control Rig already
// there (bOutExisting then set, and nothing about it changed). Null with OutError when the path is no content path,
// another asset sits there or the Blueprint is not made.
UBlueprint* CreateControlRigBlueprint(const FString& AssetName, const FString& PackagePath, USkeleton* TargetSkeleton, FString& OutError,
                                      bool* bOutExisting = nullptr);
#endif
TSharedPtr<FJsonObject> HandleIKRigActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleIKRetargetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleAnimationInfoActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);

// Notify helpers shared by add_notify / add_notify_state (SequenceEvents /
// SequenceNotifyStates). Resolves "PlaySound", "AnimNotify_PlaySound",
// "/Script/Engine.AnimNotify_PlaySound" or a Blueprint class path to a class
// deriving from BaseClass; OutTried lists the candidates looked up.
UClass* ResolveNotifyClassByName(const FString& Requested, const TCHAR* Prefix, UClass* BaseClass, TArray<FString>& OutTried);
// "AnimNotify_PlaySound" -> "PlaySound", "BP_Footstep_C" -> "BP_Footstep".
FString NotifyNameFromClass(const UClass* NotifyClass, const TCHAR* Prefix);
TSharedPtr<FJsonObject> HandleSequenceNotifyStateAction(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);

} // namespace McpAnimationAuthoring

