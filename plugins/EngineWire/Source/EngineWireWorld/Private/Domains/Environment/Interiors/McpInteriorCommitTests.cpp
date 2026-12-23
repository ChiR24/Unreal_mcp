// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Interiors/McpInteriorJob.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInteriorFittedTest, "EngineWire.Environment.InteriorFitted",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a call that set the level's nav mesh to finer cells (navCells fit) and then lays nothing says so in every
// answer, out of time, impossible or failed, and one that left the cells alone does not. The answer was only that no
// layout was found, and the level kept the finer, slower nav mesh.
bool FMcpInteriorFittedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpInterior;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!TestNotNull(TEXT("the subsystem"), Bridge) || !TestNotNull(TEXT("an editor level"), World)) return false;
    const auto Corner = [](double X, double Y, double Z) {
        const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetNumberField(TEXT("x"), X);
        Out->SetNumberField(TEXT("y"), Y);
        Out->SetNumberField(TEXT("z"), Z);
        return Out;
    };
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>(), Box = MakeShared<FJsonObject>();
    Box->SetObjectField(TEXT("min"), Corner(0.0, 0.0, 0.0));
    Box->SetObjectField(TEXT("max"), Corner(400.0, 300.0, 280.0));
    Payload->SetObjectField(TEXT("room"), Box);
    for (const EOutcome Outcome : {EOutcome::Timeout, EOutcome::Impossible, EOutcome::Error})
    {
        for (const double From : {19.0, 0.0})
        {
            FCompileJob Job;
            Job.Payload = Payload;
            Job.World = World;
            FString Why;
            if (!TestTrue(TEXT("the room is read"), ReadRoom(World, Payload, Job.Spec.Room, Why))) return false;
            Job.FittedFrom = From;
            Job.Layout.Outcome = Outcome;
            Job.Snapshot = SnapshotOf(Job);
            const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("interior-fitted"), [&]() { CommitJob(*Bridge, TEXT("interior-fitted"), nullptr, Job); }, false);
            const FString What = FString::Printf(TEXT("outcome %d, nav cells %s"), static_cast<int32>(Outcome), From > 0.0 ? TEXT("made finer") : TEXT("left alone"));
            TestTrue(What + TEXT(": answered"), Reply.bCaptured && Reply.bSuccess == (Outcome != EOutcome::Error));
            TestEqual(What + TEXT(": the message says the level's nav mesh changed"), Reply.Message.Contains(TEXT("19 cm it had")), From > 0.0);
            const TSharedPtr<FJsonObject>* Nav = nullptr;
            double Was = 0.0;
            if (Reply.bSuccess && Reply.Result->TryGetObjectField(TEXT("navmesh"), Nav)) (*Nav)->TryGetNumberField(TEXT("fittedFromCellCm"), Was);
            TestEqual(What + TEXT(": navmesh.fittedFromCellCm"), Was, Reply.bSuccess ? From : 0.0);
        }
    }
    return true;
}
#endif
