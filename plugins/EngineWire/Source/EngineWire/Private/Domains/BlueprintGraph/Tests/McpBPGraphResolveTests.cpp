#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Character.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPGraphResolveTest, "EngineWire.BlueprintGraph.Resolve",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a graph call leaves for the tool to find: a function under the name it had before the engine changed it, the
// component a property belongs to, and the graph of a node when none is named.
bool FMcpBPGraphResolveTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBlueprintGraphHandlers;
    const auto NameOf = [](const TCHAR* Member, const TCHAR* Class)
    {
        UClass* Resolved = nullptr;
        const UFunction* Function = ResolveGraphCallFunction(nullptr, Member, Class, Resolved);
        return Function ? Function->GetName() : FString();
    };
    TestEqual(TEXT("an old float name is its current one"), NameOf(TEXT("Multiply_FloatFloat"), TEXT("KismetMathLibrary")), FString(TEXT("Multiply_DoubleDouble")));
    TestEqual(TEXT("with no class named too"), NameOf(TEXT("Greater_FloatFloat"), TEXT("")), FString(TEXT("Greater_DoubleDouble")));
    TestEqual(TEXT("a name the library still has stays"), NameOf(TEXT("MultiplyMultiply_FloatFloat"), TEXT("")), FString(TEXT("MultiplyMultiply_FloatFloat")));
    TestTrue(TEXT("a name nothing ever had is not found"), NameOf(TEXT("Multiply_NoSuchThing"), TEXT("KismetMathLibrary")).IsEmpty());

    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpBPResolve_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(ACharacter::StaticClass(), Package, TEXT("BP_Resolve"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    const UEdGraph* Construction = Blueprint && Blueprint->FunctionGraphs.Num() > 0 ? Blueprint->FunctionGraphs[0] : nullptr;
    if (TestTrue(TEXT("a Character Blueprint has a construction script with its entry"), Construction && Construction->Nodes.Num() > 0))
    {
        const FString Walk = DescribeMissingVariable(Blueprint, TEXT("MaxWalkSpeed"), FString());
        TestTrue(TEXT("a component's property names the component and the class"),
                 Walk.Contains(TEXT("component CharacterMovement has it")) && Walk.Contains(TEXT("memberClass 'CharacterMovementComponent'")));
        TestTrue(TEXT("one several components have lists them"),
                 DescribeMissingVariable(Blueprint, TEXT("RelativeLocation"), FString()).Contains(TEXT("memberClass 'SceneComponent'")));
        TestFalse(TEXT("a name no component has names none"),
                  DescribeMissingVariable(Blueprint, TEXT("NoSuchThing"), FString()).Contains(TEXT("Its component")));

        FActionContext Context;
        Context.Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
        Context.Payload = MakeShared<FJsonObject>();
        Context.Payload->SetStringField(TEXT("blueprintPath"), Package->GetName());
        const auto FindsIt = [&Context, Construction](const FString& Id)
        {
            Context.Payload->SetStringField(TEXT("nodeId"), Id);
            return PrepareBlueprintAndGraph(Context, true) && Context.TargetGraph == Construction;
        };
        const FString Guid = Construction->Nodes[0]->NodeGuid.ToString();
        TestTrue(TEXT("a construction script node is found with no graph named"), FindsIt(Guid));
        TestTrue(TEXT("by the start of its GUID too"), FindsIt(Guid.Left(8)));
        TestTrue(TEXT("and by the id read_graph_as_code prints"), FindsIt(TEXT("n") + Guid.Left(6)));
        TestFalse(TEXT("too short a start finds nothing"), FindsIt(Guid.Left(7)));
        const FString Name = Construction->Nodes[0]->GetName();
        TestFalse(TEXT("a name does not: every graph has nodes of the same names"), FindsIt(Name));
        TestTrue(TEXT("but the refusal can name the graphs that have one"), Context.FindNodesAnywhere(Name, true).Contains(Construction->Nodes[0]));
        Context.RequestId = TEXT("graph-resolve-test");
        const FString Refusal = McpCaptureResponse(Context.RequestId, [&Context, &Guid] { Context.SendNodeNotFound(Guid); }).Message;
        TestTrue(TEXT("it names the graph to pass"), Refusal.Contains(FString::Printf(TEXT("but in %s: pass"), *Construction->GetName())));
        Context.TargetGraph = const_cast<UEdGraph*>(Construction);
        TestFalse(TEXT("never the one it looked in"),
                  McpCaptureResponse(Context.RequestId, [&Context, &Guid] { Context.SendNodeNotFound(Guid); }).Message.Contains(TEXT("pass that graphName")));

        // A connection names its source node, and a call on several nodes lists them.
        Context.Payload = MakeShared<FJsonObject>();
        Context.Payload->SetStringField(TEXT("blueprintPath"), Package->GetName());
        Context.Payload->SetStringField(TEXT("sourceNode"), Guid);
        TestTrue(TEXT("a connection's source node says its graph"), PrepareBlueprintAndGraph(Context, true) && Context.TargetGraph == Construction);
        Context.Payload->RemoveField(TEXT("sourceNode"));
        Context.Payload->SetArrayField(TEXT("nodeIds"), {MakeShared<FJsonValueString>(Guid)});
        TestTrue(TEXT("and so does the first of several nodes"), PrepareBlueprintAndGraph(Context, true) && Context.TargetGraph == Construction);

        // A write takes an event's name for a graph's, as the read does.
        Context.Payload = MakeShared<FJsonObject>();
        Context.Payload->SetStringField(TEXT("blueprintPath"), Package->GetName());
        Context.Payload->SetStringField(TEXT("graphName"), TEXT("EventTick"));
        Context.SubAction = TEXT("write_graph_from_code");
        TestTrue(TEXT("an event's name is its graph to a write"), PrepareBlueprintAndGraph(Context, true) && Context.TargetGraph == Blueprint->UbergraphPages[0]);
        TestEqual(TEXT("which looks in that event alone"), GetJsonStringField(Context.Payload, TEXT("entry")), FString(TEXT("EventTick")));
        Context.Payload->SetStringField(TEXT("graphName"), TEXT("NobodysEvent"));
        TestEqual(TEXT("a name nobody has stays refused"), McpCaptureResponse(Context.RequestId, [&Context] { PrepareBlueprintAndGraph(Context, true); }).ErrorCode, FString(TEXT("GRAPH_NOT_FOUND")));
    }
    if (Blueprint)
    {
        McpLetGoBlueprint(Blueprint);
    }
    Package->MarkAsGarbage();
    return true;
}
#endif
