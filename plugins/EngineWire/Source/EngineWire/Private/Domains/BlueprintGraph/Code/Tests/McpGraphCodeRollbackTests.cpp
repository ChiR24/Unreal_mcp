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
#include "K2Node_ExecutionSequence.h"
#include "K2Node_CustomEvent.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Domains/BlueprintGraph/McpBPGraphBatchSteps.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Tests/McpTestFixtures.h"
#include "Testing/McpIsolatedTest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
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
    if (!McpRequireIsolatedTest(*this)) return false;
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
    FGraphNodeCreator<UK2Node_ExecutionSequence> FlowCreator(*Events);
    UK2Node_ExecutionSequence* Flow = FlowCreator.CreateNode();
    FlowCreator.Finalize();
    FGraphNodeCreator<UK2Node_CustomEvent> EventCreator(*Events);
    UK2Node_CustomEvent* Manual = EventCreator.CreateNode();
    Manual->CustomFunctionName = TEXT("KeepMe");
    EventCreator.Finalize();
    const FGuid OriginalId = Manual->NodeGuid;
    const int32 FlowPins = Flow->Pins.Num();
    McpBlueprintGraphHandlers::FActionContext Link;
    Link.Subsystem = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    Link.Blueprint = Blueprint;
    Link.TargetGraph = Events;
    Link.SubAction = TEXT("connect_pins");
    Link.RequestId = FGuid::NewGuid().ToString();
    Link.Payload = McpTestFields({{TEXT("fromNodeId"), Flow->NodeGuid.ToString()}, {TEXT("fromPinName"), TEXT("then_3")},
                                  {TEXT("toNodeId"), OriginalId.ToString()}, {TEXT("toPinName"), TEXT("NoSuchPin")}});
    const auto Refused = McpCaptureResponse(Link.RequestId, [&] { McpBlueprintGraphHandlers::HandlePinMutationAction(Link); }, false);
    TestEqual(TEXT("existing target lacks requested pin"), Refused.ErrorCode, FString(TEXT("PIN_NOT_FOUND")));
    TestEqual(TEXT("refusal removed all added sequence pins"), Flow->Pins.Num(), FlowPins);
    using namespace McpBlueprintGraphHandlers::GraphBatch;
    Link.Payload = McpTestFields({{TEXT("blueprintPath"), Blueprint->GetPathName()}, {TEXT("graphName"), Events->GetName()}});
    auto Reuse = McpTestFields({{TEXT("edit"), TEXT("create_node")}, {TEXT("nodeType"), TEXT("CustomEvent")}, {TEXT("eventName"), TEXT("KeepMe")}});
    Reuse->SetObjectField(TEXT("properties"), McpTestFields({{TEXT("MissingPropertyOnPurpose"), TEXT("bad")}}));
    FBatchState Batch;
    TArray<TSharedPtr<FJsonValue>> Steps{MakeShared<FJsonValueObject>(Reuse)};
    Batch.Steps = &Steps;
    FString Code;
    {
        FMcpDeferAssetSaves Defer;
        const FString Why = RunBatchStep(Link, Batch, Steps[0], 0, MakeShared<FJsonObject>(), MakeShared<FJsonObject>(), Code);
        TestTrue(TEXT("failure reached the reused event's property"), Why.Contains(TEXT("MissingPropertyOnPurpose")));
    }
    TestTrue(TEXT("before outer rollback, the existing event survives"), FBlueprintEditorUtils::GetNodeByGUID(Blueprint, OriginalId) == Manual);
    const int32 ArrayPins = Array->Pins.Num();
    const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Blueprint);
    TestTrue(TEXT("the setter sets the Blueprint's own Ammo"), Set->VariableReference.IsSelfContext());

    // As BuildForms changes the nodes a write keeps by their ids.
    McpBlueprintBehaviour::Detail::KeepDefaults(Blueprint, TEXT("Ammo"), Before);
    FString DefaultError;
    TestTrue(TEXT("default edited"), McpBlueprintHandlers::McpWriteVariableDefault(Blueprint, TEXT("Ammo"), MakeShared<FJsonValueNumber>(19), DefaultError));
    FBlueprintEditorUtils::RemoveNode(Blueprint, Manual, true);
    TestNull(TEXT("the event was removed"), FBlueprintEditorUtils::GetNodeByGUID(Blueprint, OriginalId));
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
    TestTrue(TEXT("the rollback completed"), Report->GetBoolField(TEXT("rolledBack")));
    UObject* Defaults = Blueprint->GeneratedClass->GetDefaultObject();
    FIntProperty* Ammo = FindFProperty<FIntProperty>(Defaults->GetClass(), TEXT("Ammo"));
    TestTrue(TEXT("prior default after recompilation"), Ammo && Ammo->GetPropertyValue_InContainer(Defaults) == 0);
    UK2Node_CustomEvent* Back = Cast<UK2Node_CustomEvent>(FBlueprintEditorUtils::GetNodeByGUID(Blueprint, OriginalId));
    TestTrue(TEXT("removed event and its original name restored"), Back && Back->CustomFunctionName == TEXT("KeepMe"));
    TestTrue(TEXT("and saved with the Blueprint again"), Back && !Back->HasAnyFlags(RF_Transient));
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

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveBlueprintFollowers, "EngineWire.Preservation.BlueprintFollowers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveBlueprintFollowers::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!TestNotNull(TEXT("isolated editor world"), World)) return false;
    UPackage* Package = CreatePackage(*(TEXT("/Temp/Restore_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Before"), BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("fixture Blueprint"), BP)) { Package->MarkAsGarbage(); return false; }
    ON_SCOPE_EXIT { McpLetGoBlueprint(BP); Package->SetDirtyFlag(false); Package->MarkAsGarbage(); };
    FEdGraphPinType Int;
    Int.PinCategory = UEdGraphSchema_K2::PC_Int;
    FBlueprintEditorUtils::AddMemberVariable(BP, TEXT("Rounds"), Int);
    UEdGraph* Fn = FBlueprintEditorUtils::CreateNewGraph(BP, TEXT("KeepFunction"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(BP, Fn, true, nullptr);
    McpSafeCompileBlueprint(BP);
    if (!TestTrue(TEXT("function entry"), BP->GeneratedClass && Fn && !Fn->Nodes.IsEmpty())) return false;
    const FGuid Entry = Fn->Nodes[0]->NodeGuid;
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    AActor* Follower = World->SpawnActor<AActor>(BP->GeneratedClass, FTransform::Identity, Params);
    if (!TestNotNull(TEXT("placed follower"), Follower)) return false;
    const FString Instance = Follower->GetPathName();
    ON_SCOPE_EXIT { if (AActor* Remaining = FindObject<AActor>(nullptr, *Instance)) World->DestroyActor(Remaining); };
    const auto Rounds = [&]() {
        const AActor* Current = FindObject<AActor>(nullptr, *Instance);
        const FIntProperty* Property = IsValid(Current) ? FindFProperty<FIntProperty>(Current->GetClass(), TEXT("Rounds")) : nullptr;
        return Property ? Property->GetPropertyValue_InContainer(Current) : -1;
    };
    using namespace McpBlueprintBehaviour;
    const FSnapshot Before = TakeSnapshot(BP);
    Detail::KeepDefaults(BP, TEXT("Rounds"), Before);
    FString Why;
    TestTrue(TEXT("redefault"), McpBlueprintHandlers::McpWriteVariableDefault(BP, TEXT("Rounds"), MakeShared<FJsonValueNumber>(7), Why));
    TestEqual(TEXT("follower got edit"), Rounds(), 7);
    FBlueprintEditorUtils::RemoveGraph(BP, Fn, EGraphRemoveFlags::MarkTransient);
    TestNull(TEXT("entry removed"), FBlueprintEditorUtils::GetNodeByGUID(BP, Entry));
    TestTrue(TEXT("recovered without writing"), RestoreSnapshot(BP, Before, false));
    TestEqual(TEXT("reinstanced follower restored"), Rounds(), 0);
    UEdGraphNode* Back = FBlueprintEditorUtils::GetNodeByGUID(BP, Entry);
    TestTrue(TEXT("compiled original function with original entry"), Back && Back->GetGraph()->GetFName() == TEXT("KeepFunction") &&
        BP->GeneratedClass && BP->GeneratedClass->FindFunctionByName(TEXT("KeepFunction")));
    TestTrue(TEXT("saved and undone with its Blueprint again"), Back && !Back->HasAnyFlags(RF_Transient) && Back->HasAnyFlags(RF_Transactional));
    return true;
}
#endif
