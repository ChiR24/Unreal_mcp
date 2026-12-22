// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Anytime/McpWorldWatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWorldWatchTest, "EngineWire.Foundation.Solvers.Anytime.WorldWatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: an actor moved out of the box watched, or within it, marks the watch changed; one moved elsewhere does
// not; a Use is held while the world stands.
bool FMcpWorldWatchTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("an editor world"), World)) return false;
    const FVector At(900000.0, 900000.0, 900000.0);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    ATargetPoint* Probe = World->SpawnActor<ATargetPoint>(At, FRotator::ZeroRotator, Params);
    if (!TestNotNull(TEXT("a probe actor"), Probe)) return false;
    {
        McpAnytime::FWorldWatch Here(World, FBox(At - FVector(500.0), At + FVector(500.0)));
        McpAnytime::FWorldWatch Elsewhere(World, FBox(-At - FVector(500.0), -At + FVector(500.0)));
        TestFalse(TEXT("nothing changed yet"), Here.Changed() || Elsewhere.Changed());
        {
            McpAnytime::FWorldWatch::FUse Use(Here);
            TestTrue(TEXT("a use is held while the world stands"), static_cast<bool>(Use));
        }
        // The probe moved out of the box it stood in: the engine broadcasts its Modify once a frame (the spawn took this
        // frame's), so the watch knows it by where it stood.
        Probe->SetActorLocation(At + FVector(5000.0, 0.0, 0.0));
        GEngine->BroadcastOnActorMoved(Probe);
        TestTrue(TEXT("an actor moved out of the box changes it"), Here.Changed());
        TestFalse(TEXT("an actor moved far from a box does not"), Elsewhere.Changed());
        McpAnytime::FWorldWatch Into(World, FBox(At + FVector(4500.0, -500.0, -500.0), At + FVector(5500.0, 500.0, 500.0)));
        McpAnytime::FWorldWatch Before(World, FBox(At - FVector(500.0), At + FVector(500.0)));
        Probe->SetActorLocation(At + FVector(5000.0, 10.0, 0.0));
        GEngine->BroadcastOnActorMoved(Probe);
        TestTrue(TEXT("an actor moved within a box changes it"), Into.Changed());
        TestFalse(TEXT("an actor moved elsewhere leaves a box it was not in alone"), Before.Changed());
        TestFalse(TEXT("the watch's world stands"), Into.Gone());
    }
    World->DestroyActor(Probe);
    return true;
}
#endif
