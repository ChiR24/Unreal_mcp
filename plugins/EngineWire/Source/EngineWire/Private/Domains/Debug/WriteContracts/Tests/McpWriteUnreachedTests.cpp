// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for @unreached# (McpWriteTouches.cpp UnreachedNodes): a Blueprint's own event nodes never count, a call
// no wire reaches counts once, and wiring it from an event takes it out.

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteUnreachedTest, "EngineWire.Debug.WriteContracts.Unreached",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteUnreachedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_McpUnreached")), BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Graph = Blueprint ? FBlueprintEditorUtils::FindEventGraph(Blueprint) : nullptr;
    if (!TestNotNull(TEXT("a Blueprint with an event graph"), Graph)) return false;
    TestEqual(TEXT("its own event nodes are where flow starts, not unreached"), McpWriteContracts::UnreachedNodes(*Blueprint), 0);

    UK2Node_CallFunction* Print = NewObject<UK2Node_CallFunction>(Graph);
    Print->SetFromFunction(UKismetSystemLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, PrintString)));
    Graph->AddNode(Print, false, false);
    Print->AllocateDefaultPins();
    TestEqual(TEXT("a call no wire reaches never runs"), McpWriteContracts::UnreachedNodes(*Blueprint), 1);

    UK2Node_Event* Event = nullptr;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (UK2Node_Event* Candidate = Cast<UK2Node_Event>(Node); Candidate && !Event) Event = Candidate;
    }
    UEdGraphPin* Then = Event ? Event->FindPin(UEdGraphSchema_K2::PN_Then) : nullptr;
    if (TestNotNull(TEXT("an event to wire it from"), Then))
    {
        Then->MakeLinkTo(Print->GetExecPin());
        TestEqual(TEXT("wired from an event, it runs"), McpWriteContracts::UnreachedNodes(*Blueprint), 0);
    }
    McpLetGoBlueprint(Blueprint);
    return true;
}
#endif
