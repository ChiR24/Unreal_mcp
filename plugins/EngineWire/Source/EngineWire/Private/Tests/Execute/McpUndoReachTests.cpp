// McpUndoReachTests.cpp — one undo takes back all of a call, what it wrote into the objects inside the asset included. A
// transition's settings, a timeline's keys, a sense's settings and a skeleton's slot groups are in objects of their own: a
// step that did not record those left them as the call had set them, while undo named the call as undone.

#include "Testing/McpIsolatedTest.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AnimStateTransitionNode.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "Curves/CurveFloat.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/TimelineTemplate.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUndoReachTest, "EngineWire.Execute.UndoReach",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpUndoReachTest
{
// SubAction of the parent Tool on Blueprint, its reply kept here. The Blueprints are under /Temp, which nothing saves.
FMcpCapturedResponse Ask(const TCHAR* Tool, const TCHAR* SubAction, const UBlueprint& Blueprint, const TCHAR* Fields)
{
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Fields)), Payload);
    Payload->SetStringField(TEXT("subAction"), SubAction);
    Payload->SetStringField(TEXT("blueprintPath"), Blueprint.GetPathName());
    Payload->SetBoolField(TEXT("save"), false);
    const FString Id = TEXT("undo-reach-test");
    return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, Tool, Payload, nullptr); }, false);
}

int32 KeysOf(const UBlueprint& Blueprint)
{
    const UTimelineTemplate* Rise = Blueprint.FindTimelineTemplateByVariableName(TEXT("Rise"));
    return Rise && Rise->FloatTracks.Num() == 1 && Rise->FloatTracks[0].CurveFloat ? Rise->FloatTracks[0].CurveFloat->FloatCurve.GetNumKeys() : INDEX_NONE;
}

float SightOf(const UBlueprint& Blueprint)
{
    for (const USCS_Node* Node : Blueprint.SimpleConstructionScript->GetAllNodes())
    {
        if (UAIPerceptionComponent* Senses = Node ? Cast<UAIPerceptionComponent>(Node->ComponentTemplate) : nullptr)
        {
            for (auto It = Senses->GetSensesConfigIterator(); It; ++It)
            {
                if (const UAISenseConfig_Sight* Sight = Cast<UAISenseConfig_Sight>(*It))
                {
                    return Sight->SightRadius;
                }
            }
        }
    }
    return -1.0f;
}
} // namespace McpUndoReachTest

