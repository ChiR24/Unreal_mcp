// McpDailyRecipesTests.cpp — gameplay a client has written into its Blueprints (add_behaviour, create_interactable), and what a
// player would notice the lack of: a key let go before its action began, a heal below nothing, a spawn with no room for it, and
// a wait that a second visit starts anew.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyRecipesTest, "EngineWire.Daily.Recipes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpDailyRecipesTest
{
/** The Blueprint's nodes of a class, or that call a function, of this name. */
TArray<UEdGraphNode*> Nodes(const UBlueprint* Blueprint, const TCHAR* Name)
{
    TArray<UEdGraph*> Graphs;
    TArray<UEdGraphNode*> Found;
    if (Blueprint)
    {
        Blueprint->GetAllGraphs(Graphs);
    }
    for (const UEdGraph* Graph : Graphs)
    {
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
            if (Node && (Node->GetClass()->GetName() == Name || (Call && Call->FunctionReference.GetMemberName() == Name)))
            {
                Found.Add(Node);
            }
        }
    }
    return Found;
}

/** The node that runs next after the first of these, when each has one wire out. */
const UEdGraphNode* Next(const TArray<UEdGraphNode*>& From)
{
    const UEdGraphPin* Then = From.Num() > 0 ? From[0]->FindPin(TEXT("then")) : nullptr;
    return Then && Then->LinkedTo.Num() == 1 ? Then->LinkedTo[0]->GetOwningNode() : nullptr;
}
} // namespace McpDailyRecipesTest

bool FMcpDailyRecipesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpDailyRecipesTest;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(let hero "/Game/DAILY/BP_DAILY")
(blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Character")
(blueprint.add_behaviour :behaviour "sprint" :blueprintPath hero)
(blueprint.add_behaviour :behaviour "controls" :blueprintPath hero)
(blueprint.add_behaviour :behaviour "health" :blueprintPath hero :maxHealth 100)
(blueprint.create :name "SP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor")
(blueprint.add_behaviour :behaviour "spawner" :blueprintPath "/Game/DAILY/SP_DAILY" :spawnClass hero)
(manage_interaction.create_interactable :kind "door" :name "DR_DAILY" :folder "/Game/DAILY" :autoClose true)
(manage_interaction.create_interactable :kind "switch" :name "SW_DAILY" :folder "/Game/DAILY")
)ew"));
    const UBlueprint* Hero = Daily.Asset<UBlueprint>(TEXT("BP_"));
    if (Daily.bOff || !TestTrue(TEXT("a character with its gameplay"), Hero && Hero->GeneratedClass))
    {
        return Daily.bOff;
    }

    int32 Released = 0;
    for (const UEdGraphNode* Key : Nodes(Hero, TEXT("K2Node_EnhancedInputAction")))
    {
        const UEdGraphPin* Completed = Key->FindPin(TEXT("Completed"));
        const UEdGraphPin* Canceled = Key->FindPin(TEXT("Canceled"));
        if (Completed && Completed->LinkedTo.Num() > 0)
        {
            ++Released;
            TestTrue(TEXT("a key let go early ends what the key ends: ") + Key->GetNodeTitle(ENodeTitleType::ListView).ToString(), Canceled && Canceled->LinkedTo == Completed->LinkedTo);
        }
    }
    TestEqual(TEXT("the sprint and the jump key"), Released, 2);

    AActor* Stands = Daily.World->SpawnActor<AActor>(Hero->GeneratedClass, FTransform(FVector(0.0, 0.0, 300000.0)));
    // The plugin's Float is a float in a variable and in an input alike; the editor's own is a double.
    const FNumericProperty* Health = Stands ? FindFProperty<FNumericProperty>(Stands->GetClass(), TEXT("Health")) : nullptr;
    UFunction* Heal = Stands ? Stands->FindFunction(TEXT("Heal")) : nullptr;
    const FNumericProperty* By = Heal ? CastField<FNumericProperty>(Heal->PropertyLink) : nullptr;
    if (TestTrue(TEXT("one of them stands in the level, with Health and Heal"), Health && Health->IsFloatingPoint() && By && By->IsFloatingPoint()))
    {
        Stands->SetActorLabel(Daily.Name + TEXT("_A")); // the test's end takes it away
        const auto Healed = [Stands, Health, Heal, By](double Amount)
        {
            const FEditorScriptExecutionGuard Runs;
            Health->SetFloatingPointPropertyValue(Health->ContainerPtrToValuePtr<void>(Stands), 50.0);
            TArray<uint8> Given;
            Given.SetNumZeroed(Heal->ParmsSize);
            By->SetFloatingPointPropertyValue(By->ContainerPtrToValuePtr<void>(Given.GetData()), Amount);
            Stands->ProcessEvent(Heal, Given.GetData());
            return Health->GetFloatingPointPropertyValue(Health->ContainerPtrToValuePtr<void>(Stands));
        };
        TestEqual(TEXT("20 more than 50"), Healed(20.0), 70.0);
        TestEqual(TEXT("a heal of less than nothing hurts nobody"), Healed(-30.0), 50.0);
    }

    const UK2Node_IfThenElse* Made = Cast<UK2Node_IfThenElse>(Next(Nodes(Daily.Asset<UBlueprint>(TEXT("SP_")), TEXT("K2Node_SpawnActorFromClass"))));
    TestTrue(TEXT("a spawner counts what it spawned, not a spawn that failed"), Made && Made->GetThenPin()->LinkedTo.Num() == 1 && Made->GetThenPin()->LinkedTo[0]->GetOwningNode()->IsA<UK2Node_VariableSet>());
    for (const TCHAR* Kind : {TEXT("DR_"), TEXT("SW_")})
    {
        const UBlueprint* Thing = Daily.Asset<UBlueprint>(Kind);
        const TArray<UEdGraphNode*> Waits = Nodes(Thing, TEXT("RetriggerableDelay"));
        TestTrue(FString(Kind) + TEXT(": a second visit starts the wait anew, and what it waited for is looked at again"), Waits.Num() == 1 && Nodes(Thing, TEXT("Delay")).Num() == 0 && Next(Waits) && Next(Waits)->IsA<UK2Node_IfThenElse>());
    }
    return true;
}
#endif
