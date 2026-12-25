// McpDailyMotionTests.cpp — the calls that write clips, Animation Blueprints and sequences, sent as a client sends them: what
// cannot be is refused, and what is named is the one that is meant.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AnimStateNode.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "AnimationStateMachineGraph.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneStringChannel.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Sections/MovieSceneStringSection.h"
#include "Tracks/MovieSceneStringTrack.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyClipsTest, "EngineWire.Daily.Clips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyMachinesTest, "EngineWire.Daily.Machines", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyBoundTest, "EngineWire.Daily.Bound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyClipsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    // A clip of one second.
    const FString Read = Daily.Run(TEXT(R"ew(
(let clip "/Game/DAILY/A_DAILY")
(animation_physics.create_animation_asset :kind "sequence" :name "A_DAILY" :path "/Game/DAILY" :skeletonPath "/Engine/EngineMeshes/SkeletalCube_Skeleton" :numFrames 30 :frameRate 30)
(animation_physics.edit_animation :edit "add_notify" :assetPath clip :notifyName "Step" :time 0.5 :trackIndex 2)
(animation_physics.edit_animation :edit "add_notify_state" :assetPath clip :notifyName "Windup" :startFrame 1 :endFrame 10 :trackIndex 1)
(let late (try (animation_physics.edit_animation :edit "add_notify" :assetPath clip :notifyName "Late" :time 9) "refused"))
(let long (try (animation_physics.edit_animation :edit "add_notify_state" :assetPath clip :notifyName "Long" :startFrame 1 :endFrame 500) "refused"))
(let deep (try (animation_physics.edit_animation :edit "add_notify" :assetPath clip :notifyName "Deep" :time 0.1 :trackIndex 900) "refused"))
(return (list late long deep))
)ew"));
    const UAnimSequence* Clip = Daily.Asset<UAnimSequence>(TEXT("A_"));
    if (Daily.bOff || !TestNotNull(TEXT("a clip"), Clip))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("past the end, or on a track nobody has, is refused"), Read, FString(TEXT("refused refused refused")));
#if WITH_EDITORONLY_DATA
    // In the order they play: the state from frame 1 comes before the step at half a second.
    TestTrue(TEXT("two notifies, each on a track the clip has"), Clip->Notifies.Num() == 2 && Clip->AnimNotifyTracks.Num() == 3 && Clip->Notifies[0].TrackIndex == 1 && Clip->Notifies[1].TrackIndex == 2);
#endif
    return true;
}

// Run is not there because RunAndGun is; and what is no gameplay ability is not answered as read.
bool FMcpDailyMachinesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(let graph "/Game/DAILY/ABP_DAILY")
(animation_physics.create_animation_blueprint :name "ABP_DAILY" :path "/Game/DAILY" :skeletonPath "/Engine/EngineMeshes/SkeletalCube_Skeleton")
(animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "RunAndGun")
(animation_physics.edit_anim_graph :edit "create_state_machine" :blueprintPath graph :machineName "Run")
(animation_physics.edit_anim_graph :edit "add_state" :blueprintPath graph :stateMachineName "Run" :stateName "Idle")
(blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor")
(return (list (try (manage_gas.get_gas_info :assetPath "/Game/DAILY/BP_DAILY") "refused")))
)ew"));
    UAnimBlueprint* Made = Daily.Asset<UAnimBlueprint>(TEXT("ABP_"));
    const UEdGraph* Graph = Made ? McpAnimationAuthoring::GetAnimGraphFromBlueprint(Made) : nullptr;
    if (Daily.bOff || !TestNotNull(TEXT("an Animation Blueprint"), Graph))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("an Actor Blueprint is no gameplay ability"), Read, FString(TEXT("refused")));
    FString Machines;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (UAnimGraphNode_StateMachine* Machine = Cast<UAnimGraphNode_StateMachine>(Node))
        {
            int32 States = 0;
            for (const UEdGraphNode* Inner : Machine->EditorStateMachineGraph->Nodes)
            {
                States += Inner && Inner->IsA<UAnimStateNode>() ? 1 : 0;
            }
            Machines += FString::Printf(TEXT("%s %d "), *Machine->GetStateMachineName(), States);
        }
    }
    TestEqual(TEXT("two machines, the state in the one named"), Machines, FString(TEXT("RunAndGun 0 Run 1 ")));
    return true;
}

// An actor and a binding that is not its own do not go together; the keys of a text track go as any other's; the tags of a
// sequence are written on a sequence.
bool FMcpDailyBoundTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Bound = Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_B" :location (list 500 0 300000))
(let film "/Game/DAILY/SEQ_DAILY")
(sequence.create :name "SEQ_DAILY" :path "/Game/DAILY" :frameRate 30 :durationFrames 60)
(let a (sequence.edit_sequence_bindings :edit "add_actor" :path film :actorName "DAILY_A"))
(let b (sequence.edit_sequence_bindings :edit "add_actor" :path film :actorName "DAILY_B"))
(let wrong (try (sequence.cinematic.add_cinematic_track :trackKind "transform" :path film :actorName "DAILY_A" :bindingGuid b.bindingGuid) "refused"))
(let right (sequence.cinematic.add_cinematic_track :trackKind "transform" :path film :actorName "DAILY_A" :bindingGuid a.bindingGuid))
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(let tagged (try (sequence.set_metadata :path "/Game/DAILY/M_DAILY" :key "Author" :value "me") "refused"))
(return (list wrong (if (== right.bindingGuid a.bindingGuid) 1 0) tagged))
)ew"));
    ULevelSequence* Film = Daily.Asset<ULevelSequence>(TEXT("SEQ_"));
    if (Daily.bOff || !TestNotNull(TEXT("a sequence"), Film))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("one actor on another's binding is refused, on its own it goes; a material is no sequence"), Bound, FString(TEXT("refused 1 refused")));
    UMovieScene* Scene = Film->GetMovieScene();
    UMovieSceneTrack* Titles = MCP_ADD_MOVIESCENE_TRACK(Scene, UMovieSceneStringTrack::StaticClass());
    UMovieSceneSection* Section = Titles ? Titles->CreateNewSection() : nullptr;
    FMovieSceneStringChannel* Words = Section ? Section->GetChannelProxy().GetChannel<FMovieSceneStringChannel>(0) : nullptr;
    if (!TestNotNull(TEXT("a text track"), Words))
    {
        return false;
    }
    Titles->AddSection(*Section);
    for (const int32 Frame : {0, 10, 20})
    {
        Words->GetData().AddKey(FFrameRate::TransformTime(FFrameTime(Frame), Scene->GetDisplayRate(), Scene->GetTickResolution()).FloorToFrame(), FString::FromInt(Frame));
    }
    const FString Gone = Daily.Run(TEXT(R"ew(
(let one (sequence.delete :deleteScope "keyframe" :path "/Game/DAILY/SEQ_DAILY" :trackName "MovieSceneStringTrack" :frame 10))
(let rest (sequence.delete :deleteScope "keyframe" :path "/Game/DAILY/SEQ_DAILY" :trackName "MovieSceneStringTrack"))
(return (list one.removedKeys rest.removedKeys))
)ew"), {TEXT("sequence.delete")});
    TestEqual(TEXT("the title at frame 10, then the other two"), Gone, FString(TEXT("1 2")));
    return true;
}
#endif
