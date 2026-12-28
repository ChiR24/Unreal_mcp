// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/Pawn.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintCreatePropertiesTest, "EngineWire.Blueprint.CreateProperties",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The class defaults held what a create call set, and its reply read them back, but a copy did not: a wheel made with a radius of 48 ran
// as one of 32 until the Blueprint was compiled again.
bool FMcpBlueprintCreatePropertiesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Set = Daily.Run(TEXT(R"ew(
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Pawn" :properties (obj :InitialLifeSpan 7.5 :AutoPossessAI "PlacedInWorldOrSpawned")))
(control_actor.spawn :spawnKind "blueprint" :blueprintPath made.blueprintPath :actorName "DAILY_A" :location (list 0 0 700000))
(return (list (len made.appliedProperties)))
)ew"));
    const APawn* const Copy = Daily.bOff ? nullptr : Daily.Actor<APawn>(TEXT("_A"));
    if (Daily.bOff || !TestNotNull(TEXT("a copy of it"), Copy))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("both values are set"), Set, FString(TEXT("2")));
    TestEqual(TEXT("a copy made in the same session has the number"), Copy->InitialLifeSpan, 7.5f);
    TestTrue(TEXT("and the choice"), Copy->AutoPossessAI == EAutoPossessAI::PlacedInWorldOrSpawned);
    return true;
}
#endif
