#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/AnyOf.h"
#include "BlueprintActionDatabase.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_MathExpression.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

namespace McpGraphCodeLooseNames
{
UK2Node_Event* BeginPlayOf(const UEdGraph* Graph)
{
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
        if (Event && Event->GetFunctionName() == FName(TEXT("ReceiveBeginPlay")))
        {
            return Event;
        }
    }
    return nullptr;
}
} // namespace McpGraphCodeLooseNames

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeLooseNamesTest, "EngineWire.BlueprintGraph.Code.LooseNames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What code names loosely and can only mean one thing is taken for it: a node whose category was guessed, a target written
// first with trailing defaults left out, a formula's input the Blueprint has a variable of, an event spelt another way. What it could
// mean twice stays refused.
bool FMcpGraphCodeLooseNamesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeLooseNames;
    using namespace McpGraphCode;
    using McpGraphCodeTestKit::WriteInto;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeLoose_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Loose"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    FEdGraphPinType Real;
    Real.PinCategory = UEdGraphSchema_K2::PC_Real;
    Real.PinSubCategory = UEdGraphSchema_K2::PC_Double;
    FEdGraphPinType Object;
    Object.PinCategory = UEdGraphSchema_K2::PC_Object;
    Object.PinSubCategoryObject = AActor::StaticClass();
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("K"), Real);
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Rider"), Object);
    Object.PinSubCategoryObject = APlayerController::StaticClass();
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Seat"), Object);
    FEdGraphPinType Switch;
    Switch.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("bEngineOn"), Switch);
    McpSafeCompileBlueprint(Blueprint);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);

    // The custom event has a library node's name: it is an event all the same.
    TArray<FString> Taken;
    const FString Written = WriteInto(Blueprint, Events,
        TEXT("(event EventBeginPlay\n  (Variables|Numbers|SetK (Math|Interpolation|Lerp 0.0 1.0 0.5)))\n"
             "(event Custom|SetActorLocation\n"
             "  (Transformation|SetActorLocation (Math|Vector|MakeVector 1.0 2.0 3.0))\n"
             "  (Transformation|SetActorLocation (Variables|Default|GetRider) (Math|Vector|MakeVector 4.0 5.0 6.0))\n"
             "  (Variables|Default|SetK (|K*B*2.0 (Math|Float|Lerp 0.0 1.0 0.25) 3.0))\n"
             "  (Variables|Default|SetK (|K*B*2.0 3.0)))"), Taken);
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestEqual(TEXT("all of it is written"), Written, FString());
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);
    TestTrue(FString::Printf(TEXT("the first form's row names both guesses (%s)"), Taken.Num() > 0 ? *Taken[0] : TEXT("no row")),
             Taken.Num() == 2 && Taken[0].Contains(TEXT("Math|Interpolation|Lerp is Math|Float|Lerp"))
                 && Taken[0].Contains(TEXT("Variables|Numbers|SetK is Variables|Default|SetK")));
    TestTrue(TEXT("the second's names none"), Taken.Num() == 2 && Taken[1].IsEmpty());

    int32 OnSelf = 0, OnRider = 0, Lerps = 0;
    TArray<int32> Inputs;
    for (UEdGraphNode* Node : Events->Nodes)
    {
        const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
        const FName Function = Call ? Call->FunctionReference.GetMemberName() : NAME_None;
        const UEdGraphPin* Target = Call ? Call->FindPin(UEdGraphSchema_K2::PN_Self) : nullptr;
        const UEdGraphPin* Where = Call ? Call->FindPin(TEXT("NewLocation")) : nullptr;
        if (Function == FName(TEXT("K2_SetActorLocation")) && Target && Where && Where->LinkedTo.Num() == 1)
        {
            (Target->LinkedTo.Num() == 0 ? OnSelf : OnRider) += 1;
        }
        Lerps += Function == FName(TEXT("Lerp")) ? 1 : 0;
        if (Node->IsA<UK2Node_MathExpression>())
        {
            const TArray<UEdGraphPin*> In = Write::DataPins(Node, true);
            Inputs.Add(In.Num());
            TestTrue(TEXT("a formula's first argument is wired, or its only one set"),
                     In.Num() == 2 ? In[0]->LinkedTo.Num() == 1 && In[1]->DefaultValue.StartsWith(TEXT("3")) : In.Num() == 1 && In[0]->DefaultValue.StartsWith(TEXT("3")));
        }
    }
    Inputs.Sort();
    TestTrue(TEXT("a custom event with a library node's name is made"), Algo::AnyOf(Events->Nodes, [](const UEdGraphNode* Node)
    {
        const UK2Node_CustomEvent* Event = Cast<UK2Node_CustomEvent>(Node);
        return Event && Event->CustomFunctionName == FName(TEXT("SetActorLocation"));
    }));
    TestEqual(TEXT("without a target the call is on self"), OnSelf, 1);
    TestEqual(TEXT("a target written first is the target, the trailing defaults left out"), OnRider, 1);
    TestEqual(TEXT("the guessed Lerp and the one named right are both made"), Lerps, 2);
    TestTrue(TEXT("two arguments: K is an input; one: K is read from the variable"), Inputs == TArray<int32>({1, 2}));

    // A member and a title told another way than the menu does.
    const FString Told = WriteInto(Blueprint, Events,
        TEXT("(event Custom|Told\n"
             "  (Class|PlayerController|SetbShowMouseCursor true (Variables|Default|GetSeat))\n"
             "  (Variables|PlayerController|SetShowMouseCursor false (Variables|Default|GetSeat))\n"
             "  (Class|PlayerController|SetViewTargetwithBlend (Variables|Default|GetSeat) (Variables|Default|GetRider))\n"
             "  (Variables|Default|SetK (Math|Float|Power(Float) 2.0 (Math|Float|Clamp 5.0 0.0 1.0)))\n"
             "  (Variables|Default|SetK (|(10*Exp(-1.9*K)*Sin(K)+fmax(K,ln(2.0))))))"), Taken);
    TestEqual(TEXT("a member and a title told another way are written"), Told, FString());
    for (const TCHAR* Is : {TEXT("Class|PlayerController|SetbShowMouseCursor is Class|PlayerController|SetShowMouseCursor"),
                            TEXT("Variables|PlayerController|SetShowMouseCursor is Class|PlayerController|SetShowMouseCursor"),
                            TEXT("Class|PlayerController|SetViewTargetwithBlend is Game|Player|SetViewTargetwithBlend"),
                            TEXT("Math|Float|Power(Float) is Math|Float|Power"), TEXT("Math|Float|Clamp is Math|Float|Clamp(Float)")})
    {
        TestTrue(FString::Printf(TEXT("the reply says %s (%s)"), Is, Taken.Num() > 0 ? *Taken[0] : TEXT("no row")), Taken.Num() == 1 && Taken[0].Contains(Is));
    }
    const bool bTold = McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compile (%s)"), *CompileError), bTold);

    // A variable by its bare name, and the Blueprint's own event with no category, or by its name alone, as its setter.
    const FString Bare = WriteInto(Blueprint, Events, TEXT("(event Custom|Bare\n  (if bEngineOn (Variables|Default|SetK (Math|Float|Clamp K 0.0 1.0)))\n  (|Told)\n  (SetK 2.0)\n  (Told))"), Taken);
    TestEqual(TEXT("a variable is read by its bare name"), Bare, FString());
    for (const TCHAR* Is : {TEXT("bEngineOn is Variables|Default|Get"), TEXT("K is Variables|Default|GetK"), TEXT("|Told is CallFunction|Told"), TEXT("SetK is Variables|Default|SetK")})
    {
        TestTrue(FString::Printf(TEXT("the reply says %s (%s)"), Is, Taken.Num() > 0 ? *Taken[0] : TEXT("no row")), Taken.Num() == 1 && Taken[0].Contains(Is));
    }
    const bool bBare = McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and it compiles (%s)"), *CompileError), bBare);
    const TCHAR* const Types[][2] = {{TEXT("Float[]"), TEXT("Array<Float>")}, {TEXT("TArray<Actor>"), TEXT("Array<Actor>")}, {TEXT("TMap<Name,int>"), TEXT("Map<Name,int>")}};
    for (const auto& Type : Types)
    {
        const McpBlueprintUtils::FTypeResolutionResult As = McpBlueprintUtils::ResolvePinType(Type[0]);
        TestTrue(FString::Printf(TEXT("%s is %s (%s)"), Type[0], Type[1], *As.OutError), As.bSuccess && As.PinType == McpBlueprintUtils::ResolvePinType(Type[1]).PinType);
    }
    TestFalse(TEXT("but no list of lists"), McpBlueprintUtils::ResolvePinType(TEXT("Float[][]")).bSuccess);

    const auto Refused = [&](const TCHAR* What, const TCHAR* Code, const TCHAR* Says)
    {
        const FString Said = WriteInto(Blueprint, Events, Code, Taken);
        TestTrue(FString::Printf(TEXT("%s: %s"), What, *Said), Said.Contains(Says));
    };
    const UK2Node_Event* Begin = BeginPlayOf(Events);
    const UEdGraphPin* Then = Begin ? Begin->FindPin(UEdGraphSchema_K2::PN_Then) : nullptr;
    TestEqual(TEXT("an event spelt another way is the graph's own"), WriteInto(Blueprint, Events, TEXT("(event Event_BeginPlay\n  (Development|PrintString \"new\"))"), Taken), FString());
    const UK2Node_CallFunction* const Runs = Then && Then->LinkedTo.Num() == 1 ? Cast<UK2Node_CallFunction>(Then->LinkedTo[0]->GetOwningNode()) : nullptr;
    TestTrue(TEXT("and runs what was written, no old body loose beside it"), BeginPlayOf(Events) == Begin && Runs && Runs->FunctionReference.GetMemberName() == TEXT("PrintString"));
    Refused(TEXT("a title several nodes have is not guessed"), TEXT("(event Custom|Several\n  (Development|PrintString (Utilities|String|Length \"abc\")))"),
            TEXT("it offers"));
    Refused(TEXT("a title no node has points at the finder, in words"), TEXT("(event Custom|Root\n  (Variables|Default|SetK (Math|Float|SquareRoot 4.0)))"),
            TEXT("words \"Square Root\""));
    Refused(TEXT("a call without its target says what it acts on"), TEXT("(event Custom|NoTarget\n  (Class|PlayerController|SetViewTargetwithBlend \"Seat\"))"),
            TEXT("acts on a PlayerController"));
    Refused(TEXT("a formula says what it cannot call"), TEXT("(event Custom|Formula\n  (Variables|Default|SetK (|frac(K))))"), TEXT("try Fraction"));

    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
