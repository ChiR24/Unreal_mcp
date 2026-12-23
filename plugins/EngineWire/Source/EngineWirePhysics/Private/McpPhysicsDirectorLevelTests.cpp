// Copyright (c) 2025 EngineWire Contributors
//
// Where a Physics compile's director stands (McpPhysicsDirectorPlan.cpp). A director refers to its subject, and the
// engine will not save a level whose actor refers to an actor of another level, so a compile that names its subject's
// level (FDirectorAsk::Level, as flight and the vehicle driver do) places its director there: a new one, one replacing
// a director that runs another Blueprint, and one replacing a director that runs the same Blueprint but stands in
// another level (placed before its subject moved to a sublevel), each under the old one's name and in its place. A
// director in that level running that Blueprint is reused. A compile that names no level leaves a placed director
// where it stands, replaced there when it runs another Blueprint, and puts a new one in the editor's current level.
//
// A latent reply finds a placed actor again (FPlacedAgain): the same actor while it stands, one of its class and label
// that replaced it (a Blueprint compile replaces placed instances), never one of another class under that label, and
// nothing once another world is the editor's, though a namesake stands there.

#include "McpPhysicsDirector.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPhysicsDirectorLevelTest, "EngineWire.Physics.Director.Level", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPhysicsDirectorFoundAgainTest, "EngineWire.Physics.Director.FoundAgain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
const FName DirectorTag(TEXT("EngineWire director level test"));

/** A world of its own, never saved and never the editor's. */
UWorld* MakeWorld(const TCHAR* Base)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), Base), nullptr, true);
    if (World)
    {
        World->GetOutermost()->SetFlags(RF_Transient);
    }
    return World;
}

/** An actor of Class labelled Label in Level at X, tagged as a director when bDirector. */
AActor* Spawn(UWorld& World, ULevel* Level, UClass* Class, const FString& Label, double X, bool bDirector)
{
    FActorSpawnParameters Params;
    Params.OverrideLevel = Level;
    Params.ObjectFlags = RF_Transient;
    const FTransform At(FRotator(0.0, 30.0, 0.0), FVector(X, 0.0, 0.0));
    AActor* Actor = World.SpawnActor(Class, &At, Params);
    if (Actor)
    {
        Actor->SetActorLabel(Label, false);
        if (bDirector)
        {
            Actor->Tags.Add(DirectorTag);
        }
    }
    return Actor;
}

McpPhysicsDirector::FDirectorAsk AskFor(const FString& Name, const FString& Path, ULevel* Level)
{
    McpPhysicsDirector::FDirectorAsk Ask;
    Ask.Name = Name;
    Ask.GivenPath = Path;
    Ask.IsKind = [](const AActor& Each) { return Each.Tags.Contains(DirectorTag); };
    Ask.Level = Level;
    return Ask;
}

/** A director Blueprint made in memory under Root, never saved. */
UBlueprint* MakeBlueprint(const FString& Root, const TCHAR* Name)
{
    FString Why, Code;
    UBlueprint* Made = McpPhysicsDirector::ActorBlueprint(Root + TEXT("/") + Name, true, TEXT("director"), Why, Code);
    return Made && Made->GeneratedClass ? Made : nullptr;
}

void Unmake(UBlueprint* Blueprint)
{
    if (Blueprint)
    {
        FAssetRegistryModule::AssetDeleted(Blueprint);
        McpLetGoBlueprint(Blueprint);
        Blueprint->GetOutermost()->SetDirtyFlag(false);
        Blueprint->GetOutermost()->MarkAsGarbage();
    }
}

