#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "BlueprintActionDatabase.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Select.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeMeantNamesTest, "EngineWire.BlueprintGraph.Code.MeantNames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Code written from memory for a new Blueprint is nearly right. What the object of a call has is found whatever the code files it
// under, a setter takes its target first as every call does, a bare enum word is a value inside a (select ...) as well, and an event
// told without its category is the one the graph has.
bool FMcpGraphCodeMeantNamesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpGraphCodeTestKit::WriteInto;
    const auto Make = [](const TCHAR* Name) -> UBlueprint*
    {
        UPackage* const Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeMeant_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        return FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    };
    UBlueprint* const Blueprint = Make(TEXT("BP_Meant"));
    UBlueprint* const Other = Make(TEXT("BP_Other_Car"));
    UEdGraph* const Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestTrue(TEXT("two Actor Blueprints, one with an event graph"), Events && Other))
    {
        return false;
    }
    FEdGraphPinType Real, Switch, Object;
    Real.PinCategory = UEdGraphSchema_K2::PC_Real;
    Real.PinSubCategory = UEdGraphSchema_K2::PC_Double;
    Switch.PinCategory = UEdGraphSchema_K2::PC_Boolean;
    Object.PinCategory = UEdGraphSchema_K2::PC_Object;
    FBlueprintEditorUtils::AddMemberVariable(Other, TEXT("Fuel"), Real);
    McpSafeCompileBlueprint(Other);
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("K"), Real);
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("bLit"), Switch);
    Object.PinSubCategoryObject = APlayerController::StaticClass();
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Seat"), Object);
    Object.PinSubCategoryObject = Other->GeneratedClass;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Car"), Object);
    McpSafeCompileBlueprint(Blueprint);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Other);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);

    TArray<FString> Taken;
    const FString Written = WriteInto(Blueprint, Events,
        TEXT("(event Custom|Meant\n"
             "  (Class|PlayerController|SetActorHiddenInGame (Variables|Default|GetSeat) true)\n"
             "  (Class|PlayerController|SetViewTargetwithBlend (Variables|Default|GetSeat) (Variables|Vehicle|GetPlayerCameraManager (Variables|Default|GetSeat)))\n"
             "  (Class|PlayerController|SetShowMouseCursor (Variables|Default|GetSeat) true)\n"
             "  (Variables|Default|SetK (Class|BP_Other_Car|GetFuel (Variables|Default|GetCar)))\n"
             "  (Variables|Default|SetLit (Utilities|IsValid (LocalPlayerSubsystems|GetEnhancedInputLocalPlayerSubsystem (Variables|Default|GetSeat))))\n"
             "  (Actor|Tick|SetTickGroup (select bLit TG_PrePhysics TG_PostPhysics)))"), Taken);
    TestEqual(TEXT("all of it is written"), Written, FString());
    for (const TCHAR* Is : {TEXT("Class|PlayerController|SetActorHiddenInGame is Rendering|SetActorHiddenInGame"), TEXT("Class|BP_Other_Car|GetFuel is Class|BPOtherCar|GetFuel"),
                            TEXT("Variables|Vehicle|GetPlayerCameraManager is Class|PlayerController|GetPlayerCameraManager")})
    {
        TestTrue(FString::Printf(TEXT("the reply says %s (%s)"), Is, Taken.Num() > 0 ? *Taken[0] : TEXT("no row")), Taken.Num() == 1 && Taken[0].Contains(Is));
    }
    FString CompileError;
    const bool bCompiled = McpSafeCompileBlueprint(Blueprint, &CompileError);
    TestTrue(FString::Printf(TEXT("and compiles (%s)"), *CompileError), bCompiled);
    for (const UEdGraphNode* Node : Events->Nodes)
    {
        const UK2Node_VariableSet* const Set = Cast<UK2Node_VariableSet>(Node);
        if (Set && Set->GetVarName() == TEXT("bShowMouseCursor"))
        {
            const UEdGraphPin* const Target = Set->FindPin(UEdGraphSchema_K2::PN_Self);
            const UEdGraphPin* const Shown = Set->FindPin(TEXT("bShowMouseCursor"));
            TestTrue(TEXT("the setter's target is the seat, its value true"), Target && Target->LinkedTo.Num() == 1 && Shown && Shown->DefaultValue == TEXT("true"));
        }
        if (const UK2Node_Select* const Choice = Cast<UK2Node_Select>(Node))
        {
            TArray<UEdGraphPin*> Options;
            Choice->GetOptionPins(Options);
            TestTrue(TEXT("both words are values of the enum"), Options.Num() == 2 && Options[0]->DefaultValue == TEXT("TG_PostPhysics") && Options[1]->DefaultValue == TEXT("TG_PrePhysics"));
        }
    }

    const auto Named = [](const UEdGraphNode* Node) { const UK2Node_CustomEvent* Event = Cast<UK2Node_CustomEvent>(Node); return Event && Event->CustomFunctionName == TEXT("Meant"); };
    TestEqual(TEXT("an event told without its category is written"), WriteInto(Blueprint, Events, TEXT("(event Meant\n  (Development|PrintString \"again\"))"), Taken), FString());
    TestEqual(TEXT("into the one there is"), static_cast<int32>(Algo::CountIf(Events->Nodes, Named)), 1);
    const FString Unknown = WriteInto(Blueprint, Events, TEXT("(event Custom|Words\n  (Development|PrintString (select bLit Hello World)))"), Taken);
    TestTrue(FString::Printf(TEXT("a word no enum has is told (%s)"), *Unknown), Unknown.Contains(TEXT("Undefined variable \"Hello\".")));
    TestEqual(TEXT("an output is found by its words, whatever stands between them"), WriteInto(Blueprint, Events,
        TEXT("(event Custom|Cast\n  (Utilities|Casting|CastToBP_Other_Car (Variables|Default|GetCar)\n    (:then (Class|BPOtherCar|SetFuel _as_bp_other_car 5.0))))"), Taken), FString());
    TestTrue(FString::Printf(TEXT("and the reply names it (%s)"), Taken.Num() > 0 ? *Taken[0] : TEXT("no row")), Taken.Num() == 1 && Taken[0].Contains(TEXT("_as_bp_other_car is _asbp_other_car")));

    for (UBlueprint* Each : {Blueprint, Other})
    {
        UPackage* const Package = Each->GetOutermost();
        McpLetGoBlueprint(Each);
        Package->SetDirtyFlag(false);
        Package->MarkAsGarbage();
    }
    return true;
}
#endif
