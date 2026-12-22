// Copyright (c) 2025 EngineWire Contributors
//
// The build check every director recipe whose class depends on its level's build runs first when Play begins
// (McpPhysicsDirector.h), read off the recipes the soil, fire, flight, orbit and puzzle compilers write:
//   <Prefix>Build holds a new id each compile and is not instance editable (each construction script sets a placed
//   copy's back to the class's); <Prefix>LevelBuild holds none and is (the engine keeps it through one); the BeginPlay
//   hook's flow goes first into a Branch on the two being equal, whose else prints and turns the tick off, and the
//   director's own BeginPlay steps hang off its then pin alone. Two compiles of the same input get different ids.

#include "Fire/McpFireDirector.h"
#include "Flight/McpFlightDirector.h"
#include "McpPhysicsDirector.h"
#include "Orbits/McpOrbitDirector.h"
#include "Puzzle/McpPuzzleDirector.h"
#include "Soil/McpSoilDirector.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDirectorBuildCheckTest, "EngineWire.Physics.Director.BuildCheck", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
/** A recipe's eventGraph read for the check: nodes by id, and the pins each output links to. */
struct FBuildTestGraph
{
    TMap<FString, TSharedPtr<FJsonObject>> Nodes;
    TMap<FString, TArray<FString>> Links;

    explicit FBuildTestGraph(const FJsonObject& Recipe)
    {
        const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
        if (!Recipe.TryGetArrayField(TEXT("eventGraph"), Steps))
        {
            return;
        }
        for (const TSharedPtr<FJsonValue>& Each : *Steps)
        {
            const TSharedPtr<FJsonObject> Step = Each->AsObject();
            FString Edit, From, To;
            Step->TryGetStringField(TEXT("edit"), Edit);
            if (Edit == TEXT("create_node"))
            {
                Nodes.Add(Step->GetStringField(TEXT("id")), Step);
            }
            else if (Edit == TEXT("connect_pins") && Step->TryGetStringField(TEXT("from"), From) && Step->TryGetStringField(TEXT("to"), To))
            {
                Links.FindOrAdd(From).Add(To);
            }
        }
    }
    /** The node the one link out of Pin goes to, by its id; empty unless exactly one. */
    FString Into(const FString& Pin, const TCHAR* In) const
    {
        const TArray<FString>* To = Links.Find(Pin);
        if (!To || To->Num() != 1 || !(*To)[0].EndsWith(FString(TEXT(".")) + In))
        {
            return FString();
        }
        return (*To)[0].Mid(1, (*To)[0].Len() - FCString::Strlen(In) - 2);
    }
    /** The node whose output links into Node's pin In. */
    FString From(const FString& Node, const TCHAR* In) const
    {
        const FString Target = FString::Printf(TEXT("$%s.%s"), *Node, In);
        for (const TPair<FString, TArray<FString>>& Each : Links)
        {
            if (Each.Value.Contains(Target))
            {
                FString Id, Pin;
                Each.Key.Mid(1).Split(TEXT("."), &Id, &Pin);
                return Id;
            }
        }
        return FString();
    }
    /** Node's string field Name; empty when either is missing. */
    FString Field(const FString& Node, const TCHAR* Name) const
    {
        const TSharedPtr<FJsonObject>* Found = Nodes.Find(Node);
        FString Out;
        return Found && (*Found)->TryGetStringField(Name, Out) ? Out : FString();
    }
};

/** The variable Name of Recipe, or null. */
TSharedPtr<FJsonObject> BuildTestVariable(const FJsonObject& Recipe, const FString& Name)
{
    for (const TSharedPtr<FJsonValue>& Each : Recipe.GetArrayField(TEXT("variables")))
    {
        if (Each->AsObject()->GetStringField(TEXT("variableName")) == Name)
        {
            return Each->AsObject();
        }
    }
    return nullptr;
}

/** Recipe's build check for Prefix as the header says, with BeginPlay steps of its own after it when bSteps; the
 *  class's id in Build. Errors name Who. */
