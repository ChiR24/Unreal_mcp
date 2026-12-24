// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for configure_anim_graph_node's lookups (McpAnimGraphNodeLookup.cpp): a Two Way Blend's Alpha lives in its
// BlendNode struct, not in a `Node` one; a blend node named by add_blend_node is found by that name after its comment
// changes, and by that name trimmed and sanitized as the node was; a name already taken or past the FName length leaves
// the engine's name; a nodeId wins over a name made from it; and a node known only by its comment is still found by it.

#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimInstance.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnimGraphNodeLookupTest, "EngineWire.Animation.GraphNodeLookup",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
UAnimGraphNode_TwoWayBlend* AddTwoWayBlend(UEdGraph& Graph)
{
    FGraphNodeCreator<UAnimGraphNode_TwoWayBlend> Creator(Graph);
    UAnimGraphNode_TwoWayBlend* Node = Creator.CreateNode();
    Creator.Finalize();
    return Node;
}
} // namespace

bool FMcpAnimGraphNodeLookupTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpAnimationAuthoring;
    UAnimBlueprint* AnimBP = Cast<UAnimBlueprint>(FKismetEditorUtilities::CreateBlueprint(UAnimInstance::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), UAnimBlueprint::StaticClass(), TEXT("ABP_McpNodeLookup")), BPTYPE_Normal,
        UAnimBlueprint::StaticClass(), UAnimBlueprintGeneratedClass::StaticClass()));
    UEdGraph* AnimGraph = AnimBP ? GetAnimGraphFromBlueprint(AnimBP) : nullptr;
    if (!TestNotNull(TEXT("an Animation Blueprint with an AnimGraph"), AnimGraph))
    {
        return false;
    }

    UAnimGraphNode_TwoWayBlend* Blend = AddTwoWayBlend(*AnimGraph);
    TestEqual(TEXT("a free name becomes the node's object name, under the engine's prefix"), NameAnimGraphNode(*Blend, TEXT("Blend0_0")),
              FString(TEXT("AnimGraphNode_Blend0_0")));

    void* Container = nullptr;
    FString Missing;
    const FProperty* Alpha = ResolveAnimNodeProperty(Blend, TEXT("Alpha"), Container, Missing);
    TestNotNull(TEXT("Alpha resolves on a Two Way Blend"), Alpha);
    TestTrue(TEXT("and lives in its BlendNode struct"), Container == static_cast<void*>(&Blend->BlendNode));
    TestNotNull(TEXT("the struct is reachable by its own name too"), ResolveAnimNodeProperty(Blend, TEXT("BlendNode.Alpha"), Container, Missing));

    TArray<UEdGraphNode*> Ambiguous;
    Blend->NodeComment = TEXT("Renamed by set_value");
    TestTrue(TEXT("found by the name it was made with after its comment changed"), FindAnimGraphNode(AnimBP, TEXT("Blend0_0"), Ambiguous) == Blend);
    TestTrue(TEXT("found by its object name"), FindAnimGraphNode(AnimBP, Blend->GetName(), Ambiguous) == Blend);
    TestTrue(TEXT("found by its nodeId"), FindAnimGraphNode(AnimBP, Blend->NodeGuid.ToString(), Ambiguous) == Blend);

    UAnimGraphNode_TwoWayBlend* Second = AddTwoWayBlend(*AnimGraph);
    const FString EngineName = Second->GetName();
    TestEqual(TEXT("a taken name leaves the engine's name"), NameAnimGraphNode(*Second, TEXT("Blend0_0")), EngineName);
    TestEqual(TEXT("characters an object name cannot hold become '_'"), NameAnimGraphNode(*Second, TEXT("Upper Body.Blend")),
              FString(TEXT("AnimGraphNode_Upper_Body_Blend")));
    TestTrue(TEXT("found by the name it was made with, normalized as it was"), FindAnimGraphNode(AnimBP, TEXT("Upper Body.Blend"), Ambiguous) == Second);
    TestTrue(TEXT("found by a padded name"), FindAnimGraphNode(AnimBP, TEXT(" Blend0_0 "), Ambiguous) == Blend);
    UAnimGraphNode_TwoWayBlend* Long = AddTwoWayBlend(*AnimGraph);
    const FString LongEngineName = Long->GetName();
    TestEqual(TEXT("a name past the FName length leaves the engine's name"), NameAnimGraphNode(*Long, FString::ChrN(NAME_SIZE - 14 /* AnimGraphNode_ */, TEXT('a'))),
              LongEngineName);

    UAnimGraphNode_TwoWayBlend* Legacy = AddTwoWayBlend(*AnimGraph);
    Legacy->NodeComment = TEXT("LegacyBlend");
    TestTrue(TEXT("a node named only by its comment is still found by it"), FindAnimGraphNode(AnimBP, TEXT("LegacyBlend"), Ambiguous) == Legacy);
    UAnimGraphNode_TwoWayBlend* Alias = AddTwoWayBlend(*AnimGraph);
    NameAnimGraphNode(*Alias, Legacy->NodeGuid.ToString());
    TestTrue(TEXT("a nodeId finds its node before a node named after it"), FindAnimGraphNode(AnimBP, Legacy->NodeGuid.ToString(), Ambiguous) == Legacy);

    // Two state machines each hold an entry node of the same object name: the name picks neither, a nodeId its own.
    FString Error, Code;
    UAnimGraphNode_StateMachine* Machines[] = {CreateStateMachineNode(*AnimGraph, TEXT("Legs"), 0, 0, Error, Code), CreateStateMachineNode(*AnimGraph, TEXT("Arms"), 0, 300, Error, Code)};
    TArray<UEdGraphNode*> Entries;
    for (UAnimGraphNode_StateMachine* Machine : Machines)
    {
        if (Machine && Machine->EditorStateMachineGraph && Machine->EditorStateMachineGraph->Nodes.Num() > 0)
        {
            Entries.Add(Machine->EditorStateMachineGraph->Nodes[0]);
        }
    }
    if (TestTrue(TEXT("two state machines, their entries named alike"), Entries.Num() == 2 && Entries[0]->GetName() == Entries[1]->GetName()))
    {
        Ambiguous.Reset();
        TestNull(TEXT("a name two nodes have names neither"), FindAnimGraphNode(AnimBP, Entries[0]->GetName(), Ambiguous));
        TestEqual(TEXT("and both are listed"), Ambiguous.Num(), 2);
        TestTrue(TEXT("a nodeId picks one"), FindAnimGraphNode(AnimBP, Entries[1]->NodeGuid.ToString(), Ambiguous) == Entries[1]);
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
