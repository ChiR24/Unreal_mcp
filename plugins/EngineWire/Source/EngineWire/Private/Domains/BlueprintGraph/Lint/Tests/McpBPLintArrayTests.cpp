// What the lint's interpreter knows of a list after its nodes ran: an Insert past the end adds nothing, Add Unique may add
// one. And an entry whose wire goes through more reroute nodes than it follows is left out, not read as a short chain.

#include "Domains/BlueprintGraph/Lint/Interp/McpBPLintInterp.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Knot.h"
#include "K2Node_VariableGet.h"
#include "Kismet/KismetArrayLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPLintArrayTest, "EngineWire.BlueprintGraph.Lint.ArrayLengths",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpBPLintArrayTest
{
UK2Node_CustomEvent* Event(UEdGraph* Graph, const TCHAR* Name)
{
    FGraphNodeCreator<UK2Node_CustomEvent> Creator(*Graph);
    UK2Node_CustomEvent* Node = Creator.CreateNode();
    Node->CustomFunctionName = Name;
    Creator.Finalize();
    return Node;
}

// A node of the list library on the Blueprint's Items, wired after Before.
UK2Node_CallFunction* OnItems(UEdGraph* Graph, UEdGraphNode* Before, const TCHAR* Function, const TCHAR* Index = nullptr)
{
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* Call = Creator.CreateNode();
    Call->SetFromFunction(UKismetArrayLibrary::StaticClass()->FindFunctionByName(Function));
    Creator.Finalize();
    FGraphNodeCreator<UK2Node_VariableGet> Getter(*Graph);
    UK2Node_VariableGet* Items = Getter.CreateNode();
    Items->VariableReference.SetSelfMember(TEXT("Items"));
    Getter.Finalize();
    Items->FindPinChecked(TEXT("Items"))->MakeLinkTo(Call->FindPinChecked(TEXT("TargetArray")));
    Before->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Call->GetExecPin());
    if (Index)
    {
        Call->FindPinChecked(TEXT("Index"))->DefaultValue = Index;
    }
    return Call;
}
} // namespace McpBPLintArrayTest

bool FMcpBPLintArrayTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBPLintArrayTest;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpLintArrays_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Lists"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Graph = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Graph))
    {
        McpLetGoBlueprint(Blueprint);
        Package->MarkAsGarbage();
        return false;
    }
    FEdGraphPinType Numbers;
    Numbers.PinCategory = UEdGraphSchema_K2::PC_Int;
    Numbers.ContainerType = EPinContainerType::Array;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Items"), Numbers);

    UK2Node_CallFunction* Clear = OnItems(Graph, Event(Graph, TEXT("Fill")), TEXT("Array_Clear"));
    UK2Node_CallFunction* Past = OnItems(Graph, Clear, TEXT("Array_Insert"), TEXT("5"));
    UK2Node_CallFunction* First = OnItems(Graph, Past, TEXT("Array_Insert"), TEXT("0"));
    UK2Node_CallFunction* Unique = OnItems(Graph, First, TEXT("Array_AddUnique"));
    UK2Node_CallFunction* Add = OnItems(Graph, Unique, TEXT("Array_Add"));
    UK2Node_CallFunction* Last = OnItems(Graph, Add, TEXT("Array_Shuffle"));

    // A second entry whose wire goes through seventy reroute nodes.
    UEdGraphPin* Wire = Event(Graph, TEXT("Far"))->FindPinChecked(UEdGraphSchema_K2::PN_Then);
    for (int32 Index = 0; Index < 70; ++Index)
    {
        FGraphNodeCreator<UK2Node_Knot> Creator(*Graph);
        UK2Node_Knot* Knot = Creator.CreateNode();
        Creator.Finalize();
        Wire->MakeLinkTo(Knot->GetInputPin());
        Wire = Knot->GetOutputPin();
    }
    FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
    UK2Node_CallFunction* AtTheEnd = Creator.CreateNode();
    AtTheEnd->SetFromFunction(AActor::StaticClass()->FindFunctionByName(TEXT("K2_DestroyActor")));
    Creator.Finalize();
    Wire->MakeLinkTo(AtTheEnd->GetExecPin());

    const McpBPLint::FAnalysis Analysis = McpBPLint::Interpret(Graph, McpBPLint::ReadMembers(Blueprint, {Graph}));
    const auto Items = [&Analysis](const UEdGraphNode* Node)
    {
        const McpBPLint::FRun* Run = Analysis.Runs.FindByPredicate([Node](const McpBPLint::FRun& Each) { return Each.Node == Node; });
        const McpBPLint::FRange* Length = Run ? Run->State.Lengths.Find(TEXT("Items")) : nullptr;
        return Length ? FString::Printf(TEXT("%g to %g"), Length->Lo, Length->Hi) : FString(Run ? TEXT("unknown") : TEXT("not run"));
    };
    TestEqual(TEXT("a cleared list is empty"), Items(Past), FString(TEXT("0 to 0")));
    TestEqual(TEXT("an Insert at 5 of an empty list may have added nothing"), Items(First), FString(TEXT("0 to 1")));
    TestEqual(TEXT("one at 0 always adds"), Items(Unique), FString(TEXT("1 to 2")));
    TestEqual(TEXT("Add Unique may add one"), Items(Add), FString(TEXT("1 to 3")));
    TestEqual(TEXT("Add adds one"), Items(Last), FString(TEXT("2 to 4")));
    TestEqual(TEXT("the entry with too long a wire is left out"), Analysis.Skipped, 1);
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
