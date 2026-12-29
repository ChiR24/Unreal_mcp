// McpDailyFigureTests.cpp — a figure that stands and walks, made as a client makes it: a Character Blueprint with its body, an Animation
// Blueprint with a state machine whose walk is a blend space, and a slot for a montage; then a Play that reads its feet. And what a machine
// is refused for, which leaves nothing of it behind.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimBlueprint.h"
#include "AnimGraphNode_Root.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Character.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyFigureTest, "EngineWire.Daily.Figure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyMachineRefusedTest, "EngineWire.Daily.MachineRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpDailyFigure
{
// The names a script here uses: the engine's own figure with an idle and a walk, and what the test makes.
FString With(const TCHAR* Script)
{
    return FString(TEXT(R"ew(
(let kit "/Engine/Tutorial/SubEditors/TutorialAssets/Character/")
(let graph "/Game/DAILY/ABP_DAILY")
(let pace "/Game/DAILY/BS_DAILY")
(animation_physics.create_animation_blueprint :name "ABP_DAILY" :path "/Game/DAILY" :skeletalMeshPath (+ kit "TutorialTPP"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath graph :variableName "Speed" :variableType "Float")
)ew")) + Script;
}

const UEdGraphPin* OutputPose(const UAnimBlueprint& Blueprint)
{
    for (UEdGraphNode* Node : McpAnimationAuthoring::GetAnimGraphFromBlueprint(const_cast<UAnimBlueprint*>(&Blueprint))->Nodes)
    {
        if (Node && Node->IsA<UAnimGraphNode_Root>())
        {
            return Node->FindPin(TEXT("Result"), EGPD_Input);
        }
    }
    return nullptr;
}
} // namespace McpDailyFigure

bool FMcpDailyFigureTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString Made = Daily->Run(*McpDailyFigure::With(TEXT(R"ew(
(animation_physics.create_animation_asset :kind "blend_space_1d" :name "BS_DAILY" :path "/Game/DAILY" :skeletonPath (+ kit "TutorialTPP_Skeleton") :axisName "Speed" :axisMax 200)
(animation_physics.edit_blend_space :edit "add_sample" :assetPath pace :animationPath (+ kit "Tutorial_Idle") :sampleValue 0)
(animation_physics.edit_blend_space :edit "add_sample" :assetPath pace :animationPath (+ kit "Tutorial_Walk_Fwd") :sampleValue 200)
(blueprint.write_graph_from_code :blueprintPath graph :code "(event EventBlueprintUpdateAnimation (DeltaTimeX)\n  (Variables|Default|SetSpeed (Math|Vector|VectorLengthXY (Transformation|GetVelocity (Animation|TryGetPawnOwner)))))")
(let slot (animation_physics.edit_anim_graph :edit "add_slot_node" :blueprintPath graph :slotName "DefaultSlot"))
(let legs (animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "Legs"
  :states (list (obj :name "Stand" :animation (+ kit "Tutorial_Idle")) (obj :name "Go" :animation pace))
  :transitions (list (obj :sourceState "Stand" :targetState "Go" :conditionVariable "Speed" :conditionValue 10 :blendTime 0.1)
                     (obj :sourceState "Go" :targetState "Stand" :conditionVariable "Speed" :conditionComparison "less" :conditionValue 10 :blendTime 0.1))))
(let body (manage_character.create_character_blueprint :name "BP_DAILY" :path "/Game/DAILY" :skeletalMeshPath (+ kit "TutorialTPP")))
(manage_character.configure_character :setting "mesh_component" :blueprintPath body.blueprintPath :animBlueprintPath graph)
(manage_character.configure_character :setting "movement_speeds" :blueprintPath body.blueprintPath :walkSpeed 200)
(animation_physics.create_animation_asset :kind "montage" :name "AM_DAILY" :path "/Game/DAILY" :animationPath (+ kit "Tutorial_Walk_Fwd"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath body.blueprintPath :variableName "Walks" :variableType "Boolean")
(blueprint.write_graph_from_code :blueprintPath body.blueprintPath :code "(event EventTick (DeltaSeconds)\n  (if (Variables|Default|GetWalks)\n    (Pawn|Input|AddMovementInput (Transformation|GetActorForwardVector) 1.0)))")
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000) :scale (list 60 60 1))
(control_actor.spawn :spawnKind "blueprint" :blueprintPath body.blueprintPath :actorName "DAILY_S" :location (list 0 0 300140))
(return (list slot.connectedToOutput legs.connectedToOutput legs.compiled legs.entryState (len legs.states) body.meshRotation.yaw))
)ew")));
    UAnimBlueprint* const Graph = Daily->Asset<UAnimBlueprint>(TEXT("ABP_"));
    const UBlueprint* const Body = Daily->Asset<UBlueprint>(TEXT("BP_"));
    if (Daily->bOff || !TestTrue(TEXT("an Animation Blueprint and a character"), Graph && Body && Body->GeneratedClass))
    {
        return Daily->bOff;
    }
    TestEqual(TEXT("slot and machine are on the Output Pose, it compiles, starts in its first state of two, and the body is turned to the front"), Made, FString(TEXT("1 1 1 Stand 2 -90")));
    // The floor it stands on hangs in the sky, which may be told; of what it is made of nothing is.
    TestEqual(TEXT("and nothing of it is warned of"), FString::Join(Daily->Warnings.FilterByPredicate([](const FString& Each) { return Each.Contains(TEXT("BP_")) || Each.Contains(TEXT("BS_")); }), TEXT(" / ")), FString());
    const UEdGraphPin* const Pose = McpDailyFigure::OutputPose(*Graph);
    const UEdGraphNode* const Top = Pose && Pose->LinkedTo.Num() == 1 ? Pose->LinkedTo[0]->GetOwningNode() : nullptr;
    const UEdGraphPin* const Under = Top ? Top->FindPin(TEXT("Source"), EGPD_Input) : nullptr;
    TestTrue(TEXT("the slot is over the machine, whichever came first"), Under && Under->LinkedTo.Num() == 1 && Under->LinkedTo[0]->GetOwningNode()->IsA<UAnimGraphNode_StateMachine>());
    const ACharacter* const Defaults = Cast<ACharacter>(Body->GeneratedClass->GetDefaultObject());
    TestTrue(FString::Printf(TEXT("and the feet are at the capsule's bottom (%.1f)"), Defaults ? Defaults->GetMesh()->GetRelativeLocation().Z : 0.0),
             Defaults && FMath::Abs(Defaults->GetMesh()->GetRelativeLocation().Z + Defaults->GetDefaultHalfHeight()) < 6.0);

    // Standing, then standing with a walk played over it as a montage, then walking: what a foot does, and how far the body gets. No
    // camera has to see it, and its mesh keeps its own setting for that.
    Daily->Start(TEXT(R"ew(
(control_editor.play :control "play")
(wait 1)
(let stand (control_actor.get_transform :readMode "motion" :actorName "DAILY_S" :durationSeconds 0.8 :intervalSeconds 0.05 :points (list "foot_l") :groundTrace true))
(animation_physics.play_montage :actorName "DAILY_S" :montagePath "/Game/DAILY/AM_DAILY")
(let act (control_actor.get_transform :readMode "motion" :actorName "DAILY_S" :durationSeconds 0.9 :intervalSeconds 0.05 :points (list "foot_l") :groundTrace true))
(inspect.set_property :actorName "DAILY_S" :propertyName "Walks" :value true)
(wait 1)
(let walk (control_actor.get_transform :readMode "motion" :actorName "DAILY_S" :durationSeconds 1.5 :intervalSeconds 0.05 :points (list "foot_l") :groundTrace true))
(let lift (map run (list stand act walk) (- run.pointStats.foot_l.maxAboveGround run.pointStats.foot_l.minAboveGround)))
(let far (map run (list stand act walk) (- (nth run.samples (- (len run.samples) 1)).location.x (nth run.samples 0).location.x)))
(let own (inspect.get_property :actorName "DAILY_S" :propertyName "Mesh.VisibilityBasedAnimTickOption"))
(control_editor.play :control "stop")
(return (list (if (contains own.value "Refresh") "held" "own") (< (nth lift 0) 2) (< stand.pointStats.foot_l.minAboveGround 20) (> (nth lift 1) 8) (< (nth far 1) 5) (> (nth lift 2) 8) (> (nth far 2) 200)
  (nth lift 0) stand.pointStats.foot_l.minAboveGround (nth lift 1) (nth far 1) (nth lift 2) (nth far 2)))
)ew"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if ((!Daily->IsDone() || McpHandlerUtils::IsPlaySessionRunning()) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        const FString Read = Daily->Finish();
        TestTrue(FString::Printf(TEXT("standing, a foot is still and on the ground; under the montage it is lifted on the spot; walking, it is lifted and the body goes where it looks (%s)"), *Read),
                 Daily->bOff || Read.StartsWith(TEXT("own 1 1 1 1 1 1 ")));
        return true;
    }));
    return true;
}

bool FMcpDailyMachineRefusedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(*McpDailyFigure::With(TEXT(R"ew(
(blueprint.edit_variable :edit "add_variable" :blueprintPath graph :variableName "Falls" :variableType "Boolean")
(blueprint.edit_variable :edit "add_variable" :blueprintPath graph :variableName "Steps" :variableType "Integer")
(let idle (+ kit "Tutorial_Idle"))
(let lost (try (animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "Lost" :states (list (obj :name "Stand" :animation idle) (obj :name "Go" :animation "/Game/DAILY/A_Nobody"))) "refused"))
(let nowhere (try (animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "Lost" :states (list (obj :name "Stand" :animation idle)) :transitions (list (obj :sourceState "Stand" :targetState "Fly"))) "refused"))
(let mixed (try (animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "Lost" :states (list (obj :name "Stand" :animation idle) (obj :name "Fall" :animation idle))
  :transitions (list (obj :sourceState "Stand" :targetState "Fall" :conditionVariable "Falls" :conditionComparison "greater"))) "refused"))
(let plain (animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "Body" :states (list (obj :name "Stand" :animation idle) (obj :name "Fall" :animation idle))
  :transitions (list (obj :sourceState "Stand" :targetState "Fall" :conditionVariable "Falls") (obj :sourceState "Fall" :targetState "Stand" :conditionVariable "Steps" :conditionComparison "less_equal" :conditionValue 3))))
(let tree (animation_physics.edit_anim_graph :edit "create_blend_tree" :blueprintPath graph :treeName "Moves" :animations (list idle (+ kit "Tutorial_Walk_Fwd")) :indexVariable "Steps" :connectToOutput false))
(return (list lost nowhere mixed plain.compiled (nth plain.transitions 0) (nth plain.transitions 1) tree.poseCount))
)ew")));
    const UAnimBlueprint* const Graph = Daily.Asset<UAnimBlueprint>(TEXT("ABP_"));
    if (Daily.bOff || !TestNotNull(TEXT("an Animation Blueprint"), Graph))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("an animation nobody has, a state nobody made and a bool that is to be greater are refused; a bool is asked itself, a whole number compared"), Read,
              FString(TEXT("refused refused refused 1 Stand -> Fall: Falls true Fall -> Stand: Steps less_equal 3.0 2")));
    TestTrue(FString::Printf(TEXT("what no graph sets is told (%s)"), *FString::Join(Daily.Warnings, TEXT(" / "))),
             Daily.Warnings.ContainsByPredicate([](const FString& Each) { return Each.Contains(TEXT("sets Falls, Steps")); }));
    FString Machines;
    for (const UEdGraphNode* Node : McpAnimationAuthoring::GetAnimGraphFromBlueprint(const_cast<UAnimBlueprint*>(Graph))->Nodes)
    {
        const UEdGraphPin* const Chooses = Node->FindPin(TEXT("ActiveChildIndex"));
        TestTrue(TEXT("a variable chooses the animation of a blend tree"), !Chooses || Chooses->LinkedTo.Num() == 1);
        const UAnimGraphNode_StateMachine* const Machine = Cast<UAnimGraphNode_StateMachine>(Node);
        Machines += Machine ? const_cast<UAnimGraphNode_StateMachine*>(Machine)->GetStateMachineName() : FString();
    }
    TestEqual(TEXT("and what was refused left no machine"), Machines, FString(TEXT("Body")));
    return true;
}
#endif
