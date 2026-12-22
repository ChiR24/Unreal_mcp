// Copyright (c) 2025 EngineWire Contributors
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSelectionDestroyedTest, "EngineWire.ControlEditor.SelectionDestroyed",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A selected actor, and a selected component of one, are gone from the selection with the actor: neither
// EditorDestroyActor nor Destroy takes them out, and what stays counts as an element with no object.
bool FMcpSelectionDestroyedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!GEditor || !World)
    {
        AddError(TEXT("No editor world; the selection cannot be checked here."));
        return false;
    }
    FActorSpawnParameters Transient;
    Transient.ObjectFlags = RF_Transient;
    const auto Selected = [] { return GEditor->GetSelectedActors()->Num(); };
    const int32 Before = Selected();
    for (const bool bComponent : {false, true})
    {
        AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Transient);
        if (!TestNotNull(TEXT("an actor"), Actor))
        {
            return false;
        }
        GEditor->SelectActor(Actor, true, false, true);
        if (bComponent)
        {
            GEditor->SelectComponent(Actor->GetStaticMeshComponent(), true, false, true);
        }
        TestTrue(TEXT("selected"), Selected() > Before);
        TestTrue(TEXT("destroyed"), bComponent ? Actor->Destroy() : World->EditorDestroyActor(Actor, false));
        TestEqual(TEXT("nothing of it stays selected"), Selected(), Before);
    }
    return true;
}
#endif
