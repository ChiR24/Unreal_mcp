// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for configure_anim_graph_node's lookups (McpAnimGraphNodeLookup.cpp): a Two Way Blend's Alpha lives in its
// BlendNode struct, not in a `Node` one; a blend node named by add_blend_node is found by that name after its comment
// changes; a name already taken leaves the engine's name; and a node known only by its comment is still found by it.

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

    UAnimGraphNode_TwoWayBlend* Legacy = AddTwoWayBlend(*AnimGraph);
    Legacy->NodeComment = TEXT("LegacyBlend");
    TestTrue(TEXT("a node named only by its comment is still found by it"), FindAnimGraphNode(AnimBP, TEXT("LegacyBlend"), Ambiguous) == Legacy);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