void BuildTestCheck(FAutomationTestBase& Test, const TCHAR* Who, const TSharedPtr<FJsonObject>& Recipe, const FString& Prefix, bool bSteps, FString& Build)
{
    const TSharedPtr<FJsonObject> Class = BuildTestVariable(*Recipe, Prefix + TEXT("Build"));
    const TSharedPtr<FJsonObject> Level = BuildTestVariable(*Recipe, Prefix + TEXT("LevelBuild"));
    if (!Class || !Level)
    {
        Test.AddError(FString::Printf(TEXT("%s: no %sBuild or %sLevelBuild variable"), Who, *Prefix, *Prefix));
        return;
    }
    Build = Class->GetStringField(TEXT("defaultValue"));
    Test.TestTrue(*FString::Printf(TEXT("%s: the class holds an id"), Who), Build.Len() == 32);
    Test.TestFalse(*FString::Printf(TEXT("%s: the level's starts empty"), Who), Level->HasField(TEXT("defaultValue")));
    Test.TestFalse(*FString::Printf(TEXT("%s: the class's is not editable per placed copy"), Who), Class->GetBoolField(TEXT("instanceEditable")));
    Test.TestTrue(*FString::Printf(TEXT("%s: the level's is, so a construction script keeps it"), Who), Level->GetBoolField(TEXT("instanceEditable")));
    FString Hook;
    for (const TSharedPtr<FJsonValue>& Each : Recipe->GetArrayField(TEXT("hooks")))
    {
        Hook = Each->AsObject()->GetStringField(TEXT("event")) == TEXT("ReceiveBeginPlay") ? Each->AsObject()->GetStringField(TEXT("id")) : Hook;
    }
    const FBuildTestGraph G(*Recipe);
    const FString Branch = G.Into(FString::Printf(TEXT("$%s.then"), *Hook), TEXT("execute"));
    Test.TestEqual(*FString::Printf(TEXT("%s: BeginPlay goes first into a Branch"), Who), G.Field(Branch, TEXT("nodeType")), FString(TEXT("Branch")));
    const FString Same = G.From(Branch, TEXT("Condition"));
    Test.TestEqual(*FString::Printf(TEXT("%s: on the two ids being equal"), Who), G.Field(Same, TEXT("memberName")), FString(TEXT("EqualEqual_StrStr")));
    Test.TestEqual(*FString::Printf(TEXT("%s: the class's id"), Who), G.Field(G.From(Same, TEXT("A")), TEXT("memberName")), Prefix + TEXT("Build"));
    Test.TestEqual(*FString::Printf(TEXT("%s: the level's id"), Who), G.Field(G.From(Same, TEXT("B")), TEXT("memberName")), Prefix + TEXT("LevelBuild"));
    const FString Print = G.Into(FString::Printf(TEXT("$%s.else"), *Branch), TEXT("execute"));
    Test.TestEqual(*FString::Printf(TEXT("%s: otherwise it says why"), Who), G.Field(Print, TEXT("memberName")), FString(TEXT("PrintString")));
    const FString Off = G.Into(FString::Printf(TEXT("$%s.then"), *Print), TEXT("execute"));
    Test.TestEqual(*FString::Printf(TEXT("%s: and turns its tick off"), Who), G.Field(Off, TEXT("memberName")), FString(TEXT("SetActorTickEnabled")));
    const TSharedPtr<FJsonObject>* Pins = nullptr;
    const TSharedPtr<FJsonObject> OffNode = G.Nodes.FindRef(Off);
    Test.TestTrue(*FString::Printf(TEXT("%s: to false"), Who),
                  OffNode && OffNode->TryGetObjectField(TEXT("pinDefaults"), Pins) && (*Pins)->GetStringField(TEXT("bEnabled")) == TEXT("false"));
    Test.TestTrue(*FString::Printf(TEXT("%s: its own BeginPlay runs only when they agree"), Who), G.Links.Contains(FString::Printf(TEXT("$%s.then"), *Branch)) == bSteps);
}
} // namespace

bool FMcpDirectorBuildCheckTest::RunTest(const FString& Parameters)
{
    FString First, Second, Ignored;
    BuildTestCheck(*this, TEXT("soil"), McpSoil::DirectorRecipe(McpSoil::FSpec(), {}), McpSoil::Vars::Build, true, Ignored);
    BuildTestCheck(*this, TEXT("fire"), McpFire::DirectorRecipe(McpFire::FGrid(), McpFire::FWeatherBox(), 1.0, {}), McpFire::Vars::Build, true, Ignored);
    BuildTestCheck(*this, TEXT("flight"), McpFlight::DirectorRecipe(McpFlight::FAircraft(), McpFlight::FTrim()), McpFlight::Vars::Build, true, Ignored);
    BuildTestCheck(*this, TEXT("puzzle"), McpPuzzle::DirectorRecipe(McpPuzzle::FDirectorData()), McpPuzzle::Vars::Build, false, Ignored);
    McpOrbit::FSystem System;
    System.Bodies.AddDefaulted();
    BuildTestCheck(*this, TEXT("orbits"), McpOrbit::DirectorRecipe(System), McpOrbit::Vars::Build, false, First);
    BuildTestCheck(*this, TEXT("orbits again"), McpOrbit::DirectorRecipe(System), McpOrbit::Vars::Build, false, Second);
    // the same numbers compiled twice are still two level steps an undo must tell apart
    TestNotEqual(TEXT("each compile has an id of its own"), First, Second);
    return true;
}
#endif
