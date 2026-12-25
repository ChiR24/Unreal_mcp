// McpScriptMaskTests.cpp — what a script reads of a step is what a direct call of it answers, a credential masked with it, and
// the mask is never written where the value stood.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptMaskTest, "EngineWire.Scripts.Masked", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptMaskTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "DoorPassword" :variableType "String" :defaultValue "open sesame")
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "DoorSign" :variableType "String" :defaultValue "Cave")
(control_actor.spawn :spawnKind "blueprint" :blueprintPath made.blueprintPath :actorName "DAILY_A" :location (list 0 0 300000))
(let word (inspect.get_property :actorName "DAILY_A" :propertyName "DoorPassword"))
(let sign (inspect.get_property :actorName "DAILY_A" :propertyName "DoorSign"))
(return (list sign.value word.value (+ "it is " word.value)))
)"));
    if (Daily.bOff)
    {
        return true;
    }
    TestEqual(TEXT("a value named as a credential is read masked, another as it is"), Read, FString(TEXT("Cave [REDACTED] it is [REDACTED]")));
    Daily.bStops = true;
    Daily.Run(TEXT(R"(
(let word (inspect.get_property :actorName "DAILY_A" :propertyName "DoorPassword"))
(inspect.set_property :actorName "DAILY_A" :properties (obj :DoorSign "Gate" :DoorPassword word.value))
)"));
    TestEqual(TEXT("one that would write it on stops there"), Daily.ErrorCode, FString(TEXT("SCRIPT_VALUE")));
    Daily.bStops = false;
    const AActor* Door = Daily.Actor<AActor>(TEXT("_A"));
    for (const TPair<const TCHAR*, const TCHAR*>& Held : {TPair<const TCHAR*, const TCHAR*>(TEXT("DoorPassword"), TEXT("open sesame")), TPair<const TCHAR*, const TCHAR*>(TEXT("DoorSign"), TEXT("Cave"))})
    {
        const FStrProperty* Property = Door ? FindFProperty<FStrProperty>(Door->GetClass(), Held.Key) : nullptr;
        TestEqual(FString::Printf(TEXT("%s is as it was"), Held.Key), Property ? Property->GetPropertyValue_InContainer(Door) : FString(), FString(Held.Value));
    }
    return true;
}
#endif
