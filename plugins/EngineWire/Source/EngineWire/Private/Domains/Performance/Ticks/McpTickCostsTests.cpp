// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Ticks/McpTickCosts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTickCostsTest, "EngineWire.Performance.TickCosts",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Blueprint's Event Tick is timed while a probe lives, and runs through its own function again after.
bool FMcpTickCostsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpTickCosts_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_McpTicks"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Graph = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Graph))
    {
        return false;
    }
    FGraphNodeCreator<UK2Node_Event> EventMaker(*Graph);
    UK2Node_Event* Tick = EventMaker.CreateNode();
    Tick->EventReference.SetExternalMember(TEXT("ReceiveTick"), AActor::StaticClass());
    Tick->bOverrideFunction = true;
    EventMaker.Finalize();
    FGraphNodeCreator<UK2Node_CallFunction> CallMaker(*Graph);
    UK2Node_CallFunction* Call = CallMaker.CreateNode();
    Call->SetFromFunction(AActor::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(AActor, SetActorTickInterval)));
    CallMaker.Finalize();
    Graph->GetSchema()->TryCreateConnection(Tick->FindPinChecked(UEdGraphSchema_K2::PN_Then), Call->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);

    UFunction* Event = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->FindFunctionByName(TEXT("ReceiveTick"), EIncludeSuperFlag::ExcludeSuper) : nullptr;
    if (TestNotNull(TEXT("with an Event Tick"), Event))
    {
        const FNativeFuncPtr Own = Event->GetNativeFunc();
        const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
        const TSharedRef<FJsonObject> Beside = MakeShared<FJsonObject>();
        const TSharedRef<FJsonObject> Others = MakeShared<FJsonObject>(), Mine = MakeShared<FJsonObject>();
        {
            const FMcpTickCosts Costs;
            const FMcpTickCosts Second; // two benchmarks at once: the first one times, the second leaves the functions alone
            TestFalse(TEXT("runs through the timing"), Event->GetNativeFunc() == Own);
            float Delta = 0.016f;
            for (int32 Frame = 0; Frame < 500; ++Frame)
            {
                Blueprint->GeneratedClass->GetDefaultObject()->ProcessEvent(Event, &Delta); // the one actor whose events run without a world
            }
            Costs.DescribeInto(Result, nullptr, 1);
            Second.DescribeInto(Beside, nullptr, 1);
            FMcpCapabilityPrincipal Held;
            Held.Identity = TEXT("test:tick-costs");
            Held.AllowedPathPrefixes = {TEXT("/Game/McpTickCostsOfAnotherTeam")};
            const McpCapabilityPrincipal::FActiveRequestScope Scope(&Held);
            Costs.DescribeInto(Others, nullptr, 1);
            Held.AllowedPathPrefixes = {Package->GetName()};
            Costs.DescribeInto(Mine, nullptr, 1);
        }
        TestTrue(TEXT("and through its own function again after"), Event->GetNativeFunc() == Own);
        TestTrue(TEXT("the second says why it has no costs"), Beside->HasField(TEXT("warnings")) && !Beside->HasField(TEXT("tickCosts")));
        TestTrue(TEXT("a caller held to other paths is told neither its name nor that it is there"), Others->GetArrayField(TEXT("tickCosts")).IsEmpty()
            && Others->GetNumberField(TEXT("tickingClasses")) == 0.0 && Others->GetNumberField(TEXT("blueprintTickMs")) == 0.0);
        TestEqual(TEXT("one held to its folder is told of it alone"), Mine->GetArrayField(TEXT("tickCosts")).Num(), 1);
        const FString Class = Blueprint->GeneratedClass->GetName();
        const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
        const TSharedPtr<FJsonValue>* Row = Result->TryGetArrayField(TEXT("tickCosts"), Rows)
            ? Rows->FindByPredicate([&Class](const TSharedPtr<FJsonValue>& One) { return One->AsObject()->GetStringField(TEXT("class")) == Class; }) : nullptr;
        TestTrue(TEXT("its class is named, with one actor and the time it took"), Row && (*Row)->AsObject()->GetNumberField(TEXT("count")) == 1.0
            && (*Row)->AsObject()->GetNumberField(TEXT("ms")) > 0.0 && Result->GetNumberField(TEXT("blueprintTickMs")) >= (*Row)->AsObject()->GetNumberField(TEXT("ms")));
    }
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