bool FMcpUndoReachTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpUndoReachTest;
    const FString Folder = TEXT("/Temp/McpUndoReach_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const auto Make = [&Folder](const TCHAR* Name, UClass* Parent, UClass* Class, UClass* Generated)
    {
        return FKismetEditorUtilities::CreateBlueprint(Parent, CreatePackage(*(Folder / Name)), Name, BPTYPE_Normal, Class, Generated);
    };
    UAnimBlueprint* Anim = Cast<UAnimBlueprint>(Make(TEXT("ABP_Undo"), UAnimInstance::StaticClass(), UAnimBlueprint::StaticClass(),
                                                     UAnimBlueprintGeneratedClass::StaticClass()));
    UBlueprint* Actor = Make(TEXT("BP_Undo"), AActor::StaticClass(), UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestTrue(TEXT("two Blueprints"), Anim && Actor))
    {
        return false;
    }
    USkeleton* Skeleton = NewObject<USkeleton>(CreatePackage(*(Folder / TEXT("SK_Undo"))), TEXT("SK_Undo"), RF_Public | RF_Standalone);
    Anim->TargetSkeleton = Skeleton;
    ON_SCOPE_EXIT
    {
        GEditor->Trans->Reset(FText::FromString(TEXT("Mcp undo reach test")));
        for (UObject* Made : TArray<UObject*>{Anim, Actor, Skeleton})
        {
            Made->GetPackage()->SetDirtyFlag(false);
        }
        McpLetGoBlueprint(Anim);
        McpLetGoBlueprint(Actor);
        Skeleton->ClearFlags(RF_Public | RF_Standalone);
        Skeleton->MarkAsGarbage();
    };
    const auto Undo = [this](const TCHAR* What) { TestTrue(FString::Printf(TEXT("undo of %s"), What), GEditor->UndoTransaction()); };

    // A transition: what it blends by is the node's own, beside the graph its rule is in.
    const auto Edit = [Anim](const TCHAR* SubAction, const TCHAR* Fields) { return Ask(TEXT("animation_physics"), SubAction, *Anim, Fields); };
    Edit(TEXT("add_state_machine"), TEXT(R"({"stateMachineName": "Loco"})"));
    Edit(TEXT("add_state"), TEXT(R"({"stateMachineName": "Loco", "stateName": "Idle"})"));
    Edit(TEXT("add_state"), TEXT(R"({"stateMachineName": "Loco", "stateName": "Run"})"));
    const FMcpCapturedResponse Added = Edit(TEXT("add_transition"), TEXT(R"({"stateMachineName": "Loco", "fromState": "Idle", "toState": "Run", "blendTime": 0.3})"));
    UAnimStateTransitionNode* Transition = nullptr;
    for (TObjectIterator<UAnimStateTransitionNode> It; It; ++It)
    {
        Transition = It->GetTypedOuter<UAnimBlueprint>() == Anim ? *It : Transition;
    }
    if (TestNotNull(FString::Printf(TEXT("a transition (%s)"), *Added.Message), Transition))
    {
        const auto IsAsMade = [Transition] { return FMath::IsNearlyEqual(Transition->CrossfadeDuration, 0.3f) && Transition->PriorityOrder == 1; };
        TestTrue(TEXT("it blends as asked"), IsAsMade());
        const FMcpCapturedResponse Set = Edit(TEXT("set_transition_rules"),
            TEXT(R"({"stateMachineName": "Loco", "fromState": "Idle", "toState": "Run", "blendTime": 0.7, "priorityOrder": 4})"));
        TestTrue(FString::Printf(TEXT("its settings change (%s)"), *Set.Message),
                 Set.bSuccess && FMath::IsNearlyEqual(Transition->CrossfadeDuration, 0.7f) && Transition->PriorityOrder == 4);
        Undo(TEXT("set_transition_rules"));
        TestTrue(TEXT("gives a transition its settings back"), IsAsMade());

        const int32 RuleNodes = Transition->GetBoundGraph()->Nodes.Num();
        const FMcpCapturedResponse Refused = Edit(TEXT("set_transition_rules"),
            TEXT(R"({"stateMachineName": "Loco", "fromState": "Idle", "toState": "Run", "blendTime": 0.9, "conditionVariable": "NoSuchVariable"})"));
        TestEqual(TEXT("a rule on a variable the Blueprint lacks is refused"), Refused.ErrorCode, FString(TEXT("TRANSITION_RULE_FAILED")));
        TestTrue(TEXT("and leaves neither its blend time nor half a rule"), IsAsMade() && Transition->GetBoundGraph()->Nodes.Num() == RuleNodes);
    }

    // A slot in a group of its own: the node is the Blueprint's, the group is the skeleton's.
    const auto HasGroup = [Skeleton] { return Skeleton->GetSlotGroups().ContainsByPredicate([](const FAnimSlotGroup& Each) { return Each.GroupName == TEXT("McpUndoGroup"); }); };
    Edit(TEXT("add_slot_node"), TEXT(R"({"slotName": "McpUndoSlot", "groupName": "McpUndoGroup"})"));
    TestTrue(TEXT("the skeleton has the slot's group"), HasGroup());
    Undo(TEXT("add_slot_node"));
    TestFalse(TEXT("takes the group off the skeleton"), HasGroup());

    // A timeline's keys are in a curve, which the generated class owns.
    Ask(TEXT("manage_blueprint"), TEXT("edit_timeline"), *Actor,
        TEXT(R"({"timelineName": "Rise", "length": 2, "tracks": [{"name": "Up", "keys": [{"time": 0, "value": 0}, {"time": 2, "value": 1}]}]})"));
    TestEqual(TEXT("a timeline of two keys"), KeysOf(*Actor), 2);
    Ask(TEXT("manage_blueprint"), TEXT("edit_timeline"), *Actor,
        TEXT(R"({"timelineName": "Rise", "length": 4, "tracks": [{"name": "Up", "keys": [{"time": 0, "value": 0}, {"time": 1, "value": 5}, {"time": 4, "value": 1}]}]})"));
    TestEqual(TEXT("then of three"), KeysOf(*Actor), 3);
    Undo(TEXT("edit_timeline"));
    TestEqual(TEXT("gives the two keys back"), KeysOf(*Actor), 2);

    // A sense's settings are in an object the component's template owns.
    Ask(TEXT("manage_ai"), TEXT("add_ai_perception_component"), *Actor, TEXT("{}"));
    Ask(TEXT("manage_ai"), TEXT("configure_sight_config"), *Actor, TEXT(R"({"sightRadius": 1200})"));
    TestEqual(TEXT("a sight radius"), SightOf(*Actor), 1200.0f);
    Ask(TEXT("manage_ai"), TEXT("configure_sight_config"), *Actor, TEXT(R"({"sightRadius": 2400})"));
    TestEqual(TEXT("then a wider one"), SightOf(*Actor), 2400.0f);
    Undo(TEXT("configure_sight_config"));
    TestEqual(TEXT("gives the first radius back"), SightOf(*Actor), 1200.0f);
    return true;
}
#endif
