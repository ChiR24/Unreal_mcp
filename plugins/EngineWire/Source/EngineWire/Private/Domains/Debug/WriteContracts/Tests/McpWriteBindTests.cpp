// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for what a request or reply value binds (McpWriteBind.cpp). A class name or a choice that spells one
// ("Actor", "actor") binds no actor, though an actor never labelled reads its class's name as its label (the level's
// ChaosDebugDrawActor reads "Actor"); an actor's name, path and a label someone gave it still bind it. A name is looked
// for in the play world before the editor world, so a write during Play In Editor reads the actor it moved. An older
// trace line's object bound only by its class's default label is not mined.

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace
{
using namespace McpWriteContracts;

// A world of its own, never saved and never the editor's: what is spawned there touches no level of the session.
UWorld* MakeWorld(EWorldType::Type Type, const TCHAR* Base)
{
    const FName Name = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), Base);
    UWorld* World = UWorld::CreateWorld(Type, false, Name, nullptr, true);
    if (World)
    {
        World->GetOutermost()->SetFlags(RF_Transient);
    }
    return World;
}

AActor* Spawn(UWorld* World, const TCHAR* Name, const TCHAR* Label)
{
    FActorSpawnParameters Params;
    Params.Name = MakeUniqueObjectName(World->PersistentLevel, AActor::StaticClass(), Name);
    Params.ObjectFlags = RF_Transient;
    AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
#if WITH_EDITOR
    if (Actor && Label)
    {
        Actor->SetActorLabel(Label, false);
    }
#endif
    return Actor;
}

void Destroy(UWorld* World)
{
    if (World)
    {
        World->DestroyWorld(false);
    }
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteBindLabelTest, "EngineWire.Debug.WriteContracts.Bind.ClassNames",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteBindLabelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = MakeWorld(EWorldType::Editor, TEXT("WCBindLabels"));
    if (!TestNotNull(TEXT("a world to spawn in"), World)) return false;
    // As the level's ChaosDebugDrawActor: a plain Actor under a name of its own, never labelled (its label reads "Actor").
    AActor* Unlabelled = Spawn(World, TEXT("WCBindDebugDraw"), nullptr);
    // Its label set to its class's default, as the editor sets one when it places an actor.
    AActor* DefaultLabelled = Spawn(World, TEXT("WCBindPlaced"), TEXT("Actor"));
    AActor* Labelled = Spawn(World, TEXT("WCBindSpawned"), TEXT("WCBindHero"));
    if (!TestTrue(TEXT("the actors were spawned"), Unlabelled && DefaultLabelled && Labelled)) return false;

    TestNull(TEXT("a class name binds no actor"), ActorNamed(World, TEXT("Actor")));
    TestNull(TEXT("a choice spelling a class name binds no actor"), ActorNamed(World, TEXT("actor")));
    TestNull(TEXT("over the whole lookup too"), ResolveNameIn(TEXT("Actor"), {}, {World}));
    TestTrue(TEXT("an actor's name binds it"), ActorNamed(World, Unlabelled->GetName()) == Unlabelled);
    TestTrue(TEXT("a default-labelled actor's name binds it"), ActorNamed(World, DefaultLabelled->GetName()) == DefaultLabelled);
    TestTrue(TEXT("an actor's path binds it"), ActorNamed(World, Labelled->GetPathName()) == Labelled);
    TestTrue(TEXT("a label someone gave binds its actor, in any case"), ResolveNameIn(TEXT("wcbindhero"), {}, {World}) == Labelled);

    // An older line's object bound by its class's name is set aside; one bound by its name or path is kept.
    TestTrue(TEXT("\"Actor\" read the ChaosDebugDrawActor by its class"),
             Mining::BoundByClassLabel(TEXT("Actor"), TEXT("/Script/Engine.Default__Actor#1a2b3c4d"), TEXT("/Game/L.L:PersistentLevel.ChaosDebugDrawActor")));
    TestTrue(TEXT("a Blueprint's default label drops _C"),
             Mining::BoundByClassLabel(TEXT("BP_Door"), TEXT("/Game/BP_Door.Default__BP_Door_C#00000001"), TEXT("/Game/L.L:PersistentLevel.BP_Door_C_0")));
    TestFalse(TEXT("an actor's own name is no class label"),
              Mining::BoundByClassLabel(TEXT("WorldSettings"), TEXT("/Script/Engine.Default__WorldSettings#1"), TEXT("/Game/L.L:PersistentLevel.WorldSettings")));
    TestFalse(TEXT("a label someone gave is kept"),
              Mining::BoundByClassLabel(TEXT("TestActor"), TEXT("/Script/Engine.Default__StaticMeshActor#1"), TEXT("/Game/L.L:PersistentLevel.StaticMeshActor_0")));
    TestFalse(TEXT("a path is kept"),
              Mining::BoundByClassLabel(TEXT("/Engine/BasicShapes/Cube"), TEXT("/Script/Engine.Default__StaticMesh#1"), TEXT("/Engine/BasicShapes/Cube.Cube")));
    Destroy(World);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteBindPlayWorldTest, "EngineWire.Debug.WriteContracts.Bind.PlayWorld",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteBindPlayWorldTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // Play In Editor copies each editor actor into the play world under the same name and label: a write during play
    // moves the play world's copy, and the editor's never changes.
    UWorld* Play = MakeWorld(EWorldType::Game, TEXT("WCBindPlay"));
    UWorld* Editor = MakeWorld(EWorldType::Editor, TEXT("WCBindEditor"));
    if (!TestTrue(TEXT("two worlds"), Play && Editor)) { Destroy(Play); Destroy(Editor); return false; }
    AActor* EditorCopy = Spawn(Editor, TEXT("WCBindFocus"), TEXT("WCBindFocusLabel"));
    AActor* PlayCopy = Spawn(Play, TEXT("WCBindFocus"), TEXT("WCBindFocusLabel"));
    AActor* EditorOnly = Spawn(Editor, TEXT("WCBindPlacedLater"), TEXT("WCBindPlacedLaterLabel"));
    if (!TestTrue(TEXT("the actors were spawned"), EditorCopy && PlayCopy && EditorOnly)) { Destroy(Play); Destroy(Editor); return false; }

    TestTrue(TEXT("the play world's copy binds by label"), ResolveNameIn(TEXT("WCBindFocusLabel"), {}, {Play, Editor}) == PlayCopy);
    TestTrue(TEXT("and by name"), ResolveNameIn(PlayCopy->GetName(), {}, {Play, Editor}) == PlayCopy);
    TestTrue(TEXT("an actor only the editor world holds still binds"), ResolveNameIn(TEXT("WCBindPlacedLaterLabel"), {}, {Play, Editor}) == EditorOnly);
    // Without a play session the editor world is the one a name is looked for in, and it is looked for last.
    const TArray<UWorld*> Worlds = NamingWorlds();
    TestTrue(TEXT("the editor world is looked in last"),
             Worlds.Num() == 0 || (GEditor && Worlds.Last() == GEditor->GetEditorWorldContext().World()));
    Destroy(Play);
    Destroy(Editor);
    return true;
}
#endif
