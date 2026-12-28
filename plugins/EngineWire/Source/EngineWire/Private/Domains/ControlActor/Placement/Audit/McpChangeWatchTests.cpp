// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpChangeWatchTest, "EngineWire.ControlActor.ChangeWatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A script that waits, and its steps that answer later, change actors in brackets of their own. All of it is judged once,
// as it stands when the script replies: a cube sunk and lifted again is no problem, one left sunk by a step is.
bool FMcpChangeWatchTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestTrue(TEXT("a level and a cube"), World && Mesh))
    {
        return false;
    }
    const FVector Place(-3.0e6, 3.0e6, 0.0); // far from anything the level holds
    TArray<AActor*> Made;
    const FString Script = TEXT("change-watch"), Step = Script + TEXT("#step1");
    ON_SCOPE_EXIT
    {
        McpChangeWatch::End();
        McpPrequeueGate::ForgetRequestPrincipal(Step);
        McpPrequeueGate::ForgetRequestPrincipal(Script);
        for (AActor* Actor : Made)
        {
            World->DestroyActor(Actor);
        }
    };
    const auto Spawn = [&](const FVector& Where, const FVector& Size, UClass* Class = AStaticMeshActor::StaticClass())
    {
        AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Class);
        Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        Actor->SetActorScale3D(Size / 100.0);
        Actor->SetActorLocation(Place + Where);
        Made.Add(Actor);
        return Actor;
    };
    Spawn(FVector(0, 0, -10), FVector(4000, 4000, 20)); // a floor, its top at 0
    AActor* Cube = Spawn(FVector(0, 0, 50), FVector(100));
    const auto To = [&](double Z)
    {
        Cube->Modify();
        Cube->SetActorLocation(Place + FVector(0, 0, Z));
    };
    // What the script's reply says of the cube when it is sent in brackets of its own.
    const auto Replied = [&]()
    {
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        McpChangeWatch::Begin(Script);
        McpChangeWatch::AddWarnings(Script, Reply);
        McpChangeWatch::End();
        const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
        return Reply->TryGetArrayField(TEXT("warnings"), Warnings) && (*Warnings)[0]->AsString().Contains(TEXT("sunk 40 units"));
    };

    McpChangeWatch::Begin(Script);
    To(10.0);
    McpChangeWatch::Keep(Script); // it waits here
    McpChangeWatch::End();
    McpChangeWatch::Begin(Script);
    To(50.0);
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    TestFalse(TEXT("sunk and lifted again before the reply"), Replied());

    McpChangeWatch::Begin(Script);
    To(10.0);
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    TestTrue(TEXT("sunk before the script waited"), Replied());
    TestFalse(TEXT("which is said once"), Replied());

    // A step that describes the placement tells it in its own reply: said again only when it is another by the end.
    To(50.0);
    McpChangeWatch::Begin(Script);
    To(60.0);
    McpPlacement::DescribePlacement(Cube, MakeShared<FJsonObject>());
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    McpChangeWatch::Begin(Script);
    To(10.0);
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    TestTrue(TEXT("sunk after its placement was told"), Replied());
    McpChangeWatch::Begin(Script);
    To(11.0);
    McpPlacement::DescribePlacement(Cube, MakeShared<FJsonObject>());
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    TestFalse(TEXT("told as it stands"), Replied());
    To(50.0);

    McpChangeWatch::Begin(Step);
    To(10.0);
    TestFalse(TEXT("a request that is no script's step answers for itself"), McpChangeWatch::KeepForScript(Step));
    McpPrequeueGate::RememberRequestPrincipal(Script, FMcpCapabilityPrincipal());
    McpPrequeueGate::RememberStepPrincipal(Step, Script, FMcpCapabilityPrincipal());
    TestTrue(TEXT("a script's step does not"), McpChangeWatch::KeepForScript(Step));
    McpChangeWatch::End();
    TestTrue(TEXT("its script does"), Replied());

    McpChangeWatch::Begin(Script);
    To(12.0);
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    McpChangeWatch::Forget(Script);
    TestFalse(TEXT("a script that failed says nothing of it"), Replied());

    TArray<FString> Lines = {TEXT("'A': no mesh"), TEXT("'B' is sunk"), TEXT("'C': no mesh"), TEXT("'C': dark")};
    McpChangeWatch::TellTogether(Lines);
    TestEqual(TEXT("one trouble of two actors is one line"), FString::Join(Lines, TEXT("|")), FString(TEXT("'A', 'C': no mesh|'B' is sunk|'C': dark")));

    // A compile makes a Blueprint's placed copies anew: the one moved before it is judged all the same.
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AStaticMeshActor::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_McpChangeWatch")), BPTYPE_Normal,
        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    AActor* Copy = Spawn(FVector(1000, 0, 50), FVector(100), Blueprint->GeneratedClass);
    const FString Path = Copy->GetPathName();
    McpChangeWatch::Begin(Script);
    Copy->Modify();
    Copy->SetActorLocation(Place + FVector(1000, 0, 10));
    McpSafeCompileBlueprint(Blueprint);
    McpChangeWatch::Keep(Script);
    McpChangeWatch::End();
    TestTrue(TEXT("a copy made anew by a compile"), Replied());
    Made.Pop();
    if (AActor* const Anew = FindObject<AActor>(nullptr, *Path))
    {
        TestTrue(TEXT("which is another object"), Anew != Copy);
        Made.Add(Anew);
    }
    McpLetGoBlueprint(Blueprint);
    return true;
}
#endif