/** The cases, Old a director of Runs in Main's persistent level and Sublevel its subject's level. */
void Cases(FAutomationTestBase& Test, UWorld& Main, ULevel* Sublevel, AActor& Old, UBlueprint& Runs, UBlueprint& Other, const FString& Root)
{
    const FString Name = Old.GetActorLabel();
    ULevel* Persistent = Main.PersistentLevel;
    McpPhysicsDirector::FDirectorPlan Plan;
    FString Why, Code;

    // a compile that names no level leaves it where it stands
    Test.TestTrue(TEXT("planned with no level"), McpPhysicsDirector::PlanDirector(Main, AskFor(Name, Runs.GetPathName(), nullptr), Plan, Why, Code));
    Test.TestFalse(TEXT("the director running that Blueprint is reused"), Plan.bReplace);
    Test.TestTrue(TEXT("where it stands"), Plan.Level.Get() == Persistent && Plan.Existing.Get() == &Old);
    Test.TestTrue(TEXT("placing finds it again"), McpPhysicsDirector::PlaceDirector(Main, Plan, Runs.GeneratedClass, Old.GetActorTransform()) == &Old);

    // its subject's level: replaced there, under its name and in its place
    Test.TestTrue(TEXT("planned in the subject's level"), McpPhysicsDirector::PlanDirector(Main, AskFor(Name, Runs.GetPathName(), Sublevel), Plan, Why, Code));
    Test.TestTrue(TEXT("a director of that Blueprint in another level is replaced"), Plan.bReplace && Plan.Existing.Get() == &Old);
    Test.TestTrue(TEXT("in the subject's level"), Plan.Level.Get() == Sublevel);
    const FTransform Was = Old.GetActorTransform();
    AActor* Moved = McpPhysicsDirector::PlaceDirector(Main, Plan, Runs.GeneratedClass, Was);
    if (!Test.TestNotNull(TEXT("the replacement"), Moved))
    {
        return;
    }
    Test.TestTrue(TEXT("is a new actor of the Blueprint, the old one gone"), Moved != &Old && Moved->IsA(Runs.GeneratedClass) && !IsValid(&Old));
    Test.TestTrue(TEXT("stands in the subject's level"), Moved->GetLevel() == Sublevel);
    Test.TestEqual(TEXT("under the old one's name"), Moved->GetActorLabel(), Name);
    Test.TestTrue(TEXT("in its place"), Moved->GetActorTransform().Equals(Was));
    Moved->Tags.Add(DirectorTag);

    // there, running that Blueprint: reused
    Test.TestTrue(TEXT("planned again"), McpPhysicsDirector::PlanDirector(Main, AskFor(Name, Runs.GetPathName(), Sublevel), Plan, Why, Code));
    Test.TestTrue(TEXT("the director in the subject's level is reused"), !Plan.bReplace && Plan.Existing.Get() == Moved && Plan.Level.Get() == Sublevel);
    Test.TestTrue(TEXT("placing finds it again"), McpPhysicsDirector::PlaceDirector(Main, Plan, Runs.GeneratedClass, Moved->GetActorTransform()) == Moved);

    // another Blueprint: replaced in the subject's level
    Test.TestTrue(TEXT("planned on another Blueprint"), McpPhysicsDirector::PlanDirector(Main, AskFor(Name, Other.GetPathName(), Sublevel), Plan, Why, Code));
    Test.TestTrue(TEXT("a director running another Blueprint is replaced in the subject's level"), Plan.bReplace && Plan.Level.Get() == Sublevel);
    const AActor* Swapped = McpPhysicsDirector::PlaceDirector(Main, Plan, Other.GeneratedClass, Moved->GetActorTransform());
    Test.TestTrue(TEXT("by one of that Blueprint there, under the name"),
                  Swapped && Swapped != Moved && Swapped->IsA(Other.GeneratedClass) && Swapped->GetLevel() == Sublevel && Swapped->GetActorLabel() == Name);

    // no level named: one running another Blueprint is replaced where it stands, and a new one goes in the current level
    Spawn(Main, Persistent, Runs.GeneratedClass, TEXT("DirectorLevel_Fire"), -500.0, true);
    const FString Unmade = Root + TEXT("/BP_Unmade");
    Test.TestTrue(TEXT("planned with no level"), McpPhysicsDirector::PlanDirector(Main, AskFor(TEXT("DirectorLevel_Fire"), Unmade, nullptr), Plan, Why, Code));
    Test.TestTrue(TEXT("one running another Blueprint is replaced where it stands"), Plan.bReplace && Plan.Level.Get() == Persistent);
    Test.TestTrue(TEXT("planned anew"), McpPhysicsDirector::PlanDirector(Main, AskFor(TEXT("DirectorLevel_New"), Unmade, nullptr), Plan, Why, Code));
    Test.TestTrue(TEXT("a new one goes in the current level"), !Plan.bReplace && !Plan.Existing.IsValid() && Plan.Level.Get() == Main.GetCurrentLevel());
    Test.TestTrue(TEXT("planned anew for the subject"), McpPhysicsDirector::PlanDirector(Main, AskFor(TEXT("DirectorLevel_New"), Unmade, Sublevel), Plan, Why, Code));
    Test.TestTrue(TEXT("a new one goes in the subject's level"), !Plan.bReplace && Plan.Level.Get() == Sublevel);
}
} // namespace

bool FMcpPhysicsDirectorLevelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* Main = MakeWorld(TEXT("DirectorLevelMain"));
    UWorld* Sub = MakeWorld(TEXT("DirectorLevelSub"));
    const FString Root = FString::Printf(TEXT("/Game/McpDirectorLevel_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    UBlueprint* Runs = MakeBlueprint(Root, TEXT("BP_LevelDirector"));
    UBlueprint* Other = MakeBlueprint(Root, TEXT("BP_OtherDirector"));
    if (!TestTrue(TEXT("two worlds and two director Blueprints"), Main && Sub && Runs && Other))
    {
        for (UWorld* Each : {Main, Sub})
        {
            if (Each)
            {
                Each->DestroyWorld(false);
            }
        }
        Unmake(Runs), Unmake(Other);
        return false;
    }
    // Sub's level streamed into Main, as a sublevel is: its actors' world is Main, their level and package Sub's
    ULevel* Persistent = Main->PersistentLevel;
    ULevel* Sublevel = Sub->PersistentLevel;
    const TArray<AActor*> SubOwn(Sublevel->Actors);
    Sublevel->OwningWorld = Main;
    Main->AddLevel(Sublevel);
    Spawn(*Main, Sublevel, AActor::StaticClass(), TEXT("DirectorLevelCar"), 0.0, false);
    if (AActor* Old = Spawn(*Main, Persistent, Runs->GeneratedClass, TEXT("DirectorLevel_Flight"), 500.0, true))
    {
        Cases(*this, *Main, Sublevel, *Old, *Runs, *Other, Root);
    }
    else
    {
        AddError(TEXT("No director could be placed in the persistent level."));
    }
    // the actors placed in the sublevel through Main leave through it, before the sublevel is Sub's again
    for (AActor* Each : TArray<AActor*>(Sublevel->Actors))
    {
        if (IsValid(Each) && !SubOwn.Contains(Each))
        {
            Main->EditorDestroyActor(Each, false);
        }
    }
    Main->RemoveLevel(Sublevel);
    Sublevel->OwningWorld = Sub;
    Main->DestroyWorld(false);
    Sub->DestroyWorld(false);
    Unmake(Runs), Unmake(Other);
    return true;
}

bool FMcpPhysicsDirectorFoundAgainTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* Main = MakeWorld(TEXT("DirectorAgainMain"));
    UWorld* Opened = MakeWorld(TEXT("DirectorAgainOpened"));
    if (!TestTrue(TEXT("two worlds"), Main && Opened))
    {
        for (UWorld* Each : {Main, Opened})
        {
            if (Each)
            {
                Each->DestroyWorld(false);
            }
        }
        return false;
    }
    const FString Label = TEXT("DirectorAgain_Driver");
    UClass* Class = ATargetPoint::StaticClass();
    if (AActor* First = Spawn(*Main, Main->PersistentLevel, Class, Label, 0.0, false))
    {
        const McpPhysicsDirector::FPlacedAgain Again(First);
        TestTrue(TEXT("the actor while it stands"), Again.Find(Main) == First);
        Spawn(*Opened, Opened->PersistentLevel, Class, Label, 0.0, false);
        TestNull(TEXT("nothing in another world, though a namesake of its class stands there"), Again.Find(Opened));
        TestNull(TEXT("nothing without a world"), Again.Find(nullptr));
        Main->EditorDestroyActor(First, false);
        if (AActor* Namesake = Spawn(*Main, Main->PersistentLevel, AActor::StaticClass(), Label, 0.0, false))
        {
            TestNull(TEXT("gone, and an actor of another class under its label is not it"), Again.Find(Main));
            Main->EditorDestroyActor(Namesake, false);
        }
        const AActor* Replaced = Spawn(*Main, Main->PersistentLevel, Class, Label, 0.0, false);
        TestTrue(TEXT("one of its class and label that replaced it"), Replaced && Again.Find(Main) == Replaced);
    }
    else
    {
        AddError(TEXT("No actor could be placed."));
    }
    Main->DestroyWorld(false);
    Opened->DestroyWorld(false);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
