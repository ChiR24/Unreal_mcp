#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "K2Node_AddPinInterface.h"
#include "K2Node_MakeArray.h"
#include "K2Node_SwitchString.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeRollbackTest, "EngineWire.BlueprintGraph.Code.Rollback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a refused write puts back on the nodes it kept. Building a write changes kept nodes before the refusal: a Switch on
// String gets a case (its PinNames), a Make Array an input (its count), a variable setter another object's target (its
// reference). The rollback takes each back, so a reconstruct (the next refresh or load) does not grow the case again; it
// used to take pins off event hubs alone, and the switch kept the case though the reply said nothing was written.
bool FMcpGraphCodeRollbackTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeRollback_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Rollback"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    FEdGraphPinType Int;
    Int.PinCategory = UEdGraphSchema_K2::PC_Int;
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Ammo"), Int);
    FGraphNodeCreator<UK2Node_SwitchString> SwitchCreator(*Events);
    UK2Node_SwitchString* Switch = SwitchCreator.CreateNode();
    Switch->PinNames.Add(TEXT("patrol"));
    SwitchCreator.Finalize();
    FGraphNodeCreator<UK2Node_MakeArray> ArrayCreator(*Events);
    UK2Node_MakeArray* Array = ArrayCreator.CreateNode();
    ArrayCreator.Finalize();
    FGraphNodeCreator<UK2Node_VariableSet> SetCreator(*Events);
    UK2Node_VariableSet* Set = SetCreator.CreateNode();
    Set->VariableReference.SetSelfMember(TEXT("Ammo"));
    SetCreator.Finalize();
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    // A package with unsaved work stays unsaved through a rollback: nothing of this test reaches the disk.
    Package->SetDirtyFlag(true);
    const int32 ArrayPins = Array->Pins.Num();
    const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Blueprint);
    TestTrue(TEXT("the setter sets the Blueprint's own Ammo"), Set->VariableReference.IsSelfContext());

    // As BuildForms changes the nodes a write keeps by their ids.
    Write::AddPin(Switch, TEXT("return"));
    if (IK2Node_AddPinInterface* Grows = Cast<IK2Node_AddPinInterface>(Array))
    {
        Grows->AddInputPin();
    }
    Set->VariableReference.SetExternalMember(Set->GetVarName(), Set->VariableReference.GetMemberParentClass(Set->GetBlueprintClassFromNode()));
    Set->ReconstructNode();
    TestTrue(TEXT("the write gave the switch a case"), Switch->FindPin(TEXT("return")) != nullptr);
    TestTrue(TEXT("and the Make Array an input"), Array->Pins.Num() > ArrayPins);
    TestFalse(TEXT("and the setter another object's target"), Set->VariableReference.IsSelfContext());

    TArray<TSharedPtr<FJsonValue>> Results;
    const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
    McpBlueprintBehaviour::UndoBatch(Blueprint, Before, TArray<TSharedPtr<FJsonValue>>(), Results, Report);
    TestTrue(TEXT("the rollback ran"), Report->HasField(TEXT("rolledBack")));
    Switch->ReconstructNode(); // as the next refresh or load makes it
    TestFalse(TEXT("the switch has no case return, even made anew"), Switch->PinNames.Contains(FName(TEXT("return"))) || Switch->FindPin(TEXT("return")));
    TestTrue(TEXT("and keeps its case patrol"), Switch->FindPin(TEXT("patrol")) != nullptr);
    TestEqual(TEXT("the Make Array has its inputs again"), Array->Pins.Num(), ArrayPins);
    UEdGraphPin* Target = Set->FindPin(UEdGraphSchema_K2::PN_Self);
    TestTrue(TEXT("the setter sets its own Blueprint's Ammo again, its target hidden"),
             Set->VariableReference.IsSelfContext() && (!Target || Target->bHidden));

    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
